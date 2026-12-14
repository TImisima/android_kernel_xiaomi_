// SPDX-License-Identifier: GPL-2.0-only
#include <linux/of_platform.h>
#include "q6voice-common.h"

int cvd_version;

int q6mvm_version(struct voice_session *s)
{
	if (cvd_version)
		return 0;
	return voice_cmd(s, MVM, VSS_IVERSION_CMD_GET);
}

int q6mvm_dual_control(struct voice_session *s, bool enable)
{
	struct vss_imvm_cmd_set_policy_dual_control cmd = {
		.enable_flag = enable,
	};

	return voice_send(MVM, s->port, s->handle[MVM],
			  VSS_IMVM_CMD_SET_POLICY_DUAL_CONTROL, &cmd, sizeof(cmd), NULL);
}

int q6mvm_attach(struct voice_session *s, enum voice_service svc, bool attach)
{
	struct vss_imvm_cmd_attach_detach cmd = { .handle = s->handle[svc] };
	u32 op;

	if (svc == CVS)
		op = attach ? VSS_IMVM_CMD_ATTACH_STREAM : VSS_IMVM_CMD_DETACH_STREAM;
	else
		op = attach ? VSS_IMVM_CMD_ATTACH_VOCPROC : VSS_IMVM_CMD_DETACH_VOCPROC;
	return voice_send(MVM, s->port, s->handle[MVM], op, &cmd, sizeof(cmd), NULL);
}

int q6mvm_mailbox_locked(u64 adsp, u64 modem, u32 size)
{
	struct vss_ipktexg_cmd_set_mailbox_memory_config cmd = {
		.adsp_mem_address = adsp, .mdm_mem_address = modem, .mem_size = size,
	};

	lockdep_assert_held(&voice_lock);
	return voice_send(MVM, Q6VOICE_MHI_APR_PORT, 0,
			  VSS_IPKTEXG_CMD_SET_MAILBOX_MEMORY_CONFIG, &cmd, sizeof(cmd), NULL);
}

int q6mvm_send_mailbox_config(u64 adsp, u64 modem, u32 size)
{
	guard(mutex)(&voice_lock);
	return q6mvm_mailbox_locked(adsp, modem, size);
}
EXPORT_SYMBOL_GPL(q6mvm_send_mailbox_config);

static int q6mvm_callback(struct apr_device *dev, struct apr_resp_pkt *resp)
{
	/* Mailbox and voice transactions share the same serialized waiter. */
	if (resp->hdr.dest_port == Q6VOICE_MHI_APR_PORT) {
		struct aprv2_ibasic_rsp_result_t *res;

		if (resp->hdr.opcode != APR_BASIC_RSP_RESULT ||
		    resp->payload_size < (int)sizeof(*res))
			return 0;
		res = resp->payload;
		if (res->opcode != VSS_IPKTEXG_CMD_SET_MAILBOX_MEMORY_CONFIG)
			return 0;
	}
	return voice_reply(dev, resp);
}

static int q6mvm_probe(struct apr_device *dev)
{
	int ret;

	ret = platform_driver_register(&voice_mailbox_driver);
	if (ret)
		return ret;
	ret = devm_of_platform_populate(&dev->dev);
	if (ret) {
		platform_driver_unregister(&voice_mailbox_driver);
		return ret;
	}
	guard(mutex)(&voice_lock);
	voice_dev[MVM] = dev;
	q6voice_mhi_notify_adsp_state(true);
	return 0;
}

static void q6mvm_remove(struct apr_device *dev)
{
	voice_service_down(MVM);
	platform_driver_unregister(&voice_mailbox_driver);
}

static const struct of_device_id q6mvm_ids[] = {
	{ .compatible = "qcom,q6mvm" },
	{}
};
MODULE_DEVICE_TABLE(of, q6mvm_ids);

struct apr_driver q6mvm_driver = {
	.driver = { .name = "q6mvm", .of_match_table = q6mvm_ids },
	.probe = q6mvm_probe,
	.remove = q6mvm_remove,
	.callback = q6mvm_callback,
};
