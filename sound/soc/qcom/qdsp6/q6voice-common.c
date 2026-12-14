// SPDX-License-Identifier: GPL-2.0-only
#include "q6voice-common.h"

static_assert(sizeof(struct apr_hdr) == 20);
static_assert(APR_SEQ_CMD_HDR_FIELD == 0x0250);
static_assert(sizeof(struct apr_hdr) + sizeof(struct aprv2_ibasic_rsp_result_t) == 28);
static_assert(offsetof(struct vss_ipktexg_cmd_set_mailbox_memory_config, adsp_mem_address) == 20);
static_assert(offsetof(struct vss_ipktexg_cmd_set_mailbox_memory_config, mdm_mem_address) == 28);
static_assert(sizeof(struct aprv2_ibasic_rsp_result_t) == 8);
static_assert(sizeof(struct vss_imvm_cmd_set_policy_dual_control) == 21);
static_assert(sizeof(struct vss_ipktexg_cmd_set_mailbox_memory_config) == 40);
static_assert(sizeof(struct vss_cmd_create_passive_session) == 40);
static_assert(sizeof(struct vss_imvm_cmd_attach_detach) == 22);
static_assert(sizeof(struct vss_ivocproc_cmd_create_full_control_session_v3) == 64);
static_assert(sizeof(struct vss_ivocproc_cmd_set_device_v3) == 38);
static_assert(sizeof(struct vss_ivocproc_cmd_set_media_format_info) == 24);
static_assert(sizeof(struct vss_ivocproc_cmd_set_channel_info_v2) == 88);
static_assert(sizeof(struct vss_ivocproc_cmd_set_endpoint_media_info_v3) == 96);
static_assert(sizeof(struct vss_ivocproc_cmd_set_endpoint_media_info_v2) == 92);
static_assert(sizeof(struct vss_ivolume_cmd_set_step) == 28);
static_assert(sizeof(struct vss_ivolume_cmd_mute_v2) == 26);

/* One outstanding command across both SIMs and mailbox negotiation.
 * The APR receive worker never takes voice_lock, including during SSR.
 */
DEFINE_MUTEX(voice_lock);
struct apr_device *voice_dev[NUM_SERVICES];
static DEFINE_SPINLOCK(rx_lock);
static DECLARE_COMPLETION(reply);
static struct {
	struct apr_device *dev;
	u32 op, token, status;
	u16 port, handle;
	char version[16];
} txn;

int voice_reply(struct apr_device *dev, struct apr_resp_pkt *resp)
{
	struct aprv2_ibasic_rsp_result_t *res;
	struct apr_hdr *hdr = &resp->hdr;

	guard(spinlock_irqsave)(&rx_lock);
	if (dev != txn.dev || hdr->dest_port != txn.port || hdr->token != txn.token)
		return 0;
	switch (hdr->opcode) {
	case APRV2_IBASIC_EVT_ACCEPTED:
		return 0;
	case APR_BASIC_RSP_RESULT:
		if (resp->payload_size < (int)sizeof(*res))
			return -EINVAL;
		res = resp->payload;
		if (res->opcode != txn.op || (!res->status && txn.op == VSS_IVERSION_CMD_GET))
			return 0;
		txn.status = res->status;
		break;
	case VSS_IVERSION_RSP_GET:
		if (txn.op != VSS_IVERSION_CMD_GET || resp->payload_size <= 0)
			return -EINVAL;
		memcpy(txn.version, resp->payload,
		       min_t(size_t, sizeof(txn.version) - 1, resp->payload_size));
		break;
	default:
		return 0;
	}
	txn.handle = hdr->src_port;
	txn.dev = NULL;
	complete(&reply);
	return 0;
}

int voice_send(enum voice_service svc, u16 src, u16 dst, u32 op,
	       void *packet, size_t size, u16 *handle)
{
	static u32 serial;
	struct apr_device *dev = voice_dev[svc];
	struct apr_hdr *hdr = packet;
	unsigned int timeout = src == Q6VOICE_MHI_APR_PORT ? 500 : 1000;
	unsigned int major, minor;
	int ret;

	lockdep_assert_held(&voice_lock);
	if (!dev)
		return -ENODEV;
	*hdr = (struct apr_hdr) {
		.hdr_field = APR_HDR_FIELD(APR_MSG_TYPE_SEQ_CMD,
					   APR_HDR_LEN(APR_HDR_SIZE), APR_PKT_VER),
		.pkt_size = size, .src_port = src, .dest_port = dst,
		.token = src == Q6VOICE_MHI_APR_PORT ? 0 : ++serial,
		.opcode = op,
	};
	scoped_guard(spinlock_irqsave, &rx_lock) {
		reinit_completion(&reply);
		memset(&txn, 0, sizeof(txn));
		txn.dev = dev;
		txn.op = op;
		txn.port = src;
		txn.token = hdr->token;
	}
	ret = apr_send_pkt(dev, packet);
	if (ret >= 0)
		ret = wait_for_completion_timeout(&reply, msecs_to_jiffies(timeout)) ?
			0 : -ETIMEDOUT;
	scoped_guard(spinlock_irqsave, &rx_lock)
		txn.dev = NULL;
	if (!ret && txn.status)
		ret = -EREMOTEIO;
	if (!ret && handle) {
		if (!txn.handle)
			ret = -EPROTO;
		else
			*handle = txn.handle;
	}
	if (!ret && op == VSS_IVERSION_CMD_GET) {
		if (sscanf(txn.version, "%u.%u", &major, &minor) != 2)
			ret = -EPROTO;
		else
			cvd_version = major > 2 ? 4 : major == 2 ? minor + 1 : 1;
	}
	if (ret)
		dev_err(&dev->dev, "APR %#x port %#x failed %d, DSP status %#x\n",
			op, src, ret, txn.status);
	return ret;
}

int voice_cmd(struct voice_session *s, enum voice_service svc, u32 op)
{
	struct apr_hdr hdr;

	return voice_send(svc, s->port, s->handle[svc], op, &hdr, sizeof(hdr), NULL);
}

int voice_passive(struct voice_session *s, enum voice_service svc, u32 op)
{
	struct vss_cmd_create_passive_session cmd = {};
	unsigned int id = s->control[VSID];
	const char *name = vsids[id];

	if (id == 2)
		name = "default modem voice";
	else if (id == 4)
		name = "default volte voice";
	strscpy(cmd.name, name);
	return voice_send(svc, s->port, 0, op, &cmd, sizeof(cmd), &s->handle[svc]);
}

void voice_service_down(enum voice_service svc)
{
	guard(mutex)(&voice_lock);
	voice_dev[svc] = NULL;
	if (svc == MVM) {
		cvd_version = 0;
		q6voice_mhi_notify_adsp_state(false);
	}
	voice_stop_all(true);
}
