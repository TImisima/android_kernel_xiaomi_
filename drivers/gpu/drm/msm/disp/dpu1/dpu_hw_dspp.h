/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (c) 2015-2018, The Linux Foundation. All rights reserved.
 */

#ifndef _DPU_HW_DSPP_H
#define _DPU_HW_DSPP_H

#include <linux/bits.h>
#include <linux/types.h>

struct dpu_hw_dspp;

/*
 * Qualcomm SDM/SDE DSPP UAPI blob layouts (matching msm_drm_pp.h ABI used by
 * vendor libsdmcore.so / libsdm-color.so / libsdedrm.so on xiaomi,psyche).
 */
enum psyche_dspp_prop {
	PSYCHE_DSPP_PCC_V4 = 0,
	PSYCHE_DSPP_GAMUT_V4,
	PSYCHE_DSPP_IGC_V3,
	PSYCHE_DSPP_GC_V1,
	PSYCHE_DSPP_PA_HSIC_V1,
	PSYCHE_DSPP_PA_SIXZONE_V1,
	PSYCHE_DSPP_PA_MEMCOL_SKIN_V1,
	PSYCHE_DSPP_PA_MEMCOL_SKY_V1,
	PSYCHE_DSPP_PA_MEMCOL_FOLIAGE_V1,
	PSYCHE_DSPP_PA_MEMCOL_PROT_V1,
	PSYCHE_DSPP_PA_DITHER_V1,
	PSYCHE_DSPP_VLUT_V1,
	PSYCHE_DSPP_PROP_MAX,
};

struct psyche_msm_pcc_coeff {
	__u32 c;
	__u32 r;
	__u32 g;
	__u32 b;
	__u32 rg;
	__u32 gb;
	__u32 rb;
	__u32 rgb;
};

struct psyche_msm_pcc {
	__u64 flags;
	struct psyche_msm_pcc_coeff r;
	struct psyche_msm_pcc_coeff g;
	struct psyche_msm_pcc_coeff b;
	__u32 r_rr;
	__u32 r_gg;
	__u32 r_bb;
	__u32 g_rr;
	__u32 g_gg;
	__u32 g_bb;
	__u32 b_rr;
	__u32 b_gg;
	__u32 b_bb;
};

#define PSYCHE_PA_VLUT_SIZE		256
struct psyche_msm_pa_vlut {
	__u64 flags;
	__u32 val[PSYCHE_PA_VLUT_SIZE];
};

#define PSYCHE_PA_HSIC_HUE_ENABLE	BIT(0)
#define PSYCHE_PA_HSIC_SAT_ENABLE	BIT(1)
#define PSYCHE_PA_HSIC_VAL_ENABLE	BIT(2)
#define PSYCHE_PA_HSIC_CONT_ENABLE	BIT(3)
struct psyche_msm_pa_hsic {
	__u64 flags;
	__u32 hue;
	__u32 saturation;
	__u32 value;
	__u32 contrast;
};

#define PSYCHE_MEMCOL_PROT_HUE		BIT(0)
#define PSYCHE_MEMCOL_PROT_SAT		BIT(1)
#define PSYCHE_MEMCOL_PROT_VAL		BIT(2)
#define PSYCHE_MEMCOL_PROT_CONT		BIT(3)
#define PSYCHE_MEMCOL_PROT_SIXZONE	BIT(4)
#define PSYCHE_MEMCOL_PROT_BLEND	BIT(5)
struct psyche_msm_memcol {
	__u64 prot_flags;
	__u32 color_adjust_p0;
	__u32 color_adjust_p1;
	__u32 color_adjust_p2;
	__u32 blend_gain;
	__u32 sat_hold;
	__u32 val_hold;
	__u32 hue_region;
	__u32 sat_region;
	__u32 val_region;
	__u64 flags;
};

#define PSYCHE_SIXZONE_LUT_SIZE		384
#define PSYCHE_SIXZONE_HUE_ENABLE	BIT(0)
#define PSYCHE_SIXZONE_SAT_ENABLE	BIT(1)
#define PSYCHE_SIXZONE_VAL_ENABLE	BIT(2)
struct psyche_msm_sixzone_curve {
	__u32 p1;
	__u32 p0;
};

struct psyche_msm_sixzone {
	__u64 flags;
	__u32 threshold;
	__u32 adjust_p0;
	__u32 adjust_p1;
	__u32 sat_hold;
	__u32 val_hold;
	struct psyche_msm_sixzone_curve curve[PSYCHE_SIXZONE_LUT_SIZE];
};

#define PSYCHE_GAMUT_3D_MODE_17		1
#define PSYCHE_GAMUT_3D_MODE_5		2
#define PSYCHE_GAMUT_3D_MODE_13		3
#define PSYCHE_GAMUT_3D_MODE17_TBL_SZ	1229
#define PSYCHE_GAMUT_3D_MODE5_TBL_SZ	32
#define PSYCHE_GAMUT_3D_MODE13_TBL_SZ	550
#define PSYCHE_GAMUT_3D_SCALE_OFF_SZ	16
#define PSYCHE_GAMUT_3D_TBL_NUM		4
#define PSYCHE_GAMUT_3D_SCALE_OFF_TBL_NUM 3
#define PSYCHE_GAMUT_3D_MAP_EN		BIT(0)
struct psyche_msm_3d_col {
	__u32 c2_c1;
	__u32 c0;
};

struct psyche_msm_3d_gamut {
	__u64 flags;
	__u32 mode;
	__u32 scale_off[PSYCHE_GAMUT_3D_SCALE_OFF_TBL_NUM][PSYCHE_GAMUT_3D_SCALE_OFF_SZ];
	struct psyche_msm_3d_col col[PSYCHE_GAMUT_3D_TBL_NUM][PSYCHE_GAMUT_3D_MODE17_TBL_SZ];
};

#define PSYCHE_PGC_TBL_LEN		512
#define PSYCHE_PGC_8B_ROUND		BIT(0)
struct psyche_msm_pgc_lut {
	__u64 flags;
	__u32 c0[PSYCHE_PGC_TBL_LEN];
	__u32 c1[PSYCHE_PGC_TBL_LEN];
	__u32 c2[PSYCHE_PGC_TBL_LEN];
};

#define PSYCHE_IGC_TBL_LEN		256
#define PSYCHE_IGC_DITHER_ENABLE	BIT(0)
struct psyche_msm_igc_lut {
	__u64 flags;
	__u32 c0[PSYCHE_IGC_TBL_LEN];
	__u32 c1[PSYCHE_IGC_TBL_LEN];
	__u32 c2[PSYCHE_IGC_TBL_LEN];
	__u32 strength;
	__u32 c0_last;
	__u32 c1_last;
	__u32 c2_last;
};

#define PSYCHE_DITHER_MATRIX_SZ		16
struct psyche_msm_pa_dither {
	__u64 flags;
	__u32 strength;
	__u32 offset_en;
	__u32 matrix[PSYCHE_DITHER_MATRIX_SZ];
};

/**
 * struct dpu_hw_pcc_coeff - PCC coefficient structure for each color
 *                            component.
 * @r: red coefficient.
 * @g: green coefficient.
 * @b: blue coefficient.
 */

struct dpu_hw_pcc_coeff {
	__u32 r;
	__u32 g;
	__u32 b;
};

/**
 * struct dpu_hw_pcc - pcc feature structure
 * @r: red coefficients.
 * @g: green coefficients.
 * @b: blue coefficients.
 */
struct dpu_hw_pcc_cfg {
	struct dpu_hw_pcc_coeff r;
	struct dpu_hw_pcc_coeff g;
	struct dpu_hw_pcc_coeff b;
};

/**
 * struct dpu_hw_dspp_ops - interface to the dspp hardware driver functions
 * Caller must call the init function to get the dspp context for each dspp
 * Assumption is these functions will be called after clocks are enabled
 */
struct dpu_hw_dspp_ops {
	/**
	 * setup_pcc - setup dspp pcc
	 * @ctx: Pointer to dspp context
	 * @cfg: Pointer to configuration
	 */
	void (*setup_pcc)(struct dpu_hw_dspp *ctx, struct dpu_hw_pcc_cfg *cfg);

};

/**
 * struct dpu_hw_dspp - dspp description
 * @base: Hardware block base structure
 * @hw: Block hardware details
 * @idx: DSPP index
 * @cap: Pointer to layer_cfg
 * @ops: Pointer to operations possible for this DSPP
 */
struct dpu_hw_dspp {
	struct dpu_hw_blk base;
	struct dpu_hw_blk_reg_map hw;

	/* dspp */
	int idx;
	const struct dpu_dspp_cfg *cap;

	/* Ops */
	struct dpu_hw_dspp_ops ops;

	/* DSPP_TOP register map (SM8250 IGC LUT programming) */
	struct dpu_hw_blk_reg_map hw_top;
};

/**
 * dpu_hw_dspp - convert base object dpu_hw_base to container
 * @hw: Pointer to base hardware block
 * return: Pointer to hardware block container
 */
static inline struct dpu_hw_dspp *to_dpu_hw_dspp(struct dpu_hw_blk *hw)
{
	return container_of(hw, struct dpu_hw_dspp, base);
}

struct dpu_hw_dspp *dpu_hw_dspp_init(struct drm_device *dev,
				     const struct dpu_dspp_cfg *cfg,
				     void __iomem *addr);

const char *dpu_dspp_psyche_prop_name(enum psyche_dspp_prop prop);
size_t dpu_dspp_psyche_prop_size(enum psyche_dspp_prop prop);
void dpu_dspp_setup_psyche_feature(struct dpu_hw_dspp *ctx,
				   enum psyche_dspp_prop prop,
				   const void *payload, size_t len);

#endif /*_DPU_HW_DSPP_H */

