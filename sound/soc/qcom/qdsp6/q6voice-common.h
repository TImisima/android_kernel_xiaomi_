/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef Q6VOICE_COMMON_H
#define Q6VOICE_COMMON_H

#include <linux/module.h>
#include <linux/platform_device.h>
#include <sound/pcm.h>
#include "q6voice-apr.h"
#include "q6voice.h"

enum voice_control { VSID, VOLUME, TX_MUTE, RX_MUTE, HOLD, NUM_CONTROLS };
enum voice_service { MVM, CVS, CVP, NUM_SERVICES };

struct voice_session {
	int be[2];
	unsigned int prepared;
	unsigned int control[NUM_CONTROLS];
	u16 port, handle[NUM_SERVICES];
	bool enabled, proc_attached, running, paused;
};

extern struct mutex voice_lock;
extern struct apr_device *voice_dev[NUM_SERVICES];
extern struct apr_driver q6mvm_driver, q6cvs_driver, q6cvp_driver;
extern struct platform_driver voice_dai_driver, voice_mailbox_driver;
extern struct mhi_driver voice_mhi_driver;
extern const char * const vsids[7];
extern int cvd_version;

int voice_reply(struct apr_device *dev, struct apr_resp_pkt *resp);
int voice_send(enum voice_service svc, u16 src, u16 dst, u32 op,
	       void *packet, size_t size, u16 *handle);
int voice_cmd(struct voice_session *s, enum voice_service svc, u32 op);
int voice_passive(struct voice_session *s, enum voice_service svc, u32 op);
void voice_service_down(enum voice_service svc);
int q6mvm_version(struct voice_session *s);
int q6mvm_dual_control(struct voice_session *s, bool enable);
int q6mvm_attach(struct voice_session *s, enum voice_service svc, bool attach);
int q6mvm_mailbox_locked(u64 adsp, u64 modem, u32 size);
int q6mvm_send_mailbox_config(u64 adsp, u64 modem, u32 size);
int q6cvp_configure(struct voice_session *s, bool create);
int q6cvp_volume(struct voice_session *s, unsigned int step);
int voice_mute(struct voice_session *s, bool rx, bool mute);
void q6voice_mhi_notify_adsp_state(bool online);
int voice_vote_get(void);
void voice_vote_put(void);
void voice_cancel_work(void);
int q6voice_mhi_start(void);
void q6voice_mhi_end(void);
void voice_stop_all(bool reset);
int voice_prepare(int path, int stream);
void voice_shutdown(int path, int stream);
int voice_control(int path, int index, long *value, bool write);
#endif
