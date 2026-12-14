/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __PSYCHE_RPMH_DIAG_H
#define __PSYCHE_RPMH_DIAG_H

#include <linux/types.h>

/* Private to the built-in drivers. No changes to provider objects. */
struct psyche_scalar {
	u32 addr, sleep, wake;
	bool have_sleep, have_wake, transition;
};

struct psyche_cache {
	u32 nr, overflow;
	struct psyche_scalar entries[256];
};

struct psyche_bcm {
	char name[9];
	u32 addr, enable_mask, commit_err_cnt;
	int last_commit_err;
	bool keepalive;
	u64 x[3], y[3];
};

struct psyche_bcms {
	u32 nr, overflow, pending;
	bool busy;
	struct psyche_bcm entries[64];
};

struct psyche_pd {
	const char *name;
	bool enabled, synced, peer_enabled;
	u32 corner, enable_corner, active_corner;
	int sleep;
};

struct psyche_pds {
	struct psyche_pd entries[7];
};

struct psyche_flush {
	struct psyche_cache cache;
	bool sampled, dirty;
	int batch_err;
};

void psyche_bcm_snapshot(struct psyche_bcms *out);
void psyche_pd_snapshot(struct psyche_pds *out, const struct psyche_cache *cache);
bool psyche_cmd_name(u32 addr, char *name);

/* 0089: the token is local to one invocation of the PSCI idle callback. */
struct psyche_exec;

struct psyche_profile {
	u64 entry, exit;
	bool mapped, entry_valid, exit_valid;
};

struct psyche_gdsc {
	u32 raw[8];
	u8 valid, on;
};

void psyche_pdc_read(struct psyche_profile *profile);
int psyche_pcie0_gdsc(bool collapse, u32 *raw);
void psyche_gcc_read(struct psyche_gdsc *snapshot);
struct psyche_exec *psyche_exec_begin(unsigned int cpu);
void psyche_exec_end(struct psyche_exec *attempt, int ret);

#endif
