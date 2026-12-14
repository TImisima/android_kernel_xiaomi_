// SPDX-License-Identifier: GPL-2.0-only
#include "q6voice-common.h"
#include "q6afe.h"

static int q6cvp_channel_info(struct voice_session *s, u32 param, unsigned int ch)
{
	struct vss_ivocproc_cmd_set_channel_info_v2 cmd = {
		.mem_size = 52,
		.module_id = VSS_MODULE_CVD_GENERIC,
		.param_id = param,
		.param_size = 40,
		.num_channels = ch,
		.bits_per_sample = 16,
	};

	if (ch == 1) {
		cmd.channel_mapping[0] = 3; /* PCM_CHANNEL_FC */
	} else if (ch == 2) {
		cmd.channel_mapping[0] = 1; /* PCM_CHANNEL_FL */
		cmd.channel_mapping[1] = 2; /* PCM_CHANNEL_FR */
	} else {
		return -EINVAL;
	}
	return voice_send(CVP, s->port, s->handle[CVP],
			  VSS_ICOMMON_CMD_SET_PARAM_V2, &cmd, sizeof(cmd), NULL);
}

static int q6cvp_endpoint_info(struct voice_session *s, u32 param, u32 port,
			       unsigned int ch, u32 rate)
{
	struct vss_ivocproc_cmd_set_endpoint_media_info_v3 v3 = {
		.mem_size = 60,
		.module_id = VSS_MODULE_CVD_GENERIC,
		.param_id = param,
		.param_size = 44,
		.port_id = port,
		.num_channels = ch,
		.bits_per_sample = 16,
		.sample_rate = rate,
	};
	struct vss_ivocproc_cmd_set_endpoint_media_info_v2 v2 = {
		.mem_size = 56,
		.module_id = VSS_MODULE_CVD_GENERIC,
		.param_id = param,
		.param_size = 44,
		.port_id = port,
		.num_channels = ch,
		.bits_per_sample = 16,
		.sample_rate = rate,
	};
	int ret;

	if (ch == 1) {
		v3.channel_mapping[0] = 3;
		v2.channel_mapping[0] = 3;
	} else if (ch == 2) {
		v3.channel_mapping[0] = 1;
		v3.channel_mapping[1] = 2;
		v2.channel_mapping[0] = 1;
		v2.channel_mapping[1] = 2;
	} else {
		return -EINVAL;
	}
	ret = voice_send(CVP, s->port, s->handle[CVP],
			 VSS_ICOMMON_CMD_SET_PARAM_V3, &v3, sizeof(v3), NULL);
	if (ret)
		ret = voice_send(CVP, s->port, s->handle[CVP],
				 VSS_ICOMMON_CMD_SET_PARAM_V2, &v2, sizeof(v2), NULL);
	return ret;
}

int q6cvp_configure(struct voice_session *s, bool create)
{
	const unsigned int tx_ch = 1, rx_ch = 2;
	const u32 topology = VSS_IVOCPROC_TOPOLOGY_ID_NONE;
	bool v3 = cvd_version > 2;
	int tx = q6afe_get_port_id(s->be[SNDRV_PCM_STREAM_CAPTURE]);
	int rx = q6afe_get_port_id(s->be[SNDRV_PCM_STREAM_PLAYBACK]);
	struct vss_ivocproc_cmd_set_media_format_info fmt = {
		.tx_num_channels = tx_ch, .rx_num_channels = 1,
	};
	u32 op;
	int ret;

	if (tx < 0 || rx < 0)
		return -EINVAL;
	if (create) {
		struct vss_ivocproc_cmd_create_full_control_session_v3 cmd = {
			.direction = VSS_IVOCPROC_DIRECTION_RX_TX,
			.tx_port_id = tx, .tx_topology_id = topology,
			.rx_port_id = rx, .rx_topology_id = topology,
			.profile_id = VSS_NETWORK_ID_DEFAULT,
			.vocproc_mode = VSS_IVOCPROC_VOCPROC_MODE_EC_INT_MIXING,
			.ec_ref_port_id = VSS_IVOCPROC_PORT_ID_NONE,
		};

		op = v3 ? VSS_IVOCPROC_CMD_CREATE_FULL_CONTROL_SESSION_V3 :
			  VSS_IVOCPROC_CMD_CREATE_FULL_CONTROL_SESSION_V2;
		ret = voice_send(CVP, s->port, 0, op, &cmd, sizeof(cmd), &s->handle[CVP]);
	} else {
		struct vss_ivocproc_cmd_set_device_v3 cmd = {
			.tx_port_id = tx, .tx_topology_id = topology,
			.rx_port_id = rx, .rx_topology_id = topology,
			.vocproc_mode = VSS_IVOCPROC_VOCPROC_MODE_EC_INT_MIXING,
			.ec_ref_port_id = VSS_IVOCPROC_PORT_ID_NONE,
		};

		op = v3 ? VSS_IVOCPROC_CMD_SET_DEVICE_V3 : VSS_IVOCPROC_CMD_SET_DEVICE_V2;
		ret = voice_send(CVP, s->port, s->handle[CVP], op, &cmd, sizeof(cmd), NULL);
	}
	if (ret || !v3)
		return ret;
	/* SM8250 CVD 2.4 uses V2 channel info params before TOPOLOGY_COMMIT. */
	ret = q6cvp_channel_info(s, VSS_PARAM_VOCPROC_RX_CHANNEL_INFO, rx_ch);
	if (!ret)
		ret = q6cvp_channel_info(s, VSS_PARAM_VOCPROC_TX_CHANNEL_INFO, tx_ch);
	if (!ret)
		ret = q6cvp_channel_info(s, VSS_PARAM_VOCPROC_EC_REF_CHANNEL_INFO, rx_ch);
	if (ret) {
		ret = voice_send(CVP, s->port, s->handle[CVP],
				 VSS_IVOCPROC_CMD_SET_MEDIA_FORMAT_INFO,
				 &fmt, sizeof(fmt), NULL);
		if (ret)
			return ret;
	}
	/* Stock SM8250 CVD 2.4 sends RX/TX endpoint port media format (48 kHz) before commit. */
	if (cvd_version >= 4) {
		ret = q6cvp_endpoint_info(s, VSS_PARAM_RX_PORT_ENDPOINT_MEDIA_INFO,
					  rx, rx_ch, 48000);
		if (!ret)
			ret = q6cvp_endpoint_info(s, VSS_PARAM_TX_PORT_ENDPOINT_MEDIA_INFO,
						  tx, tx_ch, 48000);
		if (ret)
			return ret;
	}
	ret = voice_cmd(s, CVP, VSS_IVOCPROC_CMD_TOPOLOGY_COMMIT);
	if (!ret && voice_dev[CVP])
		dev_info(&voice_dev[CVP]->dev,
			 "CVP configured tx=%#x(%uch) rx=%#x(%uch) topo=%#x\n",
			 tx, tx_ch, rx, rx_ch, topology);
	return ret;
}

int q6cvp_volume(struct voice_session *s, unsigned int step)
{
	struct vss_ivolume_cmd_set_step cmd = {
		.direction = VSS_IVOLUME_DIRECTION_RX,
		.value = step, .ramp_duration_ms = 40,
	};

	return voice_send(CVP, s->port, s->handle[CVP], VSS_IVOLUME_CMD_SET_STEP,
			  &cmd, sizeof(cmd), NULL);
}

static int q6cvp_probe(struct apr_device *dev)
{
	guard(mutex)(&voice_lock);
	voice_dev[CVP] = dev;
	return 0;
}

static void q6cvp_remove(struct apr_device *dev)
{
	voice_service_down(CVP);
}

static const struct of_device_id q6cvp_ids[] = {
	{ .compatible = "qcom,q6cvp" },
	{}
};
MODULE_DEVICE_TABLE(of, q6cvp_ids);

struct apr_driver q6cvp_driver = {
	.driver = { .name = "q6cvp", .of_match_table = q6cvp_ids },
	.probe = q6cvp_probe,
	.remove = q6cvp_remove,
	.callback = voice_reply,
};
