// SPDX-License-Identifier: GPL-2.0-only
#include "q6voice-common.h"

int voice_mute(struct voice_session *s, bool rx, bool mute)
{
	enum voice_service svc = rx ? CVP : CVS;
	struct vss_ivolume_cmd_mute_v2 cmd = {
		.direction = rx ? VSS_IVOLUME_DIRECTION_RX : VSS_IVOLUME_DIRECTION_TX,
		.mute_flag = mute, .ramp_duration_ms = 40,
	};
	int ret;

	ret = voice_send(svc, s->port, s->handle[svc], VSS_IVOLUME_CMD_MUTE_V2,
			 &cmd, sizeof(cmd), NULL);
	/* Device mute is best effort on firmware with stream-only TX mute. */
	if (!ret && !rx)
		voice_send(CVP, s->port, s->handle[CVP],
			   VSS_IVOLUME_CMD_MUTE_V2, &cmd, sizeof(cmd), NULL);
	return ret;
}

static int q6cvs_probe(struct apr_device *dev)
{
	guard(mutex)(&voice_lock);
	voice_dev[CVS] = dev;
	return 0;
}

static void q6cvs_remove(struct apr_device *dev)
{
	voice_service_down(CVS);
}

static const struct of_device_id q6cvs_ids[] = {
	{ .compatible = "qcom,q6cvs" },
	{}
};
MODULE_DEVICE_TABLE(of, q6cvs_ids);

struct apr_driver q6cvs_driver = {
	.driver = { .name = "q6cvs", .of_match_table = q6cvs_ids },
	.probe = q6cvs_probe,
	.remove = q6cvs_remove,
	.callback = voice_reply,
};
