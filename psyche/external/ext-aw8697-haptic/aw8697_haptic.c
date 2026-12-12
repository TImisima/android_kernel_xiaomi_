// SPDX-License-Identifier: GPL-2.0-only
/*
 * Linux 6.18 mainline I2C driver for Awinic AW8697 X-axis LRA haptics
 * on Xiaomi 12X (psyche / SM8250-AC, i2c11@5a).
 *
 * Exposes standard /sys/class/leds/vibrator (default_trigger = "transient")
 * plus /sys/class/leds/vibrator/gain (0..128) compatible with Android
 * vendor.qti.hardware.vibrator.service on ColorOS 17 and Flyme 12.6.
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/kstrtox.h>
#include <linux/leds.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/sysfs.h>

#define AW8697_REG_ID			0x00
#define AW8697_CHIP_ID			0x97
#define AW8697_REG_SYSCTRL		0x04
#define AW8697_REG_GO			0x05
#define AW8697_REG_DATDBG		0x39
#define AW8697_REG_BSTCFG		0x3b
#define AW8697_REG_BSTDBG1		0x3c
#define AW8697_REG_BSTDBG2		0x3d
#define AW8697_REG_BSTDBG3		0x3e
#define AW8697_REG_GLB_STATE		0x46
#define AW8697_REG_CONT_CTRL		0x48
#define AW8697_REG_F_PRE_H		0x49
#define AW8697_REG_F_PRE_L		0x4a
#define AW8697_REG_TD_H			0x4b
#define AW8697_REG_TD_L			0x4c
#define AW8697_REG_TSET			0x5d
#define AW8697_REG_R_SPARE		0x5e
#define AW8697_REG_DETCTRL		0x5f
#define AW8697_REG_D2SCFG		0x61
#define AW8697_REG_DRV_LVL		0x7b
#define AW8697_REG_DRV_LVL_OV		0x7c

/*
 * SYSCTRL (0x04) bitfields:
 *   bit6   = WAVDAT_MODE (0x40)
 *   bit3:2 = PLAY_MODE: 00=RAM, 01=RTP (0x04), 10=CONT (0x08)
 *   bit1   = BOOST_EN (0x02)
 *   bit0   = STANDBY (1=standby, 0=active)
 */
#define AW8697_SYSCTRL_STANDBY		0x41 /* standby */
#define AW8697_SYSCTRL_CONT_ACTIVE	0x4a /* CONT mode (0x08) + BOOST (0x02) + active (0) */

/* CONT_CTRL (0x48): open-loop sine + auto-brake */
#define AW8697_CONT_CTRL_DEFAULT	0x10

struct aw8697_dev {
	struct i2c_client *client;
	struct led_classdev cdev;
	struct gpio_desc *reset_gpio;
	struct mutex lock;
	u32 f0_pre;
	u32 cont_drv_lvl;
	u32 cont_drv_lvl_ov;
	u32 cont_td;
	u32 gain; /* 0..128 (0x80 = 100%) */
};

static int aw8697_write(struct aw8697_dev *aw, u8 reg, u8 val)
{
	return i2c_smbus_write_byte_data(aw->client, reg, val);
}

static int aw8697_read(struct aw8697_dev *aw, u8 reg, u8 *val)
{
	int ret = i2c_smbus_read_byte_data(aw->client, reg);

	if (ret < 0)
		return ret;
	*val = (u8)ret;
	return 0;
}

static void aw8697_hw_reset(struct aw8697_dev *aw)
{
	if (!aw->reset_gpio)
		return;
	gpiod_set_value_cansleep(aw->reset_gpio, 0);
	usleep_range(1000, 1500);
	gpiod_set_value_cansleep(aw->reset_gpio, 1);
	usleep_range(3500, 4000);
}

static void aw8697_init_boost_locked(struct aw8697_dev *aw)
{
	/* Stock Xiaomi psyche AW8697 boost & LRA driver tuning (8.5V boost, open-loop CONT) */
	aw8697_write(aw, AW8697_REG_BSTDBG1, 0x30);
	aw8697_write(aw, AW8697_REG_BSTDBG2, 0xeb);
	aw8697_write(aw, AW8697_REG_BSTDBG3, 0xd4);
	aw8697_write(aw, AW8697_REG_BSTCFG, 0x6e);
	aw8697_write(aw, AW8697_REG_TSET, 0x12);
	aw8697_write(aw, AW8697_REG_R_SPARE, 0x68);
	aw8697_write(aw, AW8697_REG_DETCTRL, 0x20);
	aw8697_write(aw, AW8697_REG_D2SCFG, 0x3c);
}

static void aw8697_stop_locked(struct aw8697_dev *aw)
{
	aw8697_write(aw, AW8697_REG_GO, 0x00);
	aw8697_write(aw, AW8697_REG_SYSCTRL, AW8697_SYSCTRL_STANDBY);
}

static void aw8697_start_locked(struct aw8697_dev *aw, enum led_brightness level)
{
	u32 f0_reg, scaled;
	u8 drv;

	/* f0_reg = 240000 / f0_pre (f0_pre in 0.1 Hz units -> 1700 = 170.0 Hz) */
	f0_reg = aw->f0_pre ? (2400000U / aw->f0_pre) : 1412U;
	scaled = (aw->cont_drv_lvl * (u32)level * aw->gain) / (255U * 128U);
	drv = clamp_t(u32, scaled, 48U, 125U);

	aw8697_write(aw, AW8697_REG_GO, 0x00);
	aw8697_write(aw, AW8697_REG_SYSCTRL, AW8697_SYSCTRL_STANDBY);
	aw8697_write(aw, AW8697_REG_CONT_CTRL, AW8697_CONT_CTRL_DEFAULT);
	aw8697_write(aw, AW8697_REG_F_PRE_H, (f0_reg >> 8) & 0xff);
	aw8697_write(aw, AW8697_REG_F_PRE_L, f0_reg & 0xff);
	aw8697_write(aw, AW8697_REG_TD_H, (aw->cont_td >> 8) & 0xff);
	aw8697_write(aw, AW8697_REG_TD_L, aw->cont_td & 0xff);
	aw8697_write(aw, AW8697_REG_DRV_LVL, drv);
	aw8697_write(aw, AW8697_REG_DRV_LVL_OV,
		     clamp_t(u32, aw->cont_drv_lvl_ov, 64U, 125U));
	aw8697_write(aw, AW8697_REG_DATDBG, (u8)clamp_t(u32, aw->gain, 32U, 128U));
	aw8697_write(aw, AW8697_REG_SYSCTRL, AW8697_SYSCTRL_CONT_ACTIVE);
	aw8697_write(aw, AW8697_REG_GO, 0x01);
}

static int aw8697_brightness_set(struct led_classdev *cdev,
				 enum led_brightness level)
{
	struct aw8697_dev *aw = container_of(cdev, struct aw8697_dev, cdev);

	mutex_lock(&aw->lock);
	if (level == LED_OFF)
		aw8697_stop_locked(aw);
	else
		aw8697_start_locked(aw, level);
	mutex_unlock(&aw->lock);
	return 0;
}

static ssize_t gain_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw8697_dev *aw = container_of(cdev, struct aw8697_dev, cdev);
	u32 val;

	mutex_lock(&aw->lock);
	val = aw->gain;
	mutex_unlock(&aw->lock);
	return sysfs_emit(buf, "0x%02x\n", val);
}

static ssize_t gain_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw8697_dev *aw = container_of(cdev, struct aw8697_dev, cdev);
	u32 val;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;

	mutex_lock(&aw->lock);
	aw->gain = clamp_t(u32, val, 16U, 128U);
	mutex_unlock(&aw->lock);
	return count;
}
static DEVICE_ATTR_RW(gain);

static struct attribute *aw8697_led_attrs[] = {
	&dev_attr_gain.attr,
	NULL,
};
ATTRIBUTE_GROUPS(aw8697_led);

static int aw8697_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct aw8697_dev *aw;
	u8 chipid = 0;
	int ret;

	aw = devm_kzalloc(dev, sizeof(*aw), GFP_KERNEL);
	if (!aw)
		return -ENOMEM;

	aw->client = client;
	mutex_init(&aw->lock);
	i2c_set_clientdata(client, aw);

	aw->f0_pre = 1700;
	aw->cont_drv_lvl = 96;
	aw->cont_drv_lvl_ov = 110;
	aw->cont_td = 0x009a;
	aw->gain = 128;
	of_property_read_u32(dev->of_node, "vib_f0_pre", &aw->f0_pre);
	of_property_read_u32(dev->of_node, "vib_cont_drv_lev", &aw->cont_drv_lvl);
	of_property_read_u32(dev->of_node, "vib_cont_drv_lvl_ov", &aw->cont_drv_lvl_ov);
	of_property_read_u32(dev->of_node, "vib_cont_td", &aw->cont_td);
	/* Ensure crisp tactile LRA output if DT carries low legacy default */
	if (aw->cont_drv_lvl < 80)
		aw->cont_drv_lvl = 96;
	if (aw->cont_drv_lvl_ov < 96)
		aw->cont_drv_lvl_ov = 110;

	aw->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(aw->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(aw->reset_gpio),
				     "failed to get reset-gpio\n");

	aw8697_hw_reset(aw);

	ret = aw8697_read(aw, AW8697_REG_ID, &chipid);
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to read AW8697 chip ID\n");

	dev_info(dev, "AW8697 haptic detected (chip_id=%#x, f0_pre=%u, drv_lvl=%u)\n",
		 chipid, aw->f0_pre, aw->cont_drv_lvl);

	mutex_lock(&aw->lock);
	aw8697_init_boost_locked(aw);
	aw8697_stop_locked(aw);
	mutex_unlock(&aw->lock);

	aw->cdev.name = "vibrator";
	aw->cdev.max_brightness = 255;
	aw->cdev.default_trigger = "transient";
	aw->cdev.groups = aw8697_led_groups;
	aw->cdev.brightness_set_blocking = aw8697_brightness_set;

	ret = devm_led_classdev_register(dev, &aw->cdev);
	if (ret)
		return dev_err_probe(dev, ret, "failed to register vibrator LED\n");

	return 0;
}

static void aw8697_remove(struct i2c_client *client)
{
	struct aw8697_dev *aw = i2c_get_clientdata(client);

	mutex_lock(&aw->lock);
	aw8697_stop_locked(aw);
	mutex_unlock(&aw->lock);
}

static const struct of_device_id aw8697_of_match[] = {
	{ .compatible = "awinic,aw8697_haptic" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aw8697_of_match);

static const struct i2c_device_id aw8697_id[] = {
	{ "aw8697_haptic", 0 },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(i2c, aw8697_id);

static struct i2c_driver aw8697_driver = {
	.driver = {
		.name = "aw8697_haptic",
		.of_match_table = aw8697_of_match,
	},
	.probe = aw8697_probe,
	.remove = aw8697_remove,
	.id_table = aw8697_id,
};
module_i2c_driver(aw8697_driver);

MODULE_AUTHOR("Color17 Psyche Mainline Port");
MODULE_DESCRIPTION("Awinic AW8697 LRA Haptics driver for Xiaomi 12X (psyche)");
MODULE_LICENSE("GPL");
