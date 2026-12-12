/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Goodix Optical Under-Display Fingerprint (FOD) HLOS platform control driver
 * for Xiaomi SM8250 (psyche) on Linux 6.18 mainline.
 *
 * Sensor pixel SPI (QUP SE14, GPIO 40..43) is owned exclusively by TrustZone
 * QSEECOM TA (gfpsy). HLOS manages only VDD power (L13A 3.204V), hardware
 * reset (GPIO 24), wakeup IRQ (GPIO 23), /dev/goodix_fp ioctls, and async
 * netlink event delivery to libgf_hal.so.
 */
#ifndef __GF_SPI_H
#define __GF_SPI_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define GF_IOC_MAGIC		'g'	/* 0x67 */

#define GF_NETLINK_ROUTE	29	/* Matches libgf_hal.so default 0x1d */
#define GF_NET_EVENT_IRQ	1
#define GF_NET_EVENT_FB_BLACK	2
#define GF_NET_EVENT_FB_UNBLACK	3

enum gf_key_event {
	GF_KEY_NONE = 0,
	GF_KEY_HOME,
	GF_KEY_POWER,
	GF_KEY_MENU,
	GF_KEY_BACK,
	GF_KEY_CAPTURE,
};

struct gf_key {
	enum gf_key_event key;
	uint32_t value;	/* 1 = key down, 0 = key up */
};

struct gf_key_map {
	unsigned int type;
	unsigned int code;
};

#define GF_IOC_INIT			_IOR(GF_IOC_MAGIC, 0, uint8_t)
#define GF_IOC_EXIT			_IO(GF_IOC_MAGIC, 1)
#define GF_IOC_RESET			_IO(GF_IOC_MAGIC, 2)
#define GF_IOC_ENABLE_IRQ		_IO(GF_IOC_MAGIC, 3)
#define GF_IOC_DISABLE_IRQ		_IO(GF_IOC_MAGIC, 4)
#define GF_IOC_CLK_READY		_IOW(GF_IOC_MAGIC, 5, uint32_t)
#define GF_IOC_CLK_UNREADY		_IO(GF_IOC_MAGIC, 6)
#define GF_IOC_ENABLE_POWER		_IO(GF_IOC_MAGIC, 7)
#define GF_IOC_DISABLE_POWER		_IO(GF_IOC_MAGIC, 8)
#define GF_IOC_INPUT_KEY_EVENT		_IOW(GF_IOC_MAGIC, 9, struct gf_key)
#define GF_IOC_ENTER_SLEEP_MODE		_IO(GF_IOC_MAGIC, 10)
#define GF_IOC_GET_FW_INFO		_IOR(GF_IOC_MAGIC, 11, uint8_t)
#define GF_IOC_REMOVE			_IO(GF_IOC_MAGIC, 12)

#endif /* __GF_SPI_H */
