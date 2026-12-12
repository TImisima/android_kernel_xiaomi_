/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Shared internal interface between PM8150B SMB5 Type-C port, psyche USB PSY,
 * TCPM Xiaomi UVDM/PPS bridge, Dual LN8000 charge pumps, and PPS policy manager.
 */
#ifndef _LINUX_USB_PSYCHE_TCPM_CP_H
#define _LINUX_USB_PSYCHE_TCPM_CP_H

#include <linux/types.h>

#define PSYCHE_MAX_APDOS	7

struct psyche_pps_apdo {
	u8 pos;		/* 1-based PDO index */
	u32 min_mv;
	u32 max_mv;
	u32 max_ma;
};

struct psyche_tcpm_pps_caps {
	bool attached;
	bool pd_capable;
	bool pps_supported;
	bool pps_active;
	bool verify_in_progress;
	bool usbpd_verified;
	bool sink_ready;
	u16 adapter_svid;
	u16 adapter_id;
	u32 supply_mv;
	u32 current_limit_ma;
	u32 best_apdo_min_mv;
	u32 best_apdo_max_mv;
	u32 best_apdo_max_ma;
	u32 best_apdo_max_mw;
	u8 nr_apdos;
	struct psyche_pps_apdo apdos[PSYCHE_MAX_APDOS];
};

enum psyche_quick_charge_type {
	PSYCHE_QC_NONE = 0,
	PSYCHE_QC_FAST = 1,	/* >= 15W (9V PD) */
	PSYCHE_QC_FLASH = 2,	/* >= 27W (PPS non-verified / 30W) */
	PSYCHE_QC_TURBO = 3,	/* >= 45W (Xiaomi 55W/67W verified PPS) */
	PSYCHE_QC_SUPER = 4,
};

/* psyche_usb_psy (drivers/usb/gadget/udc/core.c) */
#if IS_ENABLED(CONFIG_USB_GADGET)
bool psyche_usb_psy_is_udc_online(void);
void psyche_usb_psy_set_fg_charging(bool charging);
void psyche_usb_psy_set_vbus_present(bool online);
void psyche_usb_psy_set_vbus_state(bool online, u32 mv, u32 ma, bool pd, bool dcp);
void psyche_usb_psy_set_pd_capable(bool pd_capable);
void psyche_usb_psy_set_pps_info(bool pps_active, u32 apdo_max_w, int qc_type);
void psyche_usb_psy_set_pd_auth(bool auth);
bool psyche_usb_psy_get_pd_auth(void);
void psyche_usb_psy_notify_changed(void);
#else
static inline bool psyche_usb_psy_is_udc_online(void) { return false; }
static inline void psyche_usb_psy_set_fg_charging(bool charging) {}
static inline void psyche_usb_psy_set_vbus_present(bool online) {}
static inline void psyche_usb_psy_set_vbus_state(bool online, u32 mv, u32 ma, bool pd, bool dcp) {}
static inline void psyche_usb_psy_set_pd_capable(bool pd_capable) {}
static inline void psyche_usb_psy_set_pps_info(bool pps_active, u32 apdo_max_w, int qc_type) {}
static inline void psyche_usb_psy_set_pd_auth(bool auth) {}
static inline bool psyche_usb_psy_get_pd_auth(void) { return false; }
static inline void psyche_usb_psy_notify_changed(void) {}
#endif

/* PM8150B SMB5 charger control (drivers/usb/typec/tcpm/qcom/qcom_pmic_typec_port.c) */
#if IS_ENABLED(CONFIG_TYPEC_QCOM_PMIC)
int psyche_smb5_set_cp_mode(bool enable);
int psyche_smb5_set_charging_enable(bool enable);
bool psyche_smb5_is_usbin_ov(void);
int psyche_smb5_get_usbin_status(u32 *icl_ma, bool *ov, bool *plugin, u8 *chg_sts);
#else
static inline int psyche_smb5_set_cp_mode(bool enable) { return -ENODEV; }
static inline int psyche_smb5_set_charging_enable(bool enable) { return -ENODEV; }
static inline bool psyche_smb5_is_usbin_ov(void) { return false; }
static inline int psyche_smb5_get_usbin_status(u32 *icl_ma, bool *ov, bool *plugin, u8 *chg_sts)
{
	return -ENODEV;
}
#endif

/* TCPM PPS & Xiaomi UVDM bridge (drivers/usb/typec/tcpm/tcpm.c) */
#if IS_ENABLED(CONFIG_TYPEC_TCPM)
int psyche_tcpm_get_pps_caps(struct psyche_tcpm_pps_caps *caps);
int psyche_tcpm_pps_request(bool activate, u32 mv, u32 ma);
void psyche_tcpm_register_cp_notifier(void (*cb)(void));
void psyche_tcpm_unregister_cp_notifier(void (*cb)(void));
#else
static inline int psyche_tcpm_get_pps_caps(struct psyche_tcpm_pps_caps *caps) { return -ENODEV; }
static inline int psyche_tcpm_pps_request(bool activate, u32 mv, u32 ma) { return -ENODEV; }
static inline void psyche_tcpm_register_cp_notifier(void (*cb)(void)) {}
static inline void psyche_tcpm_unregister_cp_notifier(void (*cb)(void)) {}
#endif

/* Dual Lionsemi LN8000 charge pump API (drivers/power/supply/ln8000_charger.c) */
struct ln8000_psyche_status {
	bool present;
	bool chg_en;
	bool vbat_regulated;
	bool iin_regulated;
	bool vbus_ov;
	bool vbat_ov;
	bool ibus_ocp;
	bool tdie_alarm;
	bool tdie_shutdown;
	bool vbus_present;
	int vbus_mv;
	int vbat_mv;
	int ibus_ma;
	int tdie_dc;	/* tenths of degC */
	u8 sys_sts;
	u8 safety_sts;
};

#if IS_ENABLED(CONFIG_CHARGER_LN8000_PSYCHE)
bool ln8000_psyche_is_ready(bool slave);
int ln8000_psyche_set_charging(bool slave, bool enable);
int ln8000_psyche_set_rcp(bool slave, bool enable);
int ln8000_psyche_set_adc_active(bool slave, bool active);
int ln8000_psyche_get_status(bool slave, struct ln8000_psyche_status *st);
#else
static inline bool ln8000_psyche_is_ready(bool slave) { return false; }
static inline int ln8000_psyche_set_charging(bool slave, bool enable) { return -ENODEV; }
static inline int ln8000_psyche_set_rcp(bool slave, bool enable) { return -ENODEV; }
static inline int ln8000_psyche_set_adc_active(bool slave, bool active) { return -ENODEV; }
static inline int ln8000_psyche_get_status(bool slave, struct ln8000_psyche_status *st)
{
	return -ENODEV;
}
#endif

#endif /* _LINUX_USB_PSYCHE_TCPM_CP_H */
