// SPDX-License-Identifier: GPL-2.0-only
/*
 * Xiaomi 12X (psyche) USB-PD PPS + Dual LN8000 Direct Charge Policy Manager
 *
 * Coordinates ACK 6.18 TCPM (with Xiaomi SVID 0x2717 UVDM authentication via
 * /vendor/bin/batterysecret), PM8150B SMB5 main charger pause/resume, TI
 * bq27z561 fuel gauge telemetry, and Dual Lionsemi LN8000 2:1 charge pumps.
 *
 * Supports:
 *  - Verified Xiaomi / CUKTECH 55W-67W PPS (Dual LN8000, up to 11V / 5.5A)
 *  - Standard unverified USB-PD PPS (Master LN8000, up to 10V / 3.0A)
 *  - Clean fallback to PM8150B SMB5 9V PD during taper, thermal limits, or faults
 */

#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/power_supply.h>
#include <linux/usb/psyche_tcpm_cp.h>
#include <linux/workqueue.h>

static bool cp_enable = true;

static void psyche_cp_tcpm_cb(void);

static int cp_enable_param_set(const char *val, const struct kernel_param *kp)
{
	int ret = param_set_bool(val, kp);

	if (!ret)
		psyche_cp_tcpm_cb();
	return ret;
}

static const struct kernel_param_ops cp_enable_param_ops = {
	.set = cp_enable_param_set,
	.get = param_get_bool,
};
module_param_cb(enable, &cp_enable_param_ops, &cp_enable, 0644);
MODULE_PARM_DESC(enable, "Enable PPS + Dual LN8000 direct charging (default: true)");

static unsigned int cp_max_ibus_ma = 6100;
module_param_named(max_ibus_ma, cp_max_ibus_ma, uint, 0644);
MODULE_PARM_DESC(max_ibus_ma, "Maximum verified PPS input bus current in mA (default: 6100)");

static unsigned int cp_max_vbat_mv = 4520;
module_param_named(max_vbat_mv, cp_max_vbat_mv, uint, 0644);
MODULE_PARM_DESC(max_vbat_mv, "Charge pump FFC CV ceiling voltage in mV (default: 4520)");

#define CP_MIN_VBAT_MV			3400
#define CP_ENTRY_MAX_VBAT_MV		4490
#define CP_ENTRY_MAX_SOC		92
#define CP_MIN_TBAT_DC			100	/* 10.0 C */
#define CP_MAX_TBAT_DC			465	/* 46.5 C exit (stock warm JEITA 48 C) */
#define CP_RECOVER_TBAT_DC		420	/* 42.0 C resume */
#define CP_MAX_TDIE_DC			950	/* 95.0 C exit */
#define CP_MAX_VBUS_MV			11000
#define CP_MIN_VBUS_MV			6000
#define CP_UNVERIFIED_MAX_IBUS_MA	5000
#define CP_SINGLE_CP_MAX_IBUS_MA	3200
#define CP_SLAVE_ENABLE_IBUS_MA		1600
#define CP_SLAVE_ENGAGE_MASTER_MA	1000
#define CP_SLAVE_TAPER_IBUS_MA		400
#define CP_TAPER_DONE_IBUS_MA		650
#define CP_PPS_VOLT_STEP_MV		20
#define CP_PPS_CURR_STEP_MA		50

enum cp_state {
	CP_STATE_IDLE = 0,
	CP_STATE_WAIT_VERIFY,
	CP_STATE_ENTRY_SMB_PAUSE,
	CP_STATE_ENTRY_TUNE_VBUS,
	CP_STATE_ENTRY_ENABLE_CP,
	CP_STATE_TUNE,
	CP_STATE_EXIT,
};

static const char * const cp_state_names[] = {
	[CP_STATE_IDLE]			= "IDLE",
	[CP_STATE_WAIT_VERIFY]		= "WAIT_VERIFY",
	[CP_STATE_ENTRY_SMB_PAUSE]	= "ENTRY_SMB_PAUSE",
	[CP_STATE_ENTRY_TUNE_VBUS]	= "ENTRY_TUNE_VBUS",
	[CP_STATE_ENTRY_ENABLE_CP]	= "ENTRY_ENABLE_CP",
	[CP_STATE_TUNE]			= "TUNE",
	[CP_STATE_EXIT]			= "EXIT",
};

struct psyche_pd_cp {
	struct device *dev;
	struct mutex lock;
	struct delayed_work sm_work;
	struct power_supply *bat_psy;

	enum cp_state state;
	unsigned long wait_start_jiffies;
	unsigned long last_pps_req_jiffies;
	unsigned long last_log_jiffies;
	unsigned long slave_engage_jiffies;

	bool smb_paused;
	bool slave_enabled;
	bool taper_done;
	bool thermal_paused;
	bool was_verified;
	bool awake;

	u32 req_mv;
	u32 req_ma;
	u32 last_sent_mv;
	u32 last_sent_ma;
	int vbus_tune_tries;
	int taper_count;
	int high_vbat_count;
	int fault_count;
	int step_idx;
	int step_debounce;
	int therm_level;
	int slave_taper_cnt;
};

static struct psyche_pd_cp *g_cp;

static void psyche_cp_tcpm_cb(void)
{
	struct psyche_pd_cp *cp = READ_ONCE(g_cp);

	if (cp)
		mod_delayed_work(system_wq, &cp->sm_work, msecs_to_jiffies(50));
}

static bool psyche_cp_read_battery(struct psyche_pd_cp *cp,
				   int *vbat_mv, int *ibat_ma,
				   int *tbat_dc, int *soc)
{
	union power_supply_propval val = { };

	if (!cp->bat_psy)
		cp->bat_psy = power_supply_get_by_name("battery");
	if (!cp->bat_psy)
		return false;

	if (power_supply_get_property(cp->bat_psy, POWER_SUPPLY_PROP_VOLTAGE_NOW, &val))
		return false;
	*vbat_mv = val.intval / 1000;

	if (power_supply_get_property(cp->bat_psy, POWER_SUPPLY_PROP_CURRENT_NOW, &val))
		*ibat_ma = 0;
	else
		*ibat_ma = val.intval / 1000;

	if (power_supply_get_property(cp->bat_psy, POWER_SUPPLY_PROP_TEMP, &val))
		*tbat_dc = 300;
	else
		*tbat_dc = val.intval;

	if (power_supply_get_property(cp->bat_psy, POWER_SUPPLY_PROP_CAPACITY, &val))
		*soc = 50;
	else
		*soc = val.intval;

	return true;
}

static void psyche_cp_compute_limits(struct psyche_pd_cp *cp,
				     const struct psyche_tcpm_pps_caps *caps,
				     int vbat_mv, int tbat_dc, int max_tdie_dc,
				     bool dual_cp, bool update_hyst,
				     u32 *out_ibus_ma, u32 *out_ibat_ma)
{
	static const int step_up_mv[3] = { 4420, 4480, 4510 };
	static const u32 step_ibat_ma[4] = { 12200, 9600, 7400, 5600 };
	u32 max_ibus, ibus_therm, ibat_step, ibus_from_ibat;

	if (caps->usbpd_verified)
		max_ibus = min_t(u32, caps->best_apdo_max_ma, clamp_t(u32, cp_max_ibus_ma, 1500, 6200));
	else
		max_ibus = min_t(u32, caps->best_apdo_max_ma, CP_UNVERIFIED_MAX_IBUS_MA);

	if (!dual_cp)
		max_ibus = min_t(u32, max_ibus, CP_SINGLE_CP_MAX_IBUS_MA);

	/* Battery temperature derating with 1.5 C hysteresis (decicelsius, aligned toward 48 C JEITA) */
	if (update_hyst) {
		if (tbat_dc >= 445)
			cp->therm_level = max(cp->therm_level, 3);
		else if (tbat_dc >= 425)
			cp->therm_level = max(cp->therm_level, 2);
		else if (tbat_dc >= 400)
			cp->therm_level = max(cp->therm_level, 1);

		if (cp->therm_level >= 3 && tbat_dc <= 430)
			cp->therm_level = 2;
		if (cp->therm_level >= 2 && tbat_dc <= 410)
			cp->therm_level = 1;
		if (cp->therm_level >= 1 && tbat_dc <= 385)
			cp->therm_level = 0;
	}

	if (tbat_dc < 150)
		ibus_therm = 2400;
	else if (cp->therm_level == 0)
		ibus_therm = max_ibus;
	else if (cp->therm_level == 1)
		ibus_therm = dual_cp ? 4500 : 3000;
	else if (cp->therm_level == 2)
		ibus_therm = 3200;
	else
		ibus_therm = 2000;

	/* LN8000 die temperature derating */
	if (max_tdie_dc >= 880)
		ibus_therm = min_t(u32, ibus_therm, 2000);
	else if (max_tdie_dc >= 800)
		ibus_therm = min_t(u32, ibus_therm, 3200);

	/*
	 * Step-charge progression with hysteresis (3-tick debounce up, 120 mV
	 * hysteresis down) avoids premature permanent lock-in to low current on
	 * aged high-impedance cells while letting the smooth 20 mV PPS CV loop
	 * enforce vbat_ceil_mv continuously.
	 */
	if (update_hyst) {
		if (vbat_mv < 4200) {
			cp->step_idx = 0;
			cp->step_debounce = 0;
		} else if (cp->step_idx > 0 && vbat_mv < step_up_mv[cp->step_idx - 1] - 120) {
			cp->step_idx--;
			cp->step_debounce = 0;
		} else if (cp->step_idx < 3 && vbat_mv >= step_up_mv[cp->step_idx]) {
			if (++cp->step_debounce >= 3) {
				cp->step_idx++;
				cp->step_debounce = 0;
			}
		} else {
			cp->step_debounce = 0;
		}
	}

	ibat_step = step_ibat_ma[clamp_t(int, cp->step_idx, 0, 3)];
	if (!caps->usbpd_verified)
		ibat_step = min_t(u32, ibat_step, 10000);
	if (!dual_cp)
		ibat_step = min_t(u32, ibat_step, 6200);

	/* 2:1 charge pump: Ibat ~= 2 * Ibus - Isys (allow ~200mA bus headroom for system load) */
	ibus_from_ibat = ibat_step / 2 + 200;

	*out_ibus_ma = min3(max_ibus, ibus_therm, ibus_from_ibat);
	*out_ibus_ma = max_t(u32, *out_ibus_ma, 1000);
	*out_ibat_ma = ibat_step;
}

static void psyche_cp_force_stop(struct psyche_pd_cp *cp, bool attached,
				 const struct psyche_tcpm_pps_caps *caps)
{
	/* Strict hardware order: Slave OFF -> Master OFF -> Fixed PDO -> SMB5 ON */
	if (ln8000_psyche_is_ready(true)) {
		ln8000_psyche_set_charging(true, false);
		ln8000_psyche_set_adc_active(true, false);
	}
	cp->slave_enabled = false;

	if (ln8000_psyche_is_ready(false)) {
		ln8000_psyche_set_charging(false, false);
		ln8000_psyche_set_adc_active(false, false);
	}

	if (attached && caps && caps->pps_active)
		psyche_tcpm_pps_request(false, 0, 0);

	if (cp->smb_paused) {
		psyche_smb5_set_cp_mode(false);
		cp->smb_paused = false;
	}

	if (attached && caps && caps->pd_capable) {
		int qc = (caps->supply_mv >= 8500) ? PSYCHE_QC_FAST : PSYCHE_QC_NONE;

		psyche_usb_psy_set_pps_info(false, caps->best_apdo_max_mw / 1000, qc);
	} else {
		psyche_usb_psy_set_pps_info(false, 0, PSYCHE_QC_NONE);
	}

	cp->last_sent_mv = 0;
	cp->last_sent_ma = 0;
	cp->vbus_tune_tries = 0;
	cp->taper_count = 0;
	cp->high_vbat_count = 0;
	cp->fault_count = 0;
	cp->step_idx = 0;
	cp->step_debounce = 0;
	cp->therm_level = 0;
	cp->slave_taper_cnt = 0;
}

static void psyche_cp_move_state(struct psyche_pd_cp *cp, enum cp_state next)
{
	if (cp->state != next) {
		dev_info(cp->dev, "state %s -> %s\n",
			 cp_state_names[cp->state], cp_state_names[next]);
		cp->state = next;
		if (next != CP_STATE_IDLE) {
			if (!cp->awake) {
				pm_stay_awake(cp->dev);
				cp->awake = true;
			}
		} else if (cp->awake) {
			pm_relax(cp->dev);
			cp->awake = false;
		}
	}
}

static int psyche_cp_send_pps(struct psyche_pd_cp *cp, u32 mv, u32 ma, bool force)
{
	int ret;

	mv = (mv / CP_PPS_VOLT_STEP_MV) * CP_PPS_VOLT_STEP_MV;
	ma = (ma / CP_PPS_CURR_STEP_MA) * CP_PPS_CURR_STEP_MA;

	if (!force && mv == cp->last_sent_mv && ma == cp->last_sent_ma &&
	    time_before(jiffies, cp->last_pps_req_jiffies + msecs_to_jiffies(4000)))
		return 0;

	ret = psyche_tcpm_pps_request(true, mv, ma);
	if (!ret) {
		cp->last_sent_mv = mv;
		cp->last_sent_ma = ma;
		cp->last_pps_req_jiffies = jiffies;
	}
	return ret;
}

static void psyche_cp_sm_work(struct work_struct *work)
{
	struct psyche_pd_cp *cp = container_of(work, struct psyche_pd_cp, sm_work.work);
	struct psyche_tcpm_pps_caps caps = { };
	struct ln8000_psyche_status m_st = { }, s_st = { };
	int vbat_mv = 0, ibat_ma = 0, tbat_dc = 300, soc = 50;
	unsigned int next_ms = 500;
	u32 target_ibus_ma = 0, target_ibat_ma = 0;
	u32 vbat_ceil_mv = clamp_t(u32, cp_max_vbat_mv, 4200, 4540);
	int ret;

	mutex_lock(&cp->lock);

	ret = psyche_tcpm_get_pps_caps(&caps);
	if (ret || !caps.attached || !caps.pd_capable || !caps.pps_supported || !cp_enable) {
		if (cp->state != CP_STATE_IDLE || cp->smb_paused) {
			psyche_cp_force_stop(cp, caps.attached, &caps);
			psyche_cp_move_state(cp, CP_STATE_IDLE);
		}
		if (!caps.attached) {
			cp->taper_done = false;
			cp->thermal_paused = false;
			cp->was_verified = false;
		}
		mutex_unlock(&cp->lock);
		return;
	}

	/* If charger just upgraded from unverified to verified Xiaomi PPS, re-evaluate from ANY state */
	if (caps.usbpd_verified && !cp->was_verified) {
		dev_info(cp->dev, "Xiaomi PD verified mid-session (state=%s), re-evaluating high-power APDO (%umV/%umA)\n",
			 cp_state_names[cp->state], caps.best_apdo_max_mv, caps.best_apdo_max_ma);
		cp->was_verified = true;
		cp->taper_done = false;
		if (cp->state == CP_STATE_TUNE || cp->state == CP_STATE_ENTRY_TUNE_VBUS ||
		    cp->state == CP_STATE_ENTRY_ENABLE_CP)
			psyche_cp_move_state(cp, CP_STATE_EXIT);
	}

	if (!psyche_cp_read_battery(cp, &vbat_mv, &ibat_ma, &tbat_dc, &soc)) {
		next_ms = 1000;
		goto resched;
	}

	if (ln8000_psyche_is_ready(false))
		ln8000_psyche_get_status(false, &m_st);
	if (ln8000_psyche_is_ready(true))
		ln8000_psyche_get_status(true, &s_st);

	switch (cp->state) {
	case CP_STATE_IDLE:
		if (!ln8000_psyche_is_ready(false)) {
			next_ms = 2000;
			break;
		}
		if (cp->taper_done) {
			if ((vbat_mv < 4250 && soc < 90) || (soc < 82 && vbat_mv < 4380))
				cp->taper_done = false;
			else {
				next_ms = 3000;
				break;
			}
		}
		if (cp->thermal_paused) {
			if (tbat_dc <= CP_RECOVER_TBAT_DC && m_st.tdie_dc < 700) {
				cp->thermal_paused = false;
				dev_info(cp->dev, "thermal recovered (tbat=%d dC), resuming CP\n", tbat_dc);
			} else {
				next_ms = 2000;
				break;
			}
		}
		cp->wait_start_jiffies = jiffies;
		psyche_cp_move_state(cp, CP_STATE_WAIT_VERIFY);
		next_ms = 200;
		break;

	case CP_STATE_WAIT_VERIFY: {
		unsigned long elapsed_ms = jiffies_to_msecs(jiffies - cp->wait_start_jiffies);
		bool wait_more = false;

		if (caps.verify_in_progress && elapsed_ms < 8000) {
			wait_more = true;
		} else if (caps.usbpd_verified) {
			/* Wait briefly until GET_SOURCE_CAP finishes and port is SNK_READY */
			if (!caps.sink_ready && elapsed_ms < 6000)
				wait_more = true;
		} else if (caps.adapter_svid == 0x2717 && elapsed_ms < 5000) {
			/* Give batterysecret time to complete Xiaomi 0x2717 auth */
			wait_more = true;
		} else if (elapsed_ms < 2500) {
			/* Wait for Discover SVIDs + batterysecret wakeup */
			wait_more = true;
		}

		if (wait_more) {
			next_ms = 250;
			break;
		}

		/* Check entry safety bounds before touching SMB5 or PPS */
		if (caps.best_apdo_max_mv < 9000 || caps.best_apdo_max_ma < 2000) {
			dev_info(cp->dev, "APDO too weak (%u-%umV %umA), waiting on SMB5\n",
				 caps.best_apdo_min_mv, caps.best_apdo_max_mv, caps.best_apdo_max_ma);
			psyche_cp_move_state(cp, CP_STATE_IDLE);
			next_ms = 3000;
			break;
		}
		if (vbat_mv < CP_MIN_VBAT_MV) {
			/* Low battery: wait for SMB5 pre-charge above 3.4V without latching taper_done */
			dev_info(cp->dev, "Vbat=%dmV below CP min %dmV, waiting for SMB5 pre-charge\n",
				 vbat_mv, CP_MIN_VBAT_MV);
			psyche_cp_move_state(cp, CP_STATE_IDLE);
			next_ms = 2000;
			break;
		}
		if (soc >= CP_ENTRY_MAX_SOC || (vbat_mv >= CP_ENTRY_MAX_VBAT_MV && soc >= 85)) {
			dev_info(cp->dev, "Vbat=%dmV SOC=%d%% near full, staying on SMB5 CV\n",
				 vbat_mv, soc);
			cp->taper_done = true;
			psyche_cp_move_state(cp, CP_STATE_IDLE);
			next_ms = 3000;
			break;
		}
		if (tbat_dc < CP_MIN_TBAT_DC || tbat_dc >= CP_MAX_TBAT_DC) {
			dev_info(cp->dev, "Tbat=%d dC outside CP range, staying on SMB5\n", tbat_dc);
			cp->thermal_paused = true;
			psyche_cp_move_state(cp, CP_STATE_IDLE);
			next_ms = 2000;
			break;
		}

		cp->was_verified = caps.usbpd_verified;
		dev_info(cp->dev,
			 "entering PPS CP: verified=%d svid=0x%04x apdo=%u-%umV/%umA (%uW) vbat=%dmV tbat=%d.%dC soc=%d%%\n",
			 caps.usbpd_verified, caps.adapter_svid,
			 caps.best_apdo_min_mv, caps.best_apdo_max_mv,
			 caps.best_apdo_max_ma, caps.best_apdo_max_mw / 1000,
			 vbat_mv, tbat_dc / 10, abs(tbat_dc % 10), soc);
		psyche_cp_move_state(cp, CP_STATE_ENTRY_SMB_PAUSE);
		next_ms = 50;
		break;
	}

	case CP_STATE_ENTRY_SMB_PAUSE:
		if (caps.verify_in_progress) {
			psyche_cp_move_state(cp, CP_STATE_WAIT_VERIFY);
			next_ms = 250;
			break;
		}
		ret = psyche_smb5_set_cp_mode(true);
		if (ret) {
			dev_err(cp->dev, "failed to pause SMB5: %d\n", ret);
			psyche_cp_move_state(cp, CP_STATE_IDLE);
			next_ms = 2000;
			break;
		}
		cp->smb_paused = true;
		ln8000_psyche_set_adc_active(false, true);
		if (ln8000_psyche_is_ready(true))
			ln8000_psyche_set_adc_active(true, true);
		msleep(40);
		ln8000_psyche_get_status(false, &m_st);

		/* Verify unloaded OCV is safely below CV ceiling before starting PPS */
		{
			int ref_vbat = m_st.vbat_mv > 3000 ? m_st.vbat_mv : vbat_mv;
			u32 max_v = min_t(u32, caps.best_apdo_max_mv, CP_MAX_VBUS_MV);
			u32 min_v = max_t(u32, caps.best_apdo_min_mv, CP_MIN_VBUS_MV);
			bool has_slave = ln8000_psyche_is_ready(true);

			if (ref_vbat >= (int)vbat_ceil_mv - 30) {
				dev_info(cp->dev, "unloaded Vbat=%dmV already near ceiling %umV, staying on SMB5\n",
					 ref_vbat, vbat_ceil_mv);
				cp->taper_done = true;
				psyche_cp_move_state(cp, CP_STATE_EXIT);
				next_ms = 100;
				break;
			}

			cp->step_idx = 0;
			cp->step_debounce = 0;
			cp->therm_level = 0;
			psyche_cp_compute_limits(cp, &caps, ref_vbat, tbat_dc, m_st.tdie_dc,
						 has_slave, true,
						 &target_ibus_ma, &target_ibat_ma);
			cp->req_mv = clamp_t(u32, ref_vbat * 2 + 240, min_v, max_v);
			cp->req_ma = clamp_t(u32, target_ibus_ma, 1500, caps.best_apdo_max_ma);
		}
		cp->vbus_tune_tries = 0;
		psyche_cp_move_state(cp, CP_STATE_ENTRY_TUNE_VBUS);
		next_ms = 80;
		break;

	case CP_STATE_ENTRY_TUNE_VBUS: {
		int ref_vbat = m_st.vbat_mv > 3000 ? m_st.vbat_mv : vbat_mv;
		int low_mv = ref_vbat * 2 + 120;
		int mid_mv = ref_vbat * 2 + 260;
		int high_mv = ref_vbat * 2 + 420;
		u32 max_v = min_t(u32, caps.best_apdo_max_mv, CP_MAX_VBUS_MV);
		u32 min_v = max_t(u32, caps.best_apdo_min_mv, CP_MIN_VBUS_MV);

		if (caps.verify_in_progress) {
			psyche_cp_move_state(cp, CP_STATE_EXIT);
			next_ms = 50;
			break;
		}

		ret = psyche_cp_send_pps(cp, cp->req_mv, cp->req_ma, cp->vbus_tune_tries == 0);
		if (ret) {
			dev_warn(cp->dev, "PPS request %umV/%umA failed (%d), try %d\n",
				 cp->req_mv, cp->req_ma, ret, cp->vbus_tune_tries);
			if (++cp->vbus_tune_tries > 8) {
				psyche_cp_move_state(cp, CP_STATE_EXIT);
				next_ms = 100;
			} else {
				next_ms = 250;
			}
			break;
		}

		msleep(60);
		ln8000_psyche_get_status(false, &m_st);
		ref_vbat = m_st.vbat_mv > 3000 ? m_st.vbat_mv : vbat_mv;
		low_mv = ref_vbat * 2 + 120;
		mid_mv = ref_vbat * 2 + 260;
		high_mv = ref_vbat * 2 + 420;

		if (m_st.vbus_mv >= low_mv && m_st.vbus_mv <= high_mv) {
			dev_info(cp->dev, "VBUS pre-tuned: vbus=%dmV (2*vbat=%dmV) in %d tries\n",
				 m_st.vbus_mv, ref_vbat * 2, cp->vbus_tune_tries);
			psyche_cp_move_state(cp, CP_STATE_ENTRY_ENABLE_CP);
			next_ms = 50;
			break;
		}

		if (m_st.vbus_mv < low_mv) {
			u32 step = clamp_t(int, mid_mv - m_st.vbus_mv, 40, 200);

			step = (step / CP_PPS_VOLT_STEP_MV) * CP_PPS_VOLT_STEP_MV;
			cp->req_mv = min_t(u32, cp->req_mv + step, max_v);
		} else {
			u32 step = clamp_t(int, m_st.vbus_mv - mid_mv, 40, 200);

			step = (step / CP_PPS_VOLT_STEP_MV) * CP_PPS_VOLT_STEP_MV;
			cp->req_mv = max_t(u32, cp->req_mv > step ? cp->req_mv - step : min_v, min_v);
		}

		if (++cp->vbus_tune_tries > 20) {
			dev_warn(cp->dev, "VBUS tune timeout (vbus=%dmV target=%d..%dmV), fallback SMB5\n",
				 m_st.vbus_mv, low_mv, high_mv);
			psyche_cp_move_state(cp, CP_STATE_EXIT);
			next_ms = 100;
			break;
		}
		next_ms = 120;
		break;
	}

	case CP_STATE_ENTRY_ENABLE_CP: {
		u32 max_v = min_t(u32, caps.best_apdo_max_mv, CP_MAX_VBUS_MV);

		/*
		 * Always start on master LN8000 alone first; slave LN8000 is
		 * engaged dynamically in CP_STATE_TUNE once master carries
		 * >= CP_SLAVE_ENGAGE_MASTER_MA with RCP active and positive
		 * Vbus headroom, preventing reverse-current standby on slave.
		 */
		ret = ln8000_psyche_set_charging(false, true);
		if (ret) {
			dev_err(cp->dev, "failed to enable master LN8000: %d\n", ret);
			psyche_cp_move_state(cp, CP_STATE_EXIT);
			next_ms = 100;
			break;
		}

		/* Pre-compensate initial IR drop when master begins switching */
		cp->req_mv = min_t(u32, cp->req_mv + 80, max_v);
		psyche_cp_send_pps(cp, cp->req_mv, cp->req_ma, true);
		msleep(30);

		ln8000_psyche_get_status(false, &m_st);
		if (!m_st.chg_en) {
			dev_warn(cp->dev, "master LN8000 did not enter switching (sys=0x%02x vbus=%dmV vbat=%dmV)\n",
				 m_st.sys_sts, m_st.vbus_mv, m_st.vbat_mv);
			if (++cp->fault_count >= 3) {
				psyche_cp_move_state(cp, CP_STATE_EXIT);
				next_ms = 100;
			} else {
				cp->req_mv = min_t(u32, cp->req_mv + 60, CP_MAX_VBUS_MV);
				psyche_cp_move_state(cp, CP_STATE_ENTRY_TUNE_VBUS);
				next_ms = 150;
			}
			break;
		}

		{
			u32 max_w = caps.best_apdo_max_mw / 1000;
			int qc = caps.usbpd_verified && max_w >= 45 ? PSYCHE_QC_TURBO :
				 (max_w >= 25 ? PSYCHE_QC_FLASH : PSYCHE_QC_FAST);

			psyche_usb_psy_set_pps_info(true, max_w, qc);
		}
		cp->fault_count = 0;
		cp->last_log_jiffies = jiffies - msecs_to_jiffies(5000);
		psyche_cp_move_state(cp, CP_STATE_TUNE);
		next_ms = 250;
		break;
	}

	case CP_STATE_TUNE: {
		int total_ibus, eff_vbat, eff_ibat, max_tdie;
		u32 max_v = min_t(u32, caps.best_apdo_max_mv, CP_MAX_VBUS_MV);
		u32 min_v = max_t(u32, caps.best_apdo_min_mv, CP_MIN_VBUS_MV);
		bool cp_fault;

		if (caps.verify_in_progress || !caps.pps_active) {
			psyche_cp_move_state(cp, CP_STATE_EXIT);
			next_ms = 50;
			break;
		}

		max_tdie = cp->slave_enabled ? max(m_st.tdie_dc, s_st.tdie_dc) : m_st.tdie_dc;
		cp_fault = m_st.vbus_ov || m_st.vbat_ov || m_st.ibus_ocp || m_st.tdie_shutdown ||
			   (cp->slave_enabled && (s_st.vbus_ov || s_st.ibus_ocp || s_st.tdie_shutdown));

		if (cp_fault || !m_st.chg_en) {
			dev_warn(cp->dev,
				 "CP fault/stop: m_en=%d s_en=%d m_sys=0x%02x m_saf=0x%02x vbus=%dmV vbat=%dmV tdie=%d\n",
				 m_st.chg_en, s_st.chg_en, m_st.sys_sts, m_st.safety_sts,
				 m_st.vbus_mv, m_st.vbat_mv, max_tdie);
			psyche_cp_move_state(cp, CP_STATE_EXIT);
			next_ms = 100;
			break;
		}

		if (cp->slave_enabled && !s_st.chg_en && !cp_fault) {
			dev_info(cp->dev, "slave LN8000 exited switching (sys=0x%02x), continuing on master\n",
				 s_st.sys_sts);
			ln8000_psyche_set_charging(true, false);
			cp->slave_enabled = false;
		}

		if (tbat_dc < CP_MIN_TBAT_DC || tbat_dc >= CP_MAX_TBAT_DC || max_tdie >= CP_MAX_TDIE_DC) {
			dev_warn(cp->dev, "thermal exit: tbat=%d dC tdie=%d dC\n", tbat_dc, max_tdie);
			cp->thermal_paused = true;
			psyche_cp_move_state(cp, CP_STATE_EXIT);
			next_ms = 100;
			break;
		}

		eff_vbat = max(m_st.vbat_mv, vbat_mv);
		total_ibus = m_st.ibus_ma + (cp->slave_enabled ? s_st.ibus_ma : 0);
		eff_ibat = max(ibat_ma, 0);

		/* Hard emergency battery over-voltage ceiling */
		if (eff_vbat >= vbat_ceil_mv + 40) {
			if (++cp->high_vbat_count >= 2) {
				dev_warn(cp->dev, "Vbat ceiling reached (%dmV), exiting to SMB5\n", eff_vbat);
				cp->taper_done = true;
				psyche_cp_move_state(cp, CP_STATE_EXIT);
				next_ms = 100;
				break;
			}
		} else {
			cp->high_vbat_count = 0;
		}

		psyche_cp_compute_limits(cp, &caps, eff_vbat, tbat_dc, max_tdie,
					 cp->slave_enabled, true,
					 &target_ibus_ma, &target_ibat_ma);

		/* Disable slave CP during CV taper if either chip current drops < 400 mA for 3 ticks */
		if (cp->slave_enabled &&
		    time_after(jiffies, cp->slave_engage_jiffies + msecs_to_jiffies(2000)) &&
		    eff_vbat >= vbat_ceil_mv - 80 &&
		    (m_st.ibus_ma < CP_SLAVE_TAPER_IBUS_MA || s_st.ibus_ma < CP_SLAVE_TAPER_IBUS_MA)) {
			if (++cp->slave_taper_cnt >= 3) {
				dev_info(cp->dev, "CV taper: disabling slave LN8000 (m=%dmA s=%dmA)\n",
					 m_st.ibus_ma, s_st.ibus_ma);
				ln8000_psyche_set_charging(true, false);
				cp->slave_enabled = false;
				cp->slave_taper_cnt = 0;
				psyche_cp_compute_limits(cp, &caps, eff_vbat, tbat_dc, m_st.tdie_dc,
							 false, false,
							 &target_ibus_ma, &target_ibat_ma);
			}
		} else {
			cp->slave_taper_cnt = 0;
			if (!cp->slave_enabled && ln8000_psyche_is_ready(true) &&
			    m_st.chg_en && m_st.ibus_ma >= CP_SLAVE_ENGAGE_MASTER_MA &&
			    m_st.vbus_mv >= eff_vbat * 2 + 120 &&
			    eff_vbat < (int)vbat_ceil_mv - 15 && soc < 90) {
				u32 dual_ibus = 0, dual_ibat = 0;

				psyche_cp_compute_limits(cp, &caps, eff_vbat, tbat_dc, max_tdie,
							 true, false, &dual_ibus, &dual_ibat);
				if (dual_ibus >= CP_SLAVE_ENABLE_IBUS_MA &&
				    !ln8000_psyche_set_charging(true, true)) {
					cp->slave_enabled = true;
					cp->slave_engage_jiffies = jiffies;
					cp->slave_taper_cnt = 0;
					target_ibus_ma = dual_ibus;
					target_ibat_ma = dual_ibat;
					/* Pre-bump Vbus to offset parallel current split droop */
					cp->req_mv = min_t(u32, cp->req_mv + 60, max_v);
					cp->req_ma = clamp_t(u32, dual_ibus, 1500, caps.best_apdo_max_ma);
					psyche_cp_send_pps(cp, cp->req_mv, cp->req_ma, true);
					dev_info(cp->dev, "engaged slave LN8000 (m_ibus=%dmA vbus=%dmV -> req=%umV/%umA)\n",
						 m_st.ibus_ma, m_st.vbus_mv, cp->req_mv, cp->req_ma);
				}
			}
		}

		/* Taper completion check -> clean handoff to SMB5 CV topping */
		if (eff_vbat >= vbat_ceil_mv - 20 && total_ibus < CP_TAPER_DONE_IBUS_MA) {
			if (++cp->taper_count >= 5) {
				dev_info(cp->dev, "CP taper complete (vbat=%dmV ibus=%dmA), handing off to SMB5\n",
					 eff_vbat, total_ibus);
				cp->taper_done = true;
				psyche_cp_move_state(cp, CP_STATE_EXIT);
				next_ms = 100;
				break;
			}
		} else {
			cp->taper_count = 0;
		}

		/* Closed-loop PPS voltage regulation (20mV / 40mV steps) */
		if (eff_vbat > vbat_ceil_mv || m_st.vbat_regulated) {
			u32 dec = (eff_vbat > vbat_ceil_mv + 20) ? 40 : 20;

			cp->req_mv = max_t(u32, cp->req_mv > dec ? cp->req_mv - dec : min_v, min_v);
		} else if (total_ibus > (int)target_ibus_ma + 100 ||
			   eff_ibat > (int)target_ibat_ma + 250 ||
			   m_st.iin_regulated || (cp->slave_enabled && s_st.iin_regulated)) {
			u32 dec = (total_ibus > (int)target_ibus_ma + 400) ? 40 : 20;

			cp->req_mv = max_t(u32, cp->req_mv > dec ? cp->req_mv - dec : min_v, min_v);
		} else if (eff_vbat < (int)vbat_ceil_mv - 15 &&
			   total_ibus < (int)target_ibus_ma - 100 &&
			   eff_ibat < (int)target_ibat_ma - 200) {
			u32 inc;

			if ((int)target_ibus_ma - total_ibus > 1200 &&
			    eff_vbat < (int)vbat_ceil_mv - 100)
				inc = 80;
			else if ((int)target_ibus_ma - total_ibus > 600 &&
				 eff_vbat < (int)vbat_ceil_mv - 60)
				inc = 40;
			else
				inc = 20;

			cp->req_mv = min_t(u32, cp->req_mv + inc, max_v);
		}

		cp->req_ma = clamp_t(u32, target_ibus_ma, 1000, caps.best_apdo_max_ma);

		ret = psyche_cp_send_pps(cp, cp->req_mv, cp->req_ma, false);
		if (ret) {
			dev_warn(cp->dev, "PPS tune %umV/%umA error: %d\n", cp->req_mv, cp->req_ma, ret);
			if (++cp->fault_count >= 4) {
				psyche_cp_move_state(cp, CP_STATE_EXIT);
				next_ms = 100;
				break;
			}
		} else {
			cp->fault_count = 0;
		}

		if (time_after_eq(jiffies, cp->last_log_jiffies + msecs_to_jiffies(5000))) {
			cp->last_log_jiffies = jiffies;
			dev_info(cp->dev,
				 "PPS active: dual=%d step=%d req=%umV/%umA vbus=%dmV m_ibus=%dmA s_ibus=%dmA fg_vbat=%dmV fg_ibat=%dmA (~%d.%dW) tbat=%d.%dC tdie=%d.%dC\n",
				 cp->slave_enabled, cp->step_idx,
				 cp->req_mv, cp->req_ma, m_st.vbus_mv,
				 m_st.ibus_ma, cp->slave_enabled ? s_st.ibus_ma : 0,
				 vbat_mv, ibat_ma,
				 (vbat_mv * max(ibat_ma, 0)) / 1000000,
				 ((vbat_mv * max(ibat_ma, 0)) / 100000) % 10,
				 tbat_dc / 10, abs(tbat_dc % 10),
				 max_tdie / 10, abs(max_tdie % 10));
		}

		next_ms = (eff_vbat >= vbat_ceil_mv - 80 ||
			   (int)target_ibus_ma - total_ibus > 800) ? 200 : 350;
		break;
	}

	case CP_STATE_EXIT:
		psyche_cp_force_stop(cp, caps.attached, &caps);
		psyche_cp_move_state(cp, CP_STATE_IDLE);
		next_ms = 1000;
		break;
	}

resched:
	schedule_delayed_work(&cp->sm_work, msecs_to_jiffies(next_ms));
	mutex_unlock(&cp->lock);
}

static int psyche_pd_cp_probe(struct platform_device *pdev)
{
	struct psyche_pd_cp *cp;

	if (!of_machine_is_compatible("xiaomi,psyche"))
		return -ENODEV;

	cp = devm_kzalloc(&pdev->dev, sizeof(*cp), GFP_KERNEL);
	if (!cp)
		return -ENOMEM;

	cp->dev = &pdev->dev;
	device_init_wakeup(&pdev->dev, true);
	mutex_init(&cp->lock);
	INIT_DELAYED_WORK(&cp->sm_work, psyche_cp_sm_work);
	platform_set_drvdata(pdev, cp);

	WRITE_ONCE(g_cp, cp);
	psyche_tcpm_register_cp_notifier(psyche_cp_tcpm_cb);
	schedule_delayed_work(&cp->sm_work, msecs_to_jiffies(1500));

	dev_info(&pdev->dev, "psyche PPS + Dual LN8000 policy manager ready\n");
	return 0;
}

static void psyche_pd_cp_remove(struct platform_device *pdev)
{
	struct psyche_pd_cp *cp = platform_get_drvdata(pdev);

	psyche_tcpm_unregister_cp_notifier(psyche_cp_tcpm_cb);
	WRITE_ONCE(g_cp, NULL);
	cancel_delayed_work_sync(&cp->sm_work);

	mutex_lock(&cp->lock);
	psyche_cp_force_stop(cp, false, NULL);
	if (cp->awake) {
		pm_relax(cp->dev);
		cp->awake = false;
	}
	if (cp->bat_psy)
		power_supply_put(cp->bat_psy);
	mutex_unlock(&cp->lock);
}

static void psyche_pd_cp_shutdown(struct platform_device *pdev)
{
	struct psyche_pd_cp *cp = platform_get_drvdata(pdev);

	if (!cp)
		return;
	cancel_delayed_work_sync(&cp->sm_work);
	mutex_lock(&cp->lock);
	psyche_cp_force_stop(cp, false, NULL);
	if (cp->awake) {
		pm_relax(cp->dev);
		cp->awake = false;
	}
	mutex_unlock(&cp->lock);
}

static const struct of_device_id psyche_pd_cp_of_match[] = {
	{ .compatible = "xiaomi,psyche-pd-cp" },
	{ }
};
MODULE_DEVICE_TABLE(of, psyche_pd_cp_of_match);

static struct platform_driver psyche_pd_cp_driver = {
	.driver = {
		.name = "psyche-pd-cp",
		.of_match_table = psyche_pd_cp_of_match,
	},
	.probe = psyche_pd_cp_probe,
	.remove = psyche_pd_cp_remove,
	.shutdown = psyche_pd_cp_shutdown,
};
module_platform_driver(psyche_pd_cp_driver);

MODULE_AUTHOR("Antigravity / Xiaomi psyche 6.18");
MODULE_DESCRIPTION("Xiaomi 12X PPS + Dual LN8000 Fast Charge Policy Manager");
MODULE_LICENSE("GPL");
