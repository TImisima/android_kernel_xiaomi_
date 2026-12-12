// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2015, The Linux Foundation. All rights reserved.
 * Copyright 2019-2021, 2023, 2025 NXP
 *
 * Derived from official NXP open-source Android 17 / Linux 6.18 NFC driver:
 *   https://github.com/nxp-nfc-infra/nfcandroid_platform_drivers.git
 *   Tag: NFC_AR_01_001E_17.02.00_OpnSrc (commit 1c18b6dc4802, drivers/pn7160/nxp-6.18/nfc)
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "common.h"

static int i2c_disable_irq(struct nfc_dev *dev)
{
	unsigned long flags;

	spin_lock_irqsave(&dev->i2c_dev.irq_enabled_lock, flags);
	if (dev->i2c_dev.irq_enabled) {
		disable_irq_nosync(dev->i2c_dev.client->irq);
		dev->i2c_dev.irq_enabled = false;
	}
	spin_unlock_irqrestore(&dev->i2c_dev.irq_enabled_lock, flags);
	return 0;
}

static int i2c_enable_irq(struct nfc_dev *dev)
{
	unsigned long flags;

	spin_lock_irqsave(&dev->i2c_dev.irq_enabled_lock, flags);
	if (!dev->i2c_dev.irq_enabled) {
		dev->i2c_dev.irq_enabled = true;
		enable_irq(dev->i2c_dev.client->irq);
	}
	spin_unlock_irqrestore(&dev->i2c_dev.irq_enabled_lock, flags);
	return 0;
}

static irqreturn_t i2c_irq_handler(int irq, void *dev_id)
{
	struct nfc_dev *nfc_dev = dev_id;
	struct i2c_dev *i2c_dev = &nfc_dev->i2c_dev;

	if (device_may_wakeup(&i2c_dev->client->dev))
		pm_wakeup_event(&i2c_dev->client->dev, WAKEUP_SRC_TIMEOUT);

	i2c_disable_irq(nfc_dev);
	wake_up_interruptible(&nfc_dev->read_wq);
	return IRQ_HANDLED;
}

static __poll_t nfc_i2c_dev_poll(struct file *filp, poll_table *wait)
{
	struct nfc_dev *nfc_dev = filp->private_data;
	__poll_t mask = 0;

	if (!nfc_dev)
		return EPOLLERR;

	if (!nfc_irq_level(nfc_dev) && !nfc_dev->release_read && nfc_ven_level(nfc_dev))
		i2c_enable_irq(nfc_dev);

	poll_wait(filp, &nfc_dev->read_wq, wait);

	if (nfc_irq_level(nfc_dev) || nfc_dev->release_read || !nfc_ven_level(nfc_dev))
		mask |= EPOLLIN | EPOLLRDNORM;

	return mask;
}

static int i2c_read(struct nfc_dev *nfc_dev, char *buf, size_t count, int timeout)
{
	int ret;
	struct i2c_dev *i2c_dev = &nfc_dev->i2c_dev;

	if (timeout > NCI_CMD_RSP_TIMEOUT_MS)
		timeout = NCI_CMD_RSP_TIMEOUT_MS;
	if (count > MAX_NCI_BUFFER_SIZE)
		count = MAX_NCI_BUFFER_SIZE;

	if (nfc_dev->release_read) {
		nfc_dev->release_read = false;
		return -ECANCELED;
	}

	if (!nfc_irq_level(nfc_dev)) {
		while (1) {
			if (!nfc_ven_level(nfc_dev) || nfc_dev->release_read) {
				nfc_dev->release_read = false;
				return -EIO;
			}
			i2c_enable_irq(nfc_dev);
			if (!nfc_irq_level(nfc_dev)) {
				if (timeout) {
					ret = wait_event_interruptible_timeout(
						nfc_dev->read_wq,
						!i2c_dev->irq_enabled || nfc_dev->release_read,
						msecs_to_jiffies(timeout));
					if (ret <= 0)
						return ret ? ret : -ETIMEDOUT;
				} else {
					ret = wait_event_interruptible(
						nfc_dev->read_wq,
						!i2c_dev->irq_enabled || nfc_dev->release_read);
					if (ret)
						return ret;
				}
			}
			i2c_disable_irq(nfc_dev);

			if (nfc_dev->release_read) {
				nfc_dev->release_read = false;
				return -ECANCELED;
			}
			if (nfc_irq_level(nfc_dev))
				break;
			if (!nfc_ven_level(nfc_dev))
				return -EIO;
		}
	}

	memset(buf, 0x00, count);
	ret = i2c_master_recv(nfc_dev->i2c_dev.client, buf, count);
	if (ret <= 0)
		return ret ? ret : -EIO;
	return ret;
}

static int i2c_write(struct nfc_dev *nfc_dev, const char *buf, size_t count,
		     int max_retry_cnt)
{
	int ret = -EINVAL;
	int retry_cnt;

	if (count > MAX_DL_BUFFER_SIZE)
		count = MAX_DL_BUFFER_SIZE;

	for (retry_cnt = 1; retry_cnt <= MAX_WRITE_IRQ_COUNT; retry_cnt++) {
		if (nfc_irq_level(nfc_dev))
			usleep_range(NFC_WRITE_IRQ_WAIT_TIME_US,
				     NFC_WRITE_IRQ_WAIT_TIME_US + 100);
		else
			break;
	}

	for (retry_cnt = 1; retry_cnt <= max_retry_cnt; retry_cnt++) {
		ret = i2c_master_send(nfc_dev->i2c_dev.client, buf, count);
		if (ret <= 0) {
			usleep_range(WRITE_RETRY_WAIT_TIME_US,
				     WRITE_RETRY_WAIT_TIME_US + 100);
		} else if (ret != count) {
			ret = -EIO;
		} else {
			break;
		}
	}
	return ret;
}

static ssize_t nfc_i2c_dev_read(struct file *filp, char __user *buf, size_t count,
				loff_t *offset)
{
	int ret;
	struct nfc_dev *nfc_dev = filp->private_data;

	if (!nfc_dev)
		return -ENODEV;
	if ((filp->f_flags & O_NONBLOCK) && !nfc_irq_level(nfc_dev))
		return -EAGAIN;
	if (count > MAX_NCI_BUFFER_SIZE)
		count = MAX_NCI_BUFFER_SIZE;

	mutex_lock(&nfc_dev->read_mutex);
	ret = i2c_read(nfc_dev, nfc_dev->read_kbuf, count, 0);
	if (ret > 0) {
		if (copy_to_user(buf, nfc_dev->read_kbuf, ret))
			ret = -EFAULT;
	}
	mutex_unlock(&nfc_dev->read_mutex);
	return ret;
}

static ssize_t nfc_i2c_dev_write(struct file *filp, const char __user *buf,
				 size_t count, loff_t *offset)
{
	int ret;
	struct nfc_dev *nfc_dev = filp->private_data;

	if (!nfc_dev)
		return -ENODEV;
	if (count > MAX_DL_BUFFER_SIZE)
		count = MAX_DL_BUFFER_SIZE;

	mutex_lock(&nfc_dev->write_mutex);
	if (copy_from_user(nfc_dev->write_kbuf, buf, count)) {
		mutex_unlock(&nfc_dev->write_mutex);
		return -EFAULT;
	}
	ret = i2c_write(nfc_dev, nfc_dev->write_kbuf, count, MAX_RETRY_COUNT);
	mutex_unlock(&nfc_dev->write_mutex);
	return ret;
}

static const struct file_operations nfc_i2c_dev_fops = {
	.owner = THIS_MODULE,
	.llseek = noop_llseek,
	.read = nfc_i2c_dev_read,
	.write = nfc_i2c_dev_write,
	.poll = nfc_i2c_dev_poll,
	.open = nfc_dev_open,
	.release = nfc_dev_close,
	.unlocked_ioctl = nfc_dev_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

int nfc_i2c_dev_probe(struct i2c_client *client)
{
	int ret;
	struct nfc_dev *nfc_dev;
	struct i2c_dev *i2c_dev;
	struct platform_configs nfc_configs;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -ENODEV;

	ret = nfc_parse_dt(client, &nfc_configs);
	if (ret)
		return ret;

	nfc_dev = kzalloc(sizeof(*nfc_dev), GFP_KERNEL);
	if (!nfc_dev) {
		ret = -ENOMEM;
		goto err_free_dt;
	}
	nfc_dev->read_kbuf = kzalloc(MAX_NCI_BUFFER_SIZE, GFP_DMA | GFP_KERNEL);
	if (!nfc_dev->read_kbuf) {
		ret = -ENOMEM;
		goto err_free_dev;
	}
	nfc_dev->write_kbuf = kzalloc(MAX_DL_BUFFER_SIZE, GFP_DMA | GFP_KERNEL);
	if (!nfc_dev->write_kbuf) {
		ret = -ENOMEM;
		goto err_free_rkbuf;
	}

	nfc_dev->interface = PLATFORM_IF_I2C;
	nfc_dev->nfc_state = NFC_STATE_NCI;
	nfc_dev->ese_pwr_state = 1; /* OFF until requested */
	nfc_dev->i2c_dev.client = client;
	i2c_dev = &nfc_dev->i2c_dev;
	nfc_dev->nfc_read = i2c_read;
	nfc_dev->nfc_write = i2c_write;
	nfc_dev->nfc_enable_intr = i2c_enable_irq;
	nfc_dev->nfc_disable_intr = i2c_disable_irq;
	nfc_dev->configs = nfc_configs;

	init_waitqueue_head(&nfc_dev->read_wq);
	mutex_init(&nfc_dev->read_mutex);
	mutex_init(&nfc_dev->write_mutex);
	mutex_init(&nfc_dev->dev_ref_mutex);
	spin_lock_init(&i2c_dev->irq_enabled_lock);

	ret = nfc_misc_register(nfc_dev, &nfc_i2c_dev_fops, DEV_COUNT,
				NFC_CHAR_DEV_NAME, CLASS_NAME);
	if (ret) {
		dev_err(&client->dev, "nfc_misc_register(/dev/%s) failed: %d\n",
			NFC_CHAR_DEV_NAME, ret);
		goto err_destroy_mutex;
	}

	i2c_dev->irq_enabled = true;
	ret = request_irq(client->irq, i2c_irq_handler, IRQF_TRIGGER_HIGH,
			  dev_name(&client->dev), nfc_dev);
	if (ret) {
		dev_err(&client->dev, "request_irq(%d) failed: %d\n",
			client->irq, ret);
		goto err_misc_unreg;
	}
	i2c_disable_irq(nfc_dev);

	gpio_set_ven(nfc_dev, 1);
	gpio_set_ven(nfc_dev, 0);
	gpio_set_ven(nfc_dev, 1);

	device_init_wakeup(&client->dev, true);
	i2c_set_clientdata(client, nfc_dev);
	i2c_dev->irq_wake_up = false;

	dev_info(&client->dev, "registered /dev/%s (IRQ %d) for NXP NCI NFC\n",
		 NFC_CHAR_DEV_NAME, client->irq);
	return 0;

err_misc_unreg:
	nfc_misc_unregister(nfc_dev, DEV_COUNT);
err_destroy_mutex:
	mutex_destroy(&nfc_dev->dev_ref_mutex);
	mutex_destroy(&nfc_dev->read_mutex);
	mutex_destroy(&nfc_dev->write_mutex);
	kfree(nfc_dev->write_kbuf);
err_free_rkbuf:
	kfree(nfc_dev->read_kbuf);
err_free_dev:
	kfree(nfc_dev);
err_free_dt:
	if (nfc_configs.gpio.irq_gdev)
		gpio_device_put(nfc_configs.gpio.irq_gdev);
	return ret;
}

void nfc_i2c_dev_remove(struct i2c_client *client)
{
	struct nfc_dev *nfc_dev = i2c_get_clientdata(client);

	if (!nfc_dev)
		return;

	device_init_wakeup(&client->dev, false);
	free_irq(client->irq, nfc_dev);
	nfc_misc_unregister(nfc_dev, DEV_COUNT);
	mutex_destroy(&nfc_dev->dev_ref_mutex);
	mutex_destroy(&nfc_dev->read_mutex);
	mutex_destroy(&nfc_dev->write_mutex);
	nfc_free_gpios(nfc_dev);
	kfree(nfc_dev->read_kbuf);
	kfree(nfc_dev->write_kbuf);
	kfree(nfc_dev);
}

int nfc_i2c_dev_suspend(struct device *device)
{
	struct i2c_client *client = to_i2c_client(device);
	struct nfc_dev *nfc_dev = i2c_get_clientdata(client);
	struct i2c_dev *i2c_dev = &nfc_dev->i2c_dev;

	if (device_may_wakeup(&client->dev) && i2c_dev->irq_enabled) {
		if (!enable_irq_wake(client->irq))
			i2c_dev->irq_wake_up = true;
	}
	return 0;
}

int nfc_i2c_dev_resume(struct device *device)
{
	struct i2c_client *client = to_i2c_client(device);
	struct nfc_dev *nfc_dev = i2c_get_clientdata(client);
	struct i2c_dev *i2c_dev = &nfc_dev->i2c_dev;

	if (device_may_wakeup(&client->dev) && i2c_dev->irq_wake_up) {
		if (!disable_irq_wake(client->irq))
			i2c_dev->irq_wake_up = false;
	}
	return 0;
}

static const struct i2c_device_id nfc_i2c_dev_id[] = {
	{ NFC_I2C_DEV_ID, 0 },
	{}
};
MODULE_DEVICE_TABLE(i2c, nfc_i2c_dev_id);

static const struct of_device_id nfc_i2c_dev_match_table[] = {
	{ .compatible = "nxp,nxp-nci-i2c" },
	{ .compatible = "nxp,nxpnfc" },
	{}
};
MODULE_DEVICE_TABLE(of, nfc_i2c_dev_match_table);

static const struct dev_pm_ops nfc_i2c_dev_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(nfc_i2c_dev_suspend, nfc_i2c_dev_resume)
};

static struct i2c_driver nfc_i2c_dev_driver = {
	.id_table = nfc_i2c_dev_id,
	.probe = nfc_i2c_dev_probe,
	.remove = nfc_i2c_dev_remove,
	.driver = {
		.name = NFC_I2C_DRV_STR,
		.pm = &nfc_i2c_dev_pm_ops,
		.of_match_table = nfc_i2c_dev_match_table,
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
	},
};

module_i2c_driver(nfc_i2c_dev_driver);

MODULE_DESCRIPTION("NXP Android NFC I2C character driver (/dev/nq-nci) for Linux 6.18");
MODULE_LICENSE("GPL");
