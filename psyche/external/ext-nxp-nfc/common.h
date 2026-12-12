/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2015, The Linux Foundation. All rights reserved.
 * Copyright 2019-2021, 2023, 2025 NXP
 *
 * Derived from official NXP open-source Android 17 / Linux 6.18 NFC driver:
 *   https://github.com/nxp-nfc-infra/nfcandroid_platform_drivers.git
 *   Tag: NFC_AR_01_001E_17.02.00_OpnSrc (commit 1c18b6dc4802, drivers/pn7160/nxp-6.18/nfc)
 *
 * Adapted for mainline Linux 6.18 GPIO descriptor APIs (nxp,nxp-nci-i2c DT binding)
 * and standard Android /dev/nq-nci SN100x/PN71xx NCI + eSE ioctls.
 */
#ifndef _NXP_NFC_COMMON_H_
#define _NXP_NFC_COMMON_H_

#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/spinlock.h>
#include <linux/types.h>
#include <linux/wait.h>

#include "i2c_drv.h"

/* Max device count for this driver */
#define DEV_COUNT			1
/* Device class in /sys/class/ */
#define CLASS_NAME			"nxp-nfc"
/* Standard Android NXP NFC character device node (/dev/nq-nci) */
#define NFC_CHAR_DEV_NAME		"nq-nci"

/* NCI packet details */
#define NCI_CMD				(0x20)
#define NCI_RSP				(0x40)
#define NCI_HDR_LEN			(3)
#define NCI_PAYLOAD_LEN_IDX		(2)

/* FW DNLD packet details */
#define DL_HDR_LEN			(2)
#define DL_CRC_LEN			(2)

#define MAX_NCI_PAYLOAD_LEN		(255)
#define MAX_NCI_BUFFER_SIZE		(NCI_HDR_LEN + MAX_NCI_PAYLOAD_LEN)
#define MAX_DL_PAYLOAD_LEN		(550)
#define MAX_DL_BUFFER_SIZE		(DL_HDR_LEN + DL_CRC_LEN + MAX_DL_PAYLOAD_LEN)

/* Retry & timing constants */
#define NO_RETRY			(1)
#define MAX_RETRY_COUNT			(3)
#define MAX_WRITE_IRQ_COUNT		(5)
#define WAKEUP_SRC_TIMEOUT		(2000)
#define NCI_CMD_RSP_TIMEOUT_MS		(2000)
#define NFC_GPIO_SET_WAIT_TIME_US	(10000)
#define NFC_WRITE_IRQ_WAIT_TIME_US	(3000)
#define WRITE_RETRY_WAIT_TIME_US	(1000)

#define NFC_MAGIC			(0xE9)

/*
 * Standard NXP Android MW HAL & eSE Power Manager ioctls (magic 0xE9):
 *  - NFC_SET_PWR             (0x4004E901): VEN / FW_DWL power & reset control
 *  - ESE_SET_PWR             (0x4004E902): eSE power/reset state control
 *  - ESE_GET_PWR             (0x8004E903): query eSE power state (returns 0/1)
 *  - NFC_UPDATE_READ_PENDING (0x4004E904): unblock pending select()/read() on close/reset
 *  - NFC_GET_GPIO_STATUS     (0x8004E905): copy live VEN/IRQ/DWL levels to uint32_t __user *
 */
#define NFC_SET_PWR			_IOW(NFC_MAGIC, 0x01, uint32_t)
#define ESE_SET_PWR			_IOW(NFC_MAGIC, 0x02, uint32_t)
#define ESE_GET_PWR			_IOR(NFC_MAGIC, 0x03, uint32_t)
#define NFC_UPDATE_READ_PENDING		_IOW(NFC_MAGIC, 0x04, uint32_t)
#define NFC_GET_GPIO_STATUS		_IOR(NFC_MAGIC, 0x05, uint32_t)

enum nfcc_ioctl_request {
	NFC_POWER_OFF = 0,
	NFC_POWER_ON = 1,
	NFC_FW_DWL_VEN_TOGGLE = 2,
	NFC_ISO_RESET = 3,
	NFC_FW_DWL_HIGH = 4,
	NFC_VEN_FORCED_HARD_RESET = 5,
	NFC_FW_DWL_LOW = 6,
};

enum interface_flags {
	PLATFORM_IF_I2C = 0,
};

enum nfc_state_flags {
	NFC_STATE_UNKNOWN = 0,
	NFC_STATE_FW_DWL = 0x1,
	NFC_STATE_NCI = 0x2,
	NFC_STATE_FW_TEARED = 0x4,
};

struct platform_gpio {
	struct gpio_desc *ven;
	struct gpio_desc *dwl_req;
	struct gpio_desc *irq;
	struct gpio_device *irq_gdev;
};

struct platform_configs {
	struct platform_gpio gpio;
};

struct nfc_dev {
	wait_queue_head_t read_wq;
	struct mutex read_mutex;
	struct mutex write_mutex;
	uint8_t *read_kbuf;
	uint8_t *write_kbuf;
	struct mutex dev_ref_mutex;
	unsigned int dev_ref_count;
	struct class *nfc_class;
	struct device *nfc_device;
	struct cdev c_dev;
	dev_t devno;
	uint8_t interface;
	uint8_t nfc_state;
	bool nfc_ven_enabled;
	bool release_read;
	unsigned int ese_pwr_state;
	struct i2c_dev i2c_dev;
	struct platform_configs configs;

	int (*nfc_read)(struct nfc_dev *dev, char *buf, size_t count, int timeout);
	int (*nfc_write)(struct nfc_dev *dev, const char *buf, const size_t count,
			 int max_retry_cnt);
	int (*nfc_enable_intr)(struct nfc_dev *dev);
	int (*nfc_disable_intr)(struct nfc_dev *dev);
};

int nfc_dev_open(struct inode *inode, struct file *filp);
int nfc_dev_close(struct inode *inode, struct file *filp);
long nfc_dev_ioctl(struct file *pfile, unsigned int cmd, unsigned long arg);
int nfc_parse_dt(struct i2c_client *client, struct platform_configs *nfc_configs);
void nfc_free_gpios(struct nfc_dev *nfc_dev);
int nfc_misc_register(struct nfc_dev *nfc_dev,
		      const struct file_operations *nfc_fops, int count,
		      const char *devname, const char *classname);
void nfc_misc_unregister(struct nfc_dev *nfc_dev, int count);
void gpio_set_ven(struct nfc_dev *nfc_dev, int value);
void gpio_set_dwl(struct nfc_dev *nfc_dev, int value);
int nfc_irq_level(struct nfc_dev *nfc_dev);
int nfc_ven_level(struct nfc_dev *nfc_dev);

#endif /* _NXP_NFC_COMMON_H_ */
