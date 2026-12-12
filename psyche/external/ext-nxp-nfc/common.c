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
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/uaccess.h>

#include "common.h"

int nfc_irq_level(struct nfc_dev *nfc_dev)
{
	struct gpio_desc *irq = nfc_dev->configs.gpio.irq;
	int val;

	if (!irq || IS_ERR(irq))
		return 0;
	val = gpiod_get_raw_value_cansleep(irq);
	return val > 0 ? 1 : 0;
}

int nfc_ven_level(struct nfc_dev *nfc_dev)
{
	struct gpio_desc *ven = nfc_dev->configs.gpio.ven;
	int val;

	if (!ven || IS_ERR(ven))
		return nfc_dev->nfc_ven_enabled ? 1 : 0;
	val = gpiod_get_value_cansleep(ven);
	return val > 0 ? 1 : 0;
}

static int nfc_dwl_level(struct nfc_dev *nfc_dev)
{
	struct gpio_desc *dwl = nfc_dev->configs.gpio.dwl_req;
	int val;

	if (!dwl || IS_ERR(dwl))
		return 0;
	val = gpiod_get_value_cansleep(dwl);
	return val > 0 ? 1 : 0;
}

void gpio_set_dwl(struct nfc_dev *nfc_dev, int value)
{
	struct gpio_desc *dwl = nfc_dev->configs.gpio.dwl_req;

	if (dwl && !IS_ERR(dwl)) {
		gpiod_set_value_cansleep(dwl, !!value);
		usleep_range(NFC_GPIO_SET_WAIT_TIME_US,
			     NFC_GPIO_SET_WAIT_TIME_US + 100);
	}
}

void gpio_set_ven(struct nfc_dev *nfc_dev, int value)
{
	struct gpio_desc *ven = nfc_dev->configs.gpio.ven;

	if (ven && !IS_ERR(ven)) {
		gpiod_set_value_cansleep(ven, !!value);
		usleep_range(NFC_GPIO_SET_WAIT_TIME_US,
			     NFC_GPIO_SET_WAIT_TIME_US + 100);
	}
	nfc_dev->nfc_ven_enabled = !!value;
}

int nfc_parse_dt(struct i2c_client *client, struct platform_configs *nfc_configs)
{
	struct device *dev = &client->dev;
	struct device_node *np = dev->of_node;
	struct platform_gpio *nfc_gpio = &nfc_configs->gpio;
	struct of_phandle_args oirq;

	if (!np)
		return -EINVAL;

	memset(nfc_gpio, 0, sizeof(*nfc_gpio));

	/*
	 * Support mainline nxp,nxp-nci-i2c ("enable-gpios", "firmware-gpios")
	 * as well as NXP Android ("nxp,nxpnfc-ven", "nxp,nxpnfc-fw-dwnld").
	 */
	nfc_gpio->ven = devm_gpiod_get_optional(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(nfc_gpio->ven))
		return dev_err_probe(dev, PTR_ERR(nfc_gpio->ven),
				     "failed to get enable-gpios\n");
	if (!nfc_gpio->ven) {
		nfc_gpio->ven = devm_gpiod_get(dev, "nxp,nxpnfc-ven", GPIOD_OUT_LOW);
		if (IS_ERR(nfc_gpio->ven))
			return dev_err_probe(dev, PTR_ERR(nfc_gpio->ven),
					     "failed to get ven gpio\n");
	}

	nfc_gpio->dwl_req = devm_gpiod_get_optional(dev, "firmware", GPIOD_OUT_LOW);
	if (IS_ERR(nfc_gpio->dwl_req))
		return dev_err_probe(dev, PTR_ERR(nfc_gpio->dwl_req),
				     "failed to get firmware-gpios\n");
	if (!nfc_gpio->dwl_req) {
		nfc_gpio->dwl_req = devm_gpiod_get_optional(dev, "nxp,nxpnfc-fw-dwnld",
							    GPIOD_OUT_LOW);
		if (IS_ERR(nfc_gpio->dwl_req))
			return dev_err_probe(dev, PTR_ERR(nfc_gpio->dwl_req),
					     "failed to get fw-dwnld gpio\n");
	}

	/*
	 * Resolve IRQ GPIO descriptor for level polling:
	 *  1. Optional explicit "irq-gpios" / "nxp,nxpnfc-irq-gpios"
	 *  2. Standard mainline "interrupt-parent = <&tlmm>; interrupts = <pin flags>;"
	 *     via gpio_device_find_by_fwnode() + gpio_device_get_desc() so we do not
	 *     conflict with gpiochip_irq_reqres() when request_irq(client->irq) runs.
	 */
	nfc_gpio->irq = devm_gpiod_get_optional(dev, "irq", GPIOD_IN);
	if (IS_ERR(nfc_gpio->irq))
		return dev_err_probe(dev, PTR_ERR(nfc_gpio->irq),
				     "failed to get irq-gpios\n");
	if (!nfc_gpio->irq) {
		nfc_gpio->irq = devm_gpiod_get_optional(dev, "nxp,nxpnfc-irq", GPIOD_IN);
		if (IS_ERR(nfc_gpio->irq))
			return dev_err_probe(dev, PTR_ERR(nfc_gpio->irq),
					     "failed to get nxp,nxpnfc-irq\n");
	}
	if (nfc_gpio->irq && client->irq <= 0)
		client->irq = gpiod_to_irq(nfc_gpio->irq);

	if (!nfc_gpio->irq && of_irq_parse_one(np, 0, &oirq) == 0 &&
	    oirq.args_count >= 1) {
		struct gpio_device *gdev;

		gdev = gpio_device_find_by_fwnode(of_fwnode_handle(oirq.np));
		of_node_put(oirq.np);
		if (gdev) {
			struct gpio_desc *desc = gpio_device_get_desc(gdev, oirq.args[0]);

			if (!IS_ERR(desc)) {
				nfc_gpio->irq_gdev = gdev;
				nfc_gpio->irq = desc;
			} else {
				gpio_device_put(gdev);
			}
		}
	}

	if (client->irq <= 0 || !nfc_gpio->irq) {
		if (nfc_gpio->irq_gdev) {
			gpio_device_put(nfc_gpio->irq_gdev);
			nfc_gpio->irq_gdev = NULL;
		}
		return dev_err_probe(dev, -EINVAL,
				     "missing NFC IRQ (irq=%d, irq_gpiod=%p)\n",
				     client->irq, nfc_gpio->irq);
	}

	return 0;
}

void nfc_free_gpios(struct nfc_dev *nfc_dev)
{
	if (nfc_dev->configs.gpio.irq_gdev) {
		gpio_device_put(nfc_dev->configs.gpio.irq_gdev);
		nfc_dev->configs.gpio.irq_gdev = NULL;
		nfc_dev->configs.gpio.irq = NULL;
	}
}

void nfc_misc_unregister(struct nfc_dev *nfc_dev, int count)
{
	device_destroy(nfc_dev->nfc_class, nfc_dev->devno);
	cdev_del(&nfc_dev->c_dev);
	class_destroy(nfc_dev->nfc_class);
	unregister_chrdev_region(nfc_dev->devno, count);
}

int nfc_misc_register(struct nfc_dev *nfc_dev,
		      const struct file_operations *nfc_fops, int count,
		      const char *devname, const char *classname)
{
	int ret;

	ret = alloc_chrdev_region(&nfc_dev->devno, 0, count, devname);
	if (ret < 0)
		return ret;

	nfc_dev->nfc_class = class_create(classname);
	if (IS_ERR(nfc_dev->nfc_class)) {
		ret = PTR_ERR(nfc_dev->nfc_class);
		goto err_unregister_chrdev;
	}

	cdev_init(&nfc_dev->c_dev, nfc_fops);
	nfc_dev->c_dev.owner = THIS_MODULE;
	ret = cdev_add(&nfc_dev->c_dev, nfc_dev->devno, count);
	if (ret < 0)
		goto err_destroy_class;

	nfc_dev->nfc_device = device_create(nfc_dev->nfc_class, NULL,
					    nfc_dev->devno, nfc_dev, "%s", devname);
	if (IS_ERR(nfc_dev->nfc_device)) {
		ret = PTR_ERR(nfc_dev->nfc_device);
		goto err_del_cdev;
	}
	return 0;

err_del_cdev:
	cdev_del(&nfc_dev->c_dev);
err_destroy_class:
	class_destroy(nfc_dev->nfc_class);
err_unregister_chrdev:
	unregister_chrdev_region(nfc_dev->devno, count);
	return ret;
}

static int nfc_ioctl_power_states(struct nfc_dev *nfc_dev, unsigned long arg)
{
	int ret = 0;

	if (arg == NFC_POWER_OFF) {
		nfc_dev->nfc_disable_intr(nfc_dev);
		gpio_set_dwl(nfc_dev, 0);
		gpio_set_ven(nfc_dev, 0);
		nfc_dev->release_read = true;
		wake_up_interruptible(&nfc_dev->read_wq);
	} else if (arg == NFC_POWER_ON) {
		nfc_dev->release_read = false;
		nfc_dev->nfc_enable_intr(nfc_dev);
		gpio_set_dwl(nfc_dev, 0);
		gpio_set_ven(nfc_dev, 1);
		nfc_dev->nfc_state = NFC_STATE_NCI;
	} else if (arg == NFC_FW_DWL_VEN_TOGGLE) {
		nfc_dev->release_read = false;
		nfc_dev->nfc_disable_intr(nfc_dev);
		gpio_set_dwl(nfc_dev, 1);
		nfc_dev->nfc_state = NFC_STATE_FW_DWL;
		gpio_set_ven(nfc_dev, 0);
		gpio_set_ven(nfc_dev, 1);
		nfc_dev->nfc_enable_intr(nfc_dev);
	} else if (arg == NFC_ISO_RESET) {
		/* NFCC ISO/eSE reset pulse not impacting VEN */
		ret = 0;
	} else if (arg == NFC_FW_DWL_HIGH) {
		gpio_set_dwl(nfc_dev, 1);
		nfc_dev->nfc_state = NFC_STATE_FW_DWL;
	} else if (arg == NFC_VEN_FORCED_HARD_RESET) {
		nfc_dev->release_read = false;
		nfc_dev->nfc_disable_intr(nfc_dev);
		gpio_set_ven(nfc_dev, 0);
		gpio_set_ven(nfc_dev, 1);
		nfc_dev->nfc_enable_intr(nfc_dev);
	} else if (arg == NFC_FW_DWL_LOW) {
		gpio_set_dwl(nfc_dev, 0);
		nfc_dev->nfc_state = NFC_STATE_NCI;
	} else {
		pr_err("nxpnfc: unknown NFC_SET_PWR arg %lu\n", arg);
		ret = -ENOIOCTLCMD;
	}
	return ret;
}

long nfc_dev_ioctl(struct file *pfile, unsigned int cmd, unsigned long arg)
{
	struct nfc_dev *nfc_dev = pfile->private_data;
	uint32_t gpio_status;

	if (!nfc_dev)
		return -ENODEV;

	switch (cmd) {
	case NFC_SET_PWR:
		return nfc_ioctl_power_states(nfc_dev, arg);

	case ESE_SET_PWR:
		/*
		 * arg == 0: eSE power ON (ensure NFCC VEN is powered so eSE rail/clock is active)
		 * arg == 1: eSE power OFF / reset release
		 */
		if (arg == 0 && !nfc_dev->nfc_ven_enabled)
			gpio_set_ven(nfc_dev, 1);
		nfc_dev->ese_pwr_state = (arg == 0) ? 0 : 1;
		return 0;

	case ESE_GET_PWR:
		/*
		 * vendor.qti.esepowermanager@1.1-impl.so invokes ioctl(fd, ESE_GET_PWR, 0)
		 * and reads the returned scalar state directly (0 = ON, 1 = OFF).
		 */
		if (arg != 0) {
			uint32_t st = nfc_dev->ese_pwr_state;

			if (put_user(st, (uint32_t __user *)arg))
				return -EFAULT;
		}
		return nfc_dev->ese_pwr_state;

	case NFC_UPDATE_READ_PENDING:
		if (arg) {
			nfc_dev->release_read = true;
			nfc_dev->nfc_disable_intr(nfc_dev);
			wake_up_interruptible(&nfc_dev->read_wq);
		} else {
			nfc_dev->release_read = false;
		}
		return 0;

	case NFC_GET_GPIO_STATUS:
		if (!arg)
			return -EINVAL;
		gpio_status = (nfc_ven_level(nfc_dev) ? BIT(0) : 0) |
			      (nfc_irq_level(nfc_dev) ? BIT(1) : 0) |
			      (nfc_dwl_level(nfc_dev) ? BIT(2) : 0);
		if (put_user(gpio_status, (uint32_t __user *)arg))
			return -EFAULT;
		return 0;

	default:
		pr_err("nxpnfc: unsupported ioctl cmd=0x%x arg=0x%lx\n", cmd, arg);
		return -ENOIOCTLCMD;
	}
}

int nfc_dev_open(struct inode *inode, struct file *filp)
{
	struct nfc_dev *nfc_dev = container_of(inode->i_cdev, struct nfc_dev, c_dev);

	mutex_lock(&nfc_dev->dev_ref_mutex);
	filp->private_data = nfc_dev;
	if (nfc_dev->dev_ref_count == 0) {
		nfc_dev->release_read = false;
		gpio_set_dwl(nfc_dev, 0);
		nfc_dev->nfc_enable_intr(nfc_dev);
	}
	nfc_dev->dev_ref_count++;
	mutex_unlock(&nfc_dev->dev_ref_mutex);
	return 0;
}

int nfc_dev_close(struct inode *inode, struct file *filp)
{
	struct nfc_dev *nfc_dev = container_of(inode->i_cdev, struct nfc_dev, c_dev);

	mutex_lock(&nfc_dev->dev_ref_mutex);
	if (nfc_dev->dev_ref_count == 1) {
		nfc_dev->release_read = true;
		nfc_dev->nfc_disable_intr(nfc_dev);
		gpio_set_dwl(nfc_dev, 0);
		wake_up_interruptible(&nfc_dev->read_wq);
	}
	if (nfc_dev->dev_ref_count > 0)
		nfc_dev->dev_ref_count--;
	filp->private_data = NULL;
	mutex_unlock(&nfc_dev->dev_ref_mutex);
	return 0;
}
