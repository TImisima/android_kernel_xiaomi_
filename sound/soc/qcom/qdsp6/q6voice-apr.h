/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _Q6VOICE_APR_H
#define _Q6VOICE_APR_H

#include <linux/soc/qcom/apr.h>
#include <linux/types.h>

/* APR Common Opcodes */
#define APRV2_IBASIC_CMD_DESTROY_SESSION                0x0001003C
#define APRV2_IBASIC_EVT_ACCEPTED                       0x000100BE
#define VSS_ICOMMON_CMD_SET_PARAM_V2                    0x0001133D
#define VSS_ICOMMON_CMD_SET_PARAM_V3                    0x00013245

/* MVM (APR_SVC_ADSP_MVM = 9) Opcodes */
#define VSS_IVERSION_CMD_GET                            0x00011378
#define VSS_IVERSION_RSP_GET                            0x00011379
#define VSS_IPKTEXG_CMD_SET_MAILBOX_MEMORY_CONFIG       0x0001333B
#define VSS_IMVM_CMD_CREATE_PASSIVE_CONTROL_SESSION     0x000110FF
#define VSS_IMVM_CMD_SET_POLICY_DUAL_CONTROL            0x00011327
#define VSS_IMVM_CMD_ATTACH_STREAM                      0x0001123C
#define VSS_IMVM_CMD_DETACH_STREAM                      0x0001123D
#define VSS_IMVM_CMD_ATTACH_VOCPROC                     0x0001123E
#define VSS_IMVM_CMD_DETACH_VOCPROC                     0x0001123F
#define VSS_IMVM_CMD_START_VOICE                        0x00011190
#define VSS_IMVM_CMD_STANDBY_VOICE                      0x00011191
#define VSS_IMVM_CMD_STOP_VOICE                         0x00011192
#define VSS_IMVM_CMD_PAUSE_VOICE                        0x0001137D

/* Dedicated src_port on MVM APR service for voice_mhi mailbox config */
#define Q6VOICE_MHI_APR_PORT                            0x0103

/* CVS (APR_SVC_ADSP_CVS = 10) Opcodes */
#define VSS_ISTREAM_CMD_CREATE_PASSIVE_CONTROL_SESSION  0x00011140

/* CVP (APR_SVC_ADSP_CVP = 11) Opcodes */
#define VSS_IVOCPROC_CMD_CREATE_FULL_CONTROL_SESSION_V2 0x000112BF
#define VSS_IVOCPROC_CMD_CREATE_FULL_CONTROL_SESSION_V3 0x00013169
#define VSS_IVOCPROC_CMD_SET_DEVICE_V2                  0x000112C6
#define VSS_IVOCPROC_CMD_SET_DEVICE_V3                  0x0001316A
#define VSS_IVOCPROC_CMD_SET_MEDIA_FORMAT_INFO          0x00013199
#define VSS_IVOCPROC_CMD_TOPOLOGY_COMMIT                0x00013198
#define VSS_IVOCPROC_CMD_ENABLE                         0x000100C6
#define VSS_IVOCPROC_CMD_DISABLE                        0x000110E1

/* CVP Channel Info V2 & Endpoint Media Info (CVD 2.4 / SM8250) */
#define VSS_MODULE_CVD_GENERIC                          0x0001316E
#define VSS_PARAM_TX_PORT_ENDPOINT_MEDIA_INFO           0x00013253
#define VSS_PARAM_RX_PORT_ENDPOINT_MEDIA_INFO           0x00013254
#define VSS_PARAM_EC_REF_PORT_ENDPOINT_MEDIA_INFO       0x00013255
#define VSS_PARAM_VOCPROC_TX_CHANNEL_INFO               0x0001328E
#define VSS_PARAM_VOCPROC_RX_CHANNEL_INFO               0x0001328F
#define VSS_PARAM_VOCPROC_EC_REF_CHANNEL_INFO           0x00013290

/* Volume & Mute (CVS / CVP) */
#define VSS_IVOLUME_CMD_SET_STEP                        0x000112C2
#define VSS_IVOLUME_CMD_MUTE_V2                         0x0001138B

/* CVP Constants (verified from voc_start_voice_call / voc_enable_device) */
#define VSS_IVOCPROC_DIRECTION_TX                       0
#define VSS_IVOCPROC_DIRECTION_RX                       1
#define VSS_IVOCPROC_DIRECTION_RX_TX                    2
#define VSS_IVOCPROC_PORT_ID_NONE                       0xFFFF
#define VSS_NETWORK_ID_DEFAULT                          0x0001135E
#define VSS_IVOCPROC_TOPOLOGY_ID_NONE                   0x00010F70 /* VPM_TX_NONE / RX_NONE */
#define VSS_IVOCPROC_VOCPROC_MODE_EC_INT_MIXING         0x00010F7C
#define VSS_IVOCPROC_VOCPROC_MODE_EC_EXT_MIXING         0x00010F7D

#define VSS_IVOLUME_DIRECTION_TX                        0
#define VSS_IVOLUME_DIRECTION_RX                        1

/* Verified VSIDs */
#define Q6VOICE_VSID_VOICE                              0x10C01000U
#define Q6VOICE_VSID_VOICE2                             0x10DC1000U
#define Q6VOICE_VSID_VOLTE                              0x10C02000U
#define Q6VOICE_VSID_QCHAT                              0x10803000U
#define Q6VOICE_VSID_VOWLAN                             0x10002000U
#define Q6VOICE_VSID_VOICEMMODE1                        0x11C05000U
#define Q6VOICE_VSID_VOICEMMODE2                        0x11DC5000U

/* 40 bytes (0x28): MVM mailbox memory config (opcode 0x0001333B) */
struct vss_ipktexg_cmd_set_mailbox_memory_config {
	struct apr_hdr hdr;
	u64 adsp_mem_address;   /* +0x14: ((sid & 0xF) << 32) | adsp_iova */
	u64 mdm_mem_address;    /* +0x1c: PCIe2/SDX55M DMA IOVA */
	u32 mem_size;           /* +0x24: 0x20000 (128 KiB) */
} __packed;

/* 40 bytes (0x28): MVM & CVS passive session create (0x000110FF / 0x00011140) */
struct vss_cmd_create_passive_session {
	struct apr_hdr hdr;
	char name[20];          /* +0x14: e.g. "11C05000", "11DC5000", "default modem voice" */
} __packed;

/* 21 bytes (0x15): MVM dual control policy (0x00011327) */
struct vss_imvm_cmd_set_policy_dual_control {
	struct apr_hdr hdr;
	u8 enable_flag;         /* +0x14: 1 */
} __packed;

/* 22 bytes (0x16): MVM attach/detach stream or vocproc */
struct vss_imvm_cmd_attach_detach {
	struct apr_hdr hdr;
	u16 handle;             /* +0x14: cvs_handle or cvp_handle */
} __packed;

/* 64 bytes (0x40): CVP create full control session V2/V3 (0x000112BF / 0x00013169) */
struct vss_ivocproc_cmd_create_full_control_session_v3 {
	struct apr_hdr hdr;
	u16 direction;          /* +0x14: VSS_IVOCPROC_DIRECTION_RX_TX (2) */
	u16 tx_port_id;         /* +0x16: AFE TX port ID (e.g. 0xB037) */
	u32 tx_topology_id;     /* +0x18: VSS_IVOCPROC_TOPOLOGY_ID_NONE (0x00010F70) */
	u16 rx_port_id;         /* +0x1c: AFE RX port ID (e.g. 0x1004 or 0xB030) */
	u32 rx_topology_id;     /* +0x1e: VSS_IVOCPROC_TOPOLOGY_ID_NONE (0x00010F70) */
	u32 profile_id;         /* +0x22: VSS_NETWORK_ID_DEFAULT (0x0001135E) */
	u32 vocproc_mode;       /* +0x26: VSS_IVOCPROC_VOCPROC_MODE_EC_INT_MIXING (0x00010F7C) */
	u16 ec_ref_port_id;     /* +0x2a: VSS_IVOCPROC_PORT_ID_NONE (0xFFFF) */
	char session_name[20];  /* +0x2c..0x3f: zeroed (matches stock pkt_size = 0x40) */
} __packed;

/* 38 bytes (0x26): CVP set device V2/V3 (0x000112C6 / 0x0001316A) */
struct vss_ivocproc_cmd_set_device_v3 {
	struct apr_hdr hdr;
	u16 tx_port_id;         /* +0x14 */
	u32 tx_topology_id;     /* +0x16 */
	u16 rx_port_id;         /* +0x1a */
	u32 rx_topology_id;     /* +0x1c */
	u32 vocproc_mode;       /* +0x20 */
	u16 ec_ref_port_id;     /* +0x24 */
} __packed;

/* 24 bytes (0x18): CVP media format info (0x00013199, CVD >= 2.2) */
struct vss_ivocproc_cmd_set_media_format_info {
	struct apr_hdr hdr;
	u16 tx_num_channels;    /* +0x14: 1 (mono) or 2 */
	u16 rx_num_channels;    /* +0x16: 1 (stock hardcodes 1) */
} __packed;

/* 88 bytes (0x58): CVP channel info V2 via SET_PARAM_V2 (0x0001133D) */
struct vss_ivocproc_cmd_set_channel_info_v2 {
	struct apr_hdr hdr;
	u32 mem_handle;         /* +0x14: 0 (in-band) */
	u64 mem_address;        /* +0x18: 0 (in-band) */
	u32 mem_size;           /* +0x20: 52 (0x34) */
	u32 module_id;          /* +0x24: VSS_MODULE_CVD_GENERIC (0x0001316E) */
	u32 param_id;           /* +0x28: 0x1328E (TX) / 0x1328F (RX) / 0x13290 (EC) */
	u16 param_size;         /* +0x2c: 40 (0x28) */
	u16 reserved;           /* +0x2e: 0 */
	u32 num_channels;       /* +0x30: 1 (mono) or 2 (stereo) */
	u32 bits_per_sample;    /* +0x34: 16 */
	u8 channel_mapping[32]; /* +0x38..0x57: 1ch={3(FC)}, 2ch={1(FL), 2(FR)} */
} __packed;

/* 96 bytes (0x60): CVP endpoint media info via SET_PARAM_V3 (0x00013245) */
struct vss_ivocproc_cmd_set_endpoint_media_info_v3 {
	struct apr_hdr hdr;
	u32 mem_handle;         /* +0x14: 0 (in-band) */
	u64 mem_address;        /* +0x18: 0 (in-band) */
	u32 mem_size;           /* +0x20: 60 (0x3c) */
	u32 module_id;          /* +0x24: VSS_MODULE_CVD_GENERIC (0x0001316E) */
	u16 instance_id;        /* +0x28: 0 */
	u16 reserved;           /* +0x2a: 0 */
	u32 param_id;           /* +0x2c: 0x13253 (TX) / 0x13254 (RX) / 0x13255 (EC) */
	u32 param_size;         /* +0x30: 44 (0x2c) */
	u32 port_id;            /* +0x34: AFE port ID (0xB037 / 0x1004) */
	u16 num_channels;       /* +0x38: 1 or 2 */
	u16 bits_per_sample;    /* +0x3a: 16 */
	u32 sample_rate;        /* +0x3c: 48000 */
	u8 channel_mapping[32]; /* +0x40..0x5f */
} __packed;

/* 92 bytes (0x5c): CVP endpoint media info via SET_PARAM_V2 (0x0001133D) */
struct vss_ivocproc_cmd_set_endpoint_media_info_v2 {
	struct apr_hdr hdr;
	u32 mem_handle;         /* +0x14: 0 (in-band) */
	u64 mem_address;        /* +0x18: 0 (in-band) */
	u32 mem_size;           /* +0x20: 56 (0x38) */
	u32 module_id;          /* +0x24: VSS_MODULE_CVD_GENERIC (0x0001316E) */
	u32 param_id;           /* +0x28: 0x13253 (TX) / 0x13254 (RX) / 0x13255 (EC) */
	u16 param_size;         /* +0x2c: 44 (0x2c) */
	u16 reserved;           /* +0x2e: 0 */
	u32 port_id;            /* +0x30: AFE port ID */
	u16 num_channels;       /* +0x34: 1 or 2 */
	u16 bits_per_sample;    /* +0x36: 16 */
	u32 sample_rate;        /* +0x38: 48000 */
	u8 channel_mapping[32]; /* +0x3c..0x5b */
} __packed;

/* 28 bytes (0x1c): CVP volume step (0x000112C2) */
struct vss_ivolume_cmd_set_step {
	struct apr_hdr hdr;
	u16 direction;          /* +0x14: VSS_IVOLUME_DIRECTION_RX (1) */
	u32 value;              /* +0x16: volume step (0..5 or 0..100; see §3.4) */
	u16 ramp_duration_ms;   /* +0x1a: e.g. 40 */
} __packed;

/* 26 bytes (0x1a): CVS/CVP mute V2 (0x0001138B) */
struct vss_ivolume_cmd_mute_v2 {
	struct apr_hdr hdr;
	u16 direction;          /* +0x14: 0=TX, 1=RX */
	u16 mute_flag;          /* +0x16: 0=unmute, 1=mute */
	u16 ramp_duration_ms;   /* +0x18: e.g. 40 */
} __packed;

#endif /* _Q6VOICE_APR_H */
