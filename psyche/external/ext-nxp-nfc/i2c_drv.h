/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2015, The Linux Foundation. All rights reserved.
 * Copyright 2019-2021, 2023, 2025 NXP
 *
 * Derived from official NXP open-source Android 17 / Linux 6.18 NFC driver:
 *   https://github.com/nxp-nfc-infra/nfcandroid_platform_drivers.git
 *   Tag: NFC_AR_01_001E_17.02.00_OpnSrc (commit 1c18b6dc4802, drivers/pn7160/nxp-6.18/nfc)
 */
#ifndef _NXP_NFC_I2C_DRV_H_
#define _NXP_NFC_I2C_DRV_H_

#include <linux/i2c.h>
#include <linux/spinlock.h>

#define NFC_I2C_DRV_STR			"nxp-nfc-i2c"
#define NFC_I2C_DEV_ID			"nxpnfc"

struct i2c_dev {
	struct i2c_client *client;
	bool irq_enabled;
	spinlock_t irq_enabled_lock;
	bool irq_wake_up;
};

int nfc_i2c_dev_probe(struct i2c_client *client);
void nfc_i2c_dev_remove(struct i2c_client *client);
int nfc_i2c_dev_suspend(struct device *device);
int nfc_i2c_dev_resume(struct device *device);

#endif /* _NXP_NFC_I2C_DRV_H_ */
