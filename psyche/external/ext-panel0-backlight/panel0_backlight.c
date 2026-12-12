// SPDX-License-Identifier: GPL-2.0-only
/*
 * Linux 6.18 mainline backlight bridge for Xiaomi 12X (psyche).
 *
 * Qualcomm SDM HWC and Android Light HALs write to
 * /sys/class/backlight/panel0-backlight/brightness, while the mainline
 * DRM/MIPI-DSI panel driver registers /sys/class/backlight/ae94000.dsi.0.
 *
 * This module exposes /sys/class/backlight/panel0-backlight and forwards
 * brightness updates cleanly to the underlying DRM panel backlight device.
 * If a native "panel0-backlight" device is already registered, it becomes
 * a harmless no-op so it remains forward-compatible with future kernels.
 */

#include <linux/backlight.h>
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/module.h>

static char *target_name = "ae94000.dsi.0";
module_param(target_name, charp, 0444);
MODULE_PARM_DESC(target_name, "Underlying DRM backlight device name (default: ae94000.dsi.0)");

static struct backlight_device *panel0_bd;

static int panel0_update_status(struct backlight_device *bd)
{
	struct backlight_device *target;
	unsigned long level;
	int ret;

	target = backlight_device_get_by_name(target_name);
	if (!target)
		return -ENODEV;

	level = backlight_is_blank(bd) ? 0 : (unsigned long)bd->props.brightness;
	if (level > (unsigned long)target->props.max_brightness)
		level = (unsigned long)target->props.max_brightness;

	ret = backlight_device_set_brightness(target, level);
	put_device(&target->dev);
	return ret;
}

static int panel0_get_brightness(struct backlight_device *bd)
{
	struct backlight_device *target;
	int val;

	target = backlight_device_get_by_name(target_name);
	if (!target)
		return bd->props.brightness;

	val = target->props.brightness;
	put_device(&target->dev);
	return val;
}

static const struct backlight_ops panel0_bl_ops = {
	.update_status = panel0_update_status,
	.get_brightness = panel0_get_brightness,
};

static int __init panel0_backlight_init(void)
{
	struct backlight_device *existing;
	struct backlight_device *target;
	struct backlight_properties props = {
		.type = BACKLIGHT_RAW,
		.scale = BACKLIGHT_SCALE_LINEAR,
		.max_brightness = 4095,
		.brightness = 2047,
	};

	existing = backlight_device_get_by_name("panel0-backlight");
	if (existing) {
		put_device(&existing->dev);
		pr_info("panel0_backlight: native panel0-backlight already present\n");
		return 0;
	}

	target = backlight_device_get_by_name(target_name);
	if (target) {
		if (target->props.max_brightness > 0)
			props.max_brightness = target->props.max_brightness;
		props.brightness = target->props.brightness;
		put_device(&target->dev);
	}

	panel0_bd = backlight_device_register("panel0-backlight", NULL, NULL,
					      &panel0_bl_ops, &props);
	if (IS_ERR(panel0_bd)) {
		int err = PTR_ERR(panel0_bd);

		panel0_bd = NULL;
		pr_err("panel0_backlight: failed to register (%d)\n", err);
		return err;
	}

	pr_info("panel0_backlight: bridging panel0-backlight -> %s (max=%d, cur=%d)\n",
		target_name, props.max_brightness, props.brightness);
	return 0;
}

static void __exit panel0_backlight_exit(void)
{
	if (panel0_bd) {
		backlight_device_unregister(panel0_bd);
		panel0_bd = NULL;
	}
}

module_init(panel0_backlight_init);
module_exit(panel0_backlight_exit);

MODULE_AUTHOR("Color17 Psyche Mainline Port");
MODULE_DESCRIPTION("Bridge /sys/class/backlight/panel0-backlight to mainline DSI backlight");
MODULE_LICENSE("GPL");
