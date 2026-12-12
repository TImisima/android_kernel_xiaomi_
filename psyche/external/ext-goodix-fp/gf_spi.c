// SPDX-License-Identifier: GPL-2.0-only
/*
 * Goodix Optical Under-Display Fingerprint (FOD) HLOS platform control driver
 * for Xiaomi 12X (psyche / SM8250-AC) on Linux 6.18 mainline.
 *
 * Compatible with Android 16 (Flyme 12.6) and Android 17 (ColorOS 17)
 * libgf_hal.so + TrustZone QSEECOM gfpsy TA.
 */

#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/netlink.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/regulator/consumer.h>
#include <linux/skbuff.h>
#include <linux/uaccess.h>
#include <net/net_namespace.h>
#include <net/sock.h>

#include "gf_spi.h"

#define GF_DEV_NAME		"goodix_fp"
#define GF_CLASS_NAME		"goodix_fp"
#define GF_INPUT_NAME		"uinput-goodix"
#define GF_NL_MSG_DATA_LEN	16
#define GF_WAKELOCK_TIMEOUT_MS	1000
#ifndef BTN_INFO
#define BTN_INFO		0x152
#endif

struct gf_dev {
	dev_t devt;
	struct cdev cdev;
	struct class *cls;
	struct device *chrdev;
	struct device *dev;
	struct input_dev *input;
	struct regulator *vdd;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *irq_gpio;
	struct wakeup_source *ws;
	struct sock *nl_sk;
	struct mutex lock;
	int irq;
	u32 nl_pid;
	unsigned int users;
	bool irq_enabled;
	bool power_enabled;
};

static struct gf_dev *g_gf_dev;

static const struct gf_key_map gf_keymap[] = {
	{ EV_KEY, KEY_HOME },
	{ EV_KEY, KEY_MENU },
	{ EV_KEY, KEY_BACK },
	{ EV_KEY, KEY_POWER },
	{ EV_KEY, BTN_INFO },
};

static void gf_send_netlink_msg(struct gf_dev *gf, u8 command)
{
	struct sk_buff *skb;
	struct nlmsghdr *nlh;
	u8 *payload;
	u32 pid;

	if (!gf || !gf->nl_sk)
		return;

	pid = READ_ONCE(gf->nl_pid);
	if (!pid)
		return;

	skb = nlmsg_new(GF_NL_MSG_DATA_LEN, GFP_ATOMIC);
	if (!skb)
		return;

	nlh = nlmsg_put(skb, 0, 0, 0, GF_NL_MSG_DATA_LEN, 0);
	if (!nlh) {
		kfree_skb(skb);
		return;
	}

	NETLINK_CB(skb).portid = 0;
	NETLINK_CB(skb).dst_group = 0;

	payload = nlmsg_data(nlh);
	memset(payload, 0, GF_NL_MSG_DATA_LEN);
	payload[0] = command;

	netlink_unicast(gf->nl_sk, skb, pid, MSG_DONTWAIT);
}

static void gf_netlink_recv(struct sk_buff *skb)
{
	struct gf_dev *gf = g_gf_dev;
	struct nlmsghdr *nlh;

	if (!gf || !skb || skb->len < NLMSG_HDRLEN)
		return;

	nlh = nlmsg_hdr(skb);
	if (nlh->nlmsg_pid) {
		WRITE_ONCE(gf->nl_pid, nlh->nlmsg_pid);
		dev_dbg(gf->dev, "netlink bound to pid=%u\n", nlh->nlmsg_pid);
	}
}

static void gf_enable_irq_locked(struct gf_dev *gf)
{
	if (gf->irq > 0 && !gf->irq_enabled) {
		enable_irq(gf->irq);
		gf->irq_enabled = true;
	}
}

static void gf_disable_irq_locked(struct gf_dev *gf)
{
	if (gf->irq > 0 && gf->irq_enabled) {
		disable_irq(gf->irq);
		gf->irq_enabled = false;
	}
}

static int gf_power_on_locked(struct gf_dev *gf)
{
	int ret;

	if (gf->power_enabled)
		return 0;

	if (gf->vdd) {
		ret = regulator_enable(gf->vdd);
		if (ret) {
			dev_err(gf->dev, "failed to enable l13a_vdd: %d\n", ret);
			return ret;
		}
	}
	usleep_range(10000, 11000);
	if (gf->reset_gpio)
		gpiod_set_value_cansleep(gf->reset_gpio, 1);
	gf->power_enabled = true;
	return 0;
}

static int gf_power_off_locked(struct gf_dev *gf)
{
	int ret = 0;

	if (!gf->power_enabled)
		return 0;

	if (gf->reset_gpio)
		gpiod_set_value_cansleep(gf->reset_gpio, 0);
	if (gf->vdd) {
		ret = regulator_disable(gf->vdd);
		if (ret) {
			dev_err(gf->dev, "failed to disable l13a_vdd: %d\n", ret);
			return ret;
		}
	}
	gf->power_enabled = false;
	return 0;
}

static void gf_hw_reset_locked(struct gf_dev *gf, unsigned int delay_ms)
{
	if (!gf->reset_gpio)
		return;

	gpiod_set_value_cansleep(gf->reset_gpio, 1);
	usleep_range(1000, 1500);
	gpiod_set_value_cansleep(gf->reset_gpio, 0);
	usleep_range(3000, 4000);
	gpiod_set_value_cansleep(gf->reset_gpio, 1);
	if (delay_ms)
		msleep(delay_ms);
}

static irqreturn_t gf_irq_handler(int irq, void *handle)
{
	struct gf_dev *gf = handle;

	__pm_wakeup_event(gf->ws, GF_WAKELOCK_TIMEOUT_MS);
	gf_send_netlink_msg(gf, GF_NET_EVENT_IRQ);
	return IRQ_HANDLED;
}

static void gf_report_key(struct gf_dev *gf, const struct gf_key *gf_key)
{
	unsigned int code;

	if (!gf->input)
		return;

	switch (gf_key->key) {
	case GF_KEY_HOME:
		code = KEY_HOME;
		break;
	case GF_KEY_POWER:
		code = KEY_POWER;
		break;
	case GF_KEY_MENU:
		code = KEY_MENU;
		break;
	case GF_KEY_BACK:
		code = KEY_BACK;
		break;
	default:
		code = BTN_INFO;
		break;
	}

	input_report_key(gf->input, code, !!gf_key->value);
	input_sync(gf->input);
}

static long gf_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct gf_dev *gf = filp->private_data;
	struct gf_key gf_key;
	u8 nl_route = GF_NETLINK_ROUTE;
	u8 fw_info = 0;
	int ret = 0;

	if (_IOC_TYPE(cmd) != GF_IOC_MAGIC)
		return -ENOTTY;

	mutex_lock(&gf->lock);
	switch (cmd) {
	case GF_IOC_INIT:
		if (!READ_ONCE(gf->nl_pid))
			WRITE_ONCE(gf->nl_pid, task_tgid_vnr(current));
		if (copy_to_user((void __user *)arg, &nl_route, sizeof(nl_route)))
			ret = -EFAULT;
		break;

	case GF_IOC_EXIT:
		gf_disable_irq_locked(gf);
		WRITE_ONCE(gf->nl_pid, 0);
		break;

	case GF_IOC_RESET:
		gf_hw_reset_locked(gf, 3);
		break;

	case GF_IOC_ENABLE_IRQ:
		gf_enable_irq_locked(gf);
		break;

	case GF_IOC_DISABLE_IRQ:
		gf_disable_irq_locked(gf);
		break;

	case GF_IOC_CLK_READY:
	case GF_IOC_CLK_UNREADY:
	case GF_IOC_ENTER_SLEEP_MODE:
		/* QUP SE14 SPI clocks are managed inside TrustZone QSEECOM. */
		break;

	case GF_IOC_ENABLE_POWER:
		ret = gf_power_on_locked(gf);
		break;

	case GF_IOC_DISABLE_POWER:
		ret = gf_power_off_locked(gf);
		break;

	case GF_IOC_INPUT_KEY_EVENT:
		if (copy_from_user(&gf_key, (void __user *)arg, sizeof(gf_key))) {
			ret = -EFAULT;
			break;
		}
		gf_report_key(gf, &gf_key);
		break;

	case GF_IOC_GET_FW_INFO:
		if (copy_to_user((void __user *)arg, &fw_info, sizeof(fw_info)))
			ret = -EFAULT;
		break;

	case GF_IOC_REMOVE:
		gf_disable_irq_locked(gf);
		ret = gf_power_off_locked(gf);
		break;

	default:
		/* Tolerate minor size-encoding variants on RESET (nr == 2). */
		if (_IOC_NR(cmd) == 2)
			gf_hw_reset_locked(gf, 3);
		else
			ret = -ENOTTY;
		break;
	}
	mutex_unlock(&gf->lock);

	return ret;
}

static int gf_open(struct inode *inode, struct file *filp)
{
	struct gf_dev *gf = container_of(inode->i_cdev, struct gf_dev, cdev);

	mutex_lock(&gf->lock);
	filp->private_data = gf;
	gf->users++;
	mutex_unlock(&gf->lock);
	stream_open(inode, filp);
	return 0;
}

static int gf_release(struct inode *inode, struct file *filp)
{
	struct gf_dev *gf = filp->private_data;

	mutex_lock(&gf->lock);
	if (gf->users > 0)
		gf->users--;
	if (gf->users == 0) {
		gf_disable_irq_locked(gf);
		gf_power_off_locked(gf);
		WRITE_ONCE(gf->nl_pid, 0);
	}
	mutex_unlock(&gf->lock);
	return 0;
}

static const struct file_operations gf_fops = {
	.owner = THIS_MODULE,
	.open = gf_open,
	.release = gf_release,
	.unlocked_ioctl = gf_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
	.llseek = noop_llseek,
};

static struct gpio_desc *gf_get_gpio(struct device *dev, const char *con_id,
				     const char *legacy_prop,
				     enum gpiod_flags gflags,
				     unsigned long legacy_flags,
				     const char *label)
{
	struct gpio_desc *desc;
	int gpio, ret;

	desc = devm_gpiod_get_optional(dev, con_id, gflags);
	if (IS_ERR(desc) || desc)
		return desc;

	if (!dev->of_node)
		return ERR_PTR(-ENOENT);

	gpio = of_get_named_gpio(dev->of_node, legacy_prop, 0);
	if (gpio == -EPROBE_DEFER)
		return ERR_PTR(-EPROBE_DEFER);
	if (!gpio_is_valid(gpio))
		return ERR_PTR(gpio < 0 ? gpio : -ENOENT);

	ret = devm_gpio_request_one(dev, gpio, legacy_flags, label);
	if (ret)
		return ERR_PTR(ret);

	desc = gpio_to_desc(gpio);
	return desc ? desc : ERR_PTR(-EINVAL);
}

static int gf_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct netlink_kernel_cfg nl_cfg = {
		.input = gf_netlink_recv,
	};
	struct gf_dev *gf;
	unsigned int i;
	int ret;

	gf = devm_kzalloc(dev, sizeof(*gf), GFP_KERNEL);
	if (!gf)
		return -ENOMEM;

	gf->dev = dev;
	mutex_init(&gf->lock);
	platform_set_drvdata(pdev, gf);

	gf->vdd = devm_regulator_get(dev, "l13a_vdd");
	if (IS_ERR(gf->vdd))
		return dev_err_probe(dev, PTR_ERR(gf->vdd),
				     "failed to get l13a_vdd regulator\n");

	/*
	 * DT uses GPIO_ACTIVE_HIGH (flag 0) matching stock 4.19 dtbo[9].
	 * Keep reset line driven low (0V) until GF_IOC_ENABLE_POWER.
	 */
	gf->reset_gpio = gf_get_gpio(dev, "reset", "goodix,gpio-reset",
				     GPIOD_OUT_LOW, GPIOF_OUT_INIT_LOW,
				     "goodix-reset");
	if (IS_ERR(gf->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(gf->reset_gpio),
				     "failed to get goodix reset GPIO\n");

	gf->irq_gpio = gf_get_gpio(dev, "irq", "goodix,gpio-irq",
				   GPIOD_IN, GPIOF_IN, "goodix-irq");
	if (IS_ERR(gf->irq_gpio))
		return dev_err_probe(dev, PTR_ERR(gf->irq_gpio),
				     "failed to get goodix IRQ GPIO\n");

	gf->irq = gpiod_to_irq(gf->irq_gpio);
	if (gf->irq < 0)
		return dev_err_probe(dev, gf->irq, "failed to map IRQ GPIO\n");

	gf->ws = wakeup_source_register(dev, "goodix_fp_wakelock");
	if (!gf->ws)
		return -ENOMEM;

	g_gf_dev = gf;
	gf->nl_sk = netlink_kernel_create(&init_net, GF_NETLINK_ROUTE, &nl_cfg);
	if (!gf->nl_sk) {
		dev_err(dev, "failed to create netlink socket route=%d\n",
			GF_NETLINK_ROUTE);
		ret = -ENOMEM;
		goto err_ws;
	}

	gf->input = devm_input_allocate_device(dev);
	if (!gf->input) {
		ret = -ENOMEM;
		goto err_nl;
	}
	gf->input->name = GF_INPUT_NAME;
	for (i = 0; i < ARRAY_SIZE(gf_keymap); i++)
		input_set_capability(gf->input, gf_keymap[i].type, gf_keymap[i].code);
	ret = input_register_device(gf->input);
	if (ret) {
		dev_err(dev, "failed to register input device: %d\n", ret);
		goto err_nl;
	}

	ret = alloc_chrdev_region(&gf->devt, 0, 1, GF_DEV_NAME);
	if (ret) {
		dev_err(dev, "failed to allocate chrdev: %d\n", ret);
		goto err_nl;
	}

	gf->cls = class_create(GF_CLASS_NAME);
	if (IS_ERR(gf->cls)) {
		ret = PTR_ERR(gf->cls);
		goto err_chrdev_region;
	}

	cdev_init(&gf->cdev, &gf_fops);
	gf->cdev.owner = THIS_MODULE;
	ret = cdev_add(&gf->cdev, gf->devt, 1);
	if (ret)
		goto err_class;

	gf->chrdev = device_create(gf->cls, dev, gf->devt, gf, GF_DEV_NAME);
	if (IS_ERR(gf->chrdev)) {
		ret = PTR_ERR(gf->chrdev);
		goto err_cdev;
	}

	ret = devm_request_threaded_irq(dev, gf->irq, NULL, gf_irq_handler,
					IRQF_TRIGGER_RISING | IRQF_ONESHOT | IRQF_NO_AUTOEN,
					GF_DEV_NAME, gf);
	if (ret) {
		dev_err(dev, "failed to request IRQ %d: %d\n", gf->irq, ret);
		goto err_device;
	}
	enable_irq_wake(gf->irq);

	dev_info(dev, "probed /dev/%s (irq=%d, nl_route=%d)\n",
		 GF_DEV_NAME, gf->irq, GF_NETLINK_ROUTE);
	return 0;

err_device:
	device_destroy(gf->cls, gf->devt);
err_cdev:
	cdev_del(&gf->cdev);
err_class:
	class_destroy(gf->cls);
err_chrdev_region:
	unregister_chrdev_region(gf->devt, 1);
err_nl:
	netlink_kernel_release(gf->nl_sk);
	gf->nl_sk = NULL;
err_ws:
	g_gf_dev = NULL;
	wakeup_source_unregister(gf->ws);
	return ret;
}

static void gf_remove(struct platform_device *pdev)
{
	struct gf_dev *gf = platform_get_drvdata(pdev);

	disable_irq_wake(gf->irq);
	mutex_lock(&gf->lock);
	gf_disable_irq_locked(gf);
	gf_power_off_locked(gf);
	WRITE_ONCE(gf->nl_pid, 0);
	mutex_unlock(&gf->lock);

	device_destroy(gf->cls, gf->devt);
	cdev_del(&gf->cdev);
	class_destroy(gf->cls);
	unregister_chrdev_region(gf->devt, 1);

	if (gf->nl_sk) {
		netlink_kernel_release(gf->nl_sk);
		gf->nl_sk = NULL;
	}
	g_gf_dev = NULL;
	wakeup_source_unregister(gf->ws);
}

static const struct of_device_id gf_of_match[] = {
	{ .compatible = "goodix,fingerprint" },
	{ }
};
MODULE_DEVICE_TABLE(of, gf_of_match);

static struct platform_driver gf_driver = {
	.driver = {
		.name = GF_DEV_NAME,
		.of_match_table = gf_of_match,
	},
	.probe = gf_probe,
	.remove = gf_remove,
};
module_platform_driver(gf_driver);

MODULE_DESCRIPTION("Goodix Optical Under-Display Fingerprint platform driver");
MODULE_LICENSE("GPL");
