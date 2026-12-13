// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2015-2018, The Linux Foundation. All rights reserved.
 */

#include <drm/drm_managed.h>

#include "dpu_hwio.h"
#include "dpu_hw_catalog.h"
#include "dpu_hw_lm.h"
#include "dpu_hw_dspp.h"
#include "dpu_kms.h"


/* DSPP_PCC */
#define PCC_EN BIT(0)
#define PCC_DIS 0
#define PCC_RED_R_OFF 0x10
#define PCC_RED_G_OFF 0x1C
#define PCC_RED_B_OFF 0x28
#define PCC_GREEN_R_OFF 0x14
#define PCC_GREEN_G_OFF 0x20
#define PCC_GREEN_B_OFF 0x2C
#define PCC_BLUE_R_OFF 0x18
#define PCC_BLUE_G_OFF 0x24
#define PCC_BLUE_B_OFF 0x30

static void dpu_setup_dspp_pcc(struct dpu_hw_dspp *ctx,
		struct dpu_hw_pcc_cfg *cfg)
{

	u32 base;

	if (!ctx) {
		DRM_ERROR("invalid ctx %p\n", ctx);
		return;
	}

	base = ctx->cap->sblk->pcc.base;

	if (!base) {
		DRM_ERROR("invalid ctx %p pcc base 0x%x\n", ctx, base);
		return;
	}

	if (!cfg) {
		DRM_DEBUG_DRIVER("disable pcc feature\n");
		DPU_REG_WRITE(&ctx->hw, base, PCC_DIS);
		return;
	}

	DPU_REG_WRITE(&ctx->hw, base + PCC_RED_R_OFF, cfg->r.r);
	DPU_REG_WRITE(&ctx->hw, base + PCC_RED_G_OFF, cfg->r.g);
	DPU_REG_WRITE(&ctx->hw, base + PCC_RED_B_OFF, cfg->r.b);

	DPU_REG_WRITE(&ctx->hw, base + PCC_GREEN_R_OFF, cfg->g.r);
	DPU_REG_WRITE(&ctx->hw, base + PCC_GREEN_G_OFF, cfg->g.g);
	DPU_REG_WRITE(&ctx->hw, base + PCC_GREEN_B_OFF, cfg->g.b);

	DPU_REG_WRITE(&ctx->hw, base + PCC_BLUE_R_OFF, cfg->b.r);
	DPU_REG_WRITE(&ctx->hw, base + PCC_BLUE_G_OFF, cfg->b.g);
	DPU_REG_WRITE(&ctx->hw, base + PCC_BLUE_B_OFF, cfg->b.b);

	DPU_REG_WRITE(&ctx->hw, base, PCC_EN);
}

/* SM8250 (DPU 6.0) DSPP sub-block offsets relative to DSPP_n base (0x54000+0x2000*n) */
#define SM8250_DSPP_TOP_OFF		0x300
#define SM8250_DSPP_IGC_BASE		0x0000
#define SM8250_DSPP_PA_BASE		0x0800
#define SM8250_DSPP_PA_DITHER_BASE	0x082c
#define SM8250_DSPP_MEMCOL_BASE		0x0880
#define SM8250_DSPP_SIXZONE_BASE	0x0900
#define SM8250_DSPP_VLUT_BASE		0x0a00
#define SM8250_DSPP_GAMUT_BASE		0x1000
#define SM8250_DSPP_PCC_BASE		0x1700
#define SM8250_DSPP_GC_BASE		0x17c0

/* PCC v4 register offsets */
#define PCC_V4_C_OFF			0x04
#define PCC_V4_R_OFF			0x10
#define PCC_V4_G_OFF			0x1c
#define PCC_V4_B_OFF			0x28
#define PCC_V4_RG_OFF			0x34
#define PCC_V4_RB_OFF			0x40
#define PCC_V4_GB_OFF			0x4c
#define PCC_V4_RGB_OFF			0x58
#define PCC_V4_RR_OFF			0x64
#define PCC_V4_GG_OFF			0x70
#define PCC_V4_BB_OFF			0x7c

/* 3D Gamut v4.2 register offsets */
#define GAMUT_TABLE_SEL_OFF		0x04
#define GAMUT_UPPER_COLOR_OFF		0x08
#define GAMUT_LOWER_COLOR_OFF		0x0c
#define GAMUT_SCALEA_OFFSET_OFF		0x10
#define GAMUT_SCALEB_OFFSET_OFF		0xe0
#define GAMUT_TABLE0_SEL		BIT(12)
#define GAMUT_MAP_EN			BIT(1)
#define GAMUT_EN			BIT(0)
#define GAMUT_MODE_13B_OFF		640
#define GAMUT_MODE_5_OFF		1248

enum {
	GAMUT_HW_MODE_17 = 0,
	GAMUT_HW_MODE_5,
	GAMUT_HW_MODE_13A,
	GAMUT_HW_MODE_13B,
};

/* IGC v3.1 register offsets */
#define IGC_OPMODE_OFF			0x000
#define IGC_DITHER_OFF			0x7e0
#define IGC_C0_OFF			0x000
#define IGC_DATA_MASK			0xfffU
#define IGC_DSPP_SEL_MASK(n)		((0xfU & ~(1U << (n))) << 28)
#define IGC_INDEX_UPDATE		BIT(25)
#define IGC_EN				BIT(0)
#define IGC_DITHER_DATA_MASK		0xfU

/* GC v1.8 register offsets */
#define GC_C0_OFF			0x04
#define GC_C0_INDEX_OFF			0x08
#define GC_LUT_SWAP_OFF			0x1c
#define GC_8B_ROUND_EN			BIT(1)
#define GC_EN				BIT(0)

/* PA HSIC / SixZone / Memcol / Dither / VLUT register offsets & bits */
#define PA_HUE_OFF			0x1c
#define PA_SAT_OFF			0x20
#define PA_VAL_OFF			0x24
#define PA_CONT_OFF			0x28
#define PA_PWL_HOLD_OFF			0x40
#define PA_LUTV_SWAP_OFF		0x18
#define PA_LUTV_CTRL_OFF		0x4c
#define PA_DITH_MATRIX_OFF		0x04

#define PA_HUE_MASK			0xfffU
#define PA_SAT_MASK			0xffffU
#define PA_VAL_MASK			0xffU
#define PA_CONT_MASK			0xffU

#define DSPP_OP_PA_SKIN_EN		BIT(5)
#define DSPP_OP_PA_FOL_EN		BIT(6)
#define DSPP_OP_PA_SKY_EN		BIT(7)
#define DSPP_OP_PA_HIST_EN		BIT(16)
#define DSPP_OP_PA_EN			BIT(20)
#define DSPP_OP_PA_HUE_EN		BIT(25)
#define DSPP_OP_PA_SAT_EN		BIT(26)
#define DSPP_OP_PA_VAL_EN		BIT(27)
#define DSPP_OP_PA_CONT_EN		BIT(28)
#define DSPP_OP_SZ_HUE_EN		BIT(29)
#define DSPP_OP_SZ_SAT_EN		BIT(30)
#define DSPP_OP_SZ_VAL_EN		BIT(31)

#define DSPP_MEMCOL_PROT_BLEND_EN	BIT(3)
#define DSPP_MEMCOL_PROT_SIXZONE_EN	BIT(17)
#define DSPP_MEMCOL_PROT_CONT_EN	BIT(18)
#define DSPP_MEMCOL_PROT_HUE_EN		BIT(22)
#define DSPP_MEMCOL_PROT_SAT_EN		BIT(23)
#define DSPP_MEMCOL_PROT_VAL_EN		BIT(24)
#define DSPP_MEMCOL_PROT_MASK \
	(DSPP_MEMCOL_PROT_HUE_EN | DSPP_MEMCOL_PROT_SAT_EN | \
	 DSPP_MEMCOL_PROT_VAL_EN | DSPP_MEMCOL_PROT_CONT_EN | \
	 DSPP_MEMCOL_PROT_SIXZONE_EN | DSPP_MEMCOL_PROT_BLEND_EN)

#define PA_DSPP_DISABLE_REQUIRED(x) \
	(!((x) & (DSPP_OP_PA_SKIN_EN | DSPP_OP_PA_SKY_EN | \
		  DSPP_OP_PA_FOL_EN | DSPP_OP_PA_HUE_EN | \
		  DSPP_OP_PA_SAT_EN | DSPP_OP_PA_VAL_EN | \
		  DSPP_OP_PA_CONT_EN | DSPP_OP_PA_HIST_EN | \
		  DSPP_OP_SZ_HUE_EN | DSPP_OP_SZ_SAT_EN | \
		  DSPP_OP_SZ_VAL_EN)))

#define SIXZONE_ADJ_CURVE_P1_OFF	0x04
#define SIXZONE_THRESHOLDS_OFF		0x08

#define MEMCOL_PWL0_OFF			0x00
#define MEMCOL_SIZE0			0x14
#define MEMCOL_PWL2_OFF			0x3c
#define MEMCOL_SIZE1			0x08

struct psyche_dspp_prop_desc {
	const char *name;
	size_t size;
};

static const struct psyche_dspp_prop_desc psyche_dspp_prop_table[PSYCHE_DSPP_PROP_MAX] = {
	[PSYCHE_DSPP_PCC_V4]            = { "SDE_DSPP_PCC_V4", sizeof(struct psyche_msm_pcc) },
	[PSYCHE_DSPP_GAMUT_V4]          = { "SDE_DSPP_GAMUT_V4", sizeof(struct psyche_msm_3d_gamut) },
	[PSYCHE_DSPP_IGC_V3]            = { "SDE_DSPP_IGC_V3", sizeof(struct psyche_msm_igc_lut) },
	[PSYCHE_DSPP_GC_V1]             = { "SDE_DSPP_GC_V1", sizeof(struct psyche_msm_pgc_lut) },
	[PSYCHE_DSPP_PA_HSIC_V1]        = { "SDE_DSPP_PA_HSIC_V1", sizeof(struct psyche_msm_pa_hsic) },
	[PSYCHE_DSPP_PA_SIXZONE_V1]     = { "SDE_DSPP_PA_SIXZONE_V1", sizeof(struct psyche_msm_sixzone) },
	[PSYCHE_DSPP_PA_MEMCOL_SKIN_V1] = { "SDE_DSPP_PA_MEMCOL_SKIN_V1", sizeof(struct psyche_msm_memcol) },
	[PSYCHE_DSPP_PA_MEMCOL_SKY_V1]  = { "SDE_DSPP_PA_MEMCOL_SKY_V1", sizeof(struct psyche_msm_memcol) },
	[PSYCHE_DSPP_PA_MEMCOL_FOLIAGE_V1] = { "SDE_DSPP_PA_MEMCOL_FOLIAGE_V1", sizeof(struct psyche_msm_memcol) },
	[PSYCHE_DSPP_PA_MEMCOL_PROT_V1] = { "SDE_DSPP_PA_MEMCOL_PROT_V1", sizeof(struct psyche_msm_memcol) },
	[PSYCHE_DSPP_PA_DITHER_V1]      = { "SDE_DSPP_PA_DITHER_V1", sizeof(struct psyche_msm_pa_dither) },
	[PSYCHE_DSPP_VLUT_V1]           = { "SDE_DSPP_VLUT_V1", sizeof(struct psyche_msm_pa_vlut) },
};

const char *dpu_dspp_psyche_prop_name(enum psyche_dspp_prop prop)
{
	if (prop < 0 || prop >= PSYCHE_DSPP_PROP_MAX)
		return NULL;
	return psyche_dspp_prop_table[prop].name;
}

size_t dpu_dspp_psyche_prop_size(enum psyche_dspp_prop prop)
{
	if (prop < 0 || prop >= PSYCHE_DSPP_PROP_MAX)
		return 0;
	return psyche_dspp_prop_table[prop].size;
}

static void psyche_setup_dspp_pccv4(struct dpu_hw_dspp *ctx,
				    const struct psyche_msm_pcc *pcc)
{
	u32 pcc_base = ctx->cap->sblk->pcc.base ?: SM8250_DSPP_PCC_BASE;
	const struct psyche_msm_pcc_coeff *coeffs;
	int i;

	if (!pcc) {
		DPU_REG_WRITE(&ctx->hw, pcc_base, PCC_DIS);
		return;
	}

	for (i = 0; i < 3; i++) {
		u32 base = pcc_base + i * sizeof(u32);

		if (i == 0) {
			coeffs = &pcc->r;
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_RR_OFF, pcc->r_rr);
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_GG_OFF, pcc->r_gg);
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_BB_OFF, pcc->r_bb);
		} else if (i == 1) {
			coeffs = &pcc->g;
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_RR_OFF, pcc->g_rr);
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_GG_OFF, pcc->g_gg);
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_BB_OFF, pcc->g_bb);
		} else {
			coeffs = &pcc->b;
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_RR_OFF, pcc->b_rr);
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_GG_OFF, pcc->b_gg);
			DPU_REG_WRITE(&ctx->hw, base + PCC_V4_BB_OFF, pcc->b_bb);
		}

		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_C_OFF, coeffs->c);
		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_R_OFF, coeffs->r);
		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_G_OFF, coeffs->g);
		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_B_OFF, coeffs->b);
		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_RG_OFF, coeffs->rg);
		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_RB_OFF, coeffs->rb);
		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_GB_OFF, coeffs->gb);
		DPU_REG_WRITE(&ctx->hw, base + PCC_V4_RGB_OFF, coeffs->rgb);
	}

	DPU_REG_WRITE(&ctx->hw, pcc_base, PCC_EN);
}

static void psyche_setup_dspp_gamutv42(struct dpu_hw_dspp *ctx,
				       const struct psyche_msm_3d_gamut *payload)
{
	u32 base = SM8250_DSPP_GAMUT_BASE;
	u32 op_mode, tbl_len, tbl_off, scale_off, i, j;

	op_mode = DPU_REG_READ(&ctx->hw, base);
	if (!payload) {
		DPU_REG_WRITE(&ctx->hw, base, 0);
		return;
	}

	switch (payload->mode) {
	case PSYCHE_GAMUT_3D_MODE_17:
		tbl_len = PSYCHE_GAMUT_3D_MODE17_TBL_SZ;
		tbl_off = 0;
		scale_off = GAMUT_SCALEA_OFFSET_OFF;
		op_mode = GAMUT_HW_MODE_17;
		break;
	case PSYCHE_GAMUT_3D_MODE_13:
		op_mode = (op_mode & (BIT(4) - 1)) >> 2;
		if (op_mode == GAMUT_HW_MODE_13A)
			op_mode = GAMUT_HW_MODE_13B;
		else
			op_mode = GAMUT_HW_MODE_13A;
		tbl_len = PSYCHE_GAMUT_3D_MODE13_TBL_SZ;
		tbl_off = (op_mode == GAMUT_HW_MODE_13A) ? 0 : GAMUT_MODE_13B_OFF;
		scale_off = (op_mode == GAMUT_HW_MODE_13A) ?
			    GAMUT_SCALEA_OFFSET_OFF : GAMUT_SCALEB_OFFSET_OFF;
		op_mode <<= 2;
		break;
	case PSYCHE_GAMUT_3D_MODE_5:
		op_mode = GAMUT_HW_MODE_5 << 2;
		tbl_len = PSYCHE_GAMUT_3D_MODE5_TBL_SZ;
		tbl_off = GAMUT_MODE_5_OFF;
		scale_off = GAMUT_SCALEB_OFFSET_OFF;
		break;
	default:
		DRM_ERROR("psyche gamut: invalid mode %u\n", payload->mode);
		return;
	}

	if (payload->flags & PSYCHE_GAMUT_3D_MAP_EN)
		op_mode |= GAMUT_MAP_EN;
	op_mode |= GAMUT_EN;

	for (i = 0; i < PSYCHE_GAMUT_3D_TBL_NUM; i++) {
		u32 reg = (GAMUT_TABLE0_SEL << i) | (tbl_off & (BIT(11) - 1));

		DPU_REG_WRITE(&ctx->hw, base + GAMUT_TABLE_SEL_OFF, reg);
		for (j = 0; j < tbl_len; j++) {
			DPU_REG_WRITE(&ctx->hw, base + GAMUT_LOWER_COLOR_OFF,
				      payload->col[i][j].c2_c1);
			DPU_REG_WRITE(&ctx->hw, base + GAMUT_UPPER_COLOR_OFF,
				      payload->col[i][j].c0);
		}
	}

	if (op_mode & GAMUT_MAP_EN) {
		for (i = 0; i < PSYCHE_GAMUT_3D_SCALE_OFF_TBL_NUM; i++) {
			u32 tbl_base = base + scale_off +
				       i * PSYCHE_GAMUT_3D_SCALE_OFF_SZ * sizeof(u32);

			for (j = 0; j < PSYCHE_GAMUT_3D_SCALE_OFF_SZ; j++) {
				u32 raw = payload->scale_off[i][j];
				/* SM8250 Gamut v4.2 hardware shifts bits [28:12] left by 3 */
				u32 val = ((raw & 0x1ffff000U) << 3) | (raw & 0xfffU);

				DPU_REG_WRITE(&ctx->hw, tbl_base + j * sizeof(u32), val);
			}
		}
	}

	DPU_REG_WRITE(&ctx->hw, base, op_mode);
}

static void psyche_setup_dspp_igcv3(struct dpu_hw_dspp *ctx,
				    const struct psyche_msm_igc_lut *lut)
{
	const u32 *tbl[3];
	u32 dspp_sel;
	int i, j;

	if (!lut) {
		DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_IGC_BASE + IGC_OPMODE_OFF, 0);
		return;
	}

	if (!ctx->hw_top.blk_addr)
		return;

	dspp_sel = IGC_DSPP_SEL_MASK(ctx->idx - DSPP_0);
	tbl[0] = lut->c0;
	tbl[1] = lut->c1;
	tbl[2] = lut->c2;

	for (i = 0; i < 3; i++) {
		u32 off = IGC_C0_OFF + i * sizeof(u32);

		for (j = 0; j < PSYCHE_IGC_TBL_LEN; j++) {
			u32 val = (tbl[i][j] & IGC_DATA_MASK) | dspp_sel;

			if (j == 0)
				val |= IGC_INDEX_UPDATE;
			DPU_REG_WRITE(&ctx->hw_top, off, val);
		}
	}

	if (lut->flags & PSYCHE_IGC_DITHER_ENABLE)
		DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_IGC_BASE + IGC_DITHER_OFF,
			      lut->strength & IGC_DITHER_DATA_MASK);

	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_IGC_BASE + IGC_OPMODE_OFF, IGC_EN);
}

static void psyche_setup_dspp_gcv18(struct dpu_hw_dspp *ctx,
				    const struct psyche_msm_pgc_lut *lut)
{
	u32 base = SM8250_DSPP_GC_BASE;
	u32 c0_off, c1_off, c2_off, op_mode;
	int i;

	if (!lut) {
		DPU_REG_WRITE(&ctx->hw, base, 0);
		return;
	}

	c0_off = base + GC_C0_INDEX_OFF;
	c1_off = c0_off + sizeof(u32) * 2;
	c2_off = c1_off + sizeof(u32) * 2;
	DPU_REG_WRITE(&ctx->hw, c0_off, 0);
	DPU_REG_WRITE(&ctx->hw, c1_off, 0);
	DPU_REG_WRITE(&ctx->hw, c2_off, 0);

	c0_off = base + GC_C0_OFF;
	c1_off = c0_off + sizeof(u32) * 2;
	c2_off = c1_off + sizeof(u32) * 2;
	for (i = 0; i < PSYCHE_PGC_TBL_LEN; i++) {
		DPU_REG_WRITE(&ctx->hw, c0_off, lut->c0[i]);
		DPU_REG_WRITE(&ctx->hw, c1_off, lut->c1[i]);
		DPU_REG_WRITE(&ctx->hw, c2_off, lut->c2[i]);
	}

	DPU_REG_WRITE(&ctx->hw, base + GC_LUT_SWAP_OFF, BIT(0));
	op_mode = GC_EN | ((lut->flags & PSYCHE_PGC_8B_ROUND) ? GC_8B_ROUND_EN : 0);
	DPU_REG_WRITE(&ctx->hw, base, op_mode);
}

static void psyche_pa_write_field(struct dpu_hw_dspp *ctx, u32 off, u32 val,
				  u32 mask, u32 en_bit)
{
	u32 op = DPU_REG_READ(&ctx->hw, SM8250_DSPP_PA_BASE);

	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE + off, val & mask);
	if (!val) {
		op &= ~en_bit;
		if (PA_DSPP_DISABLE_REQUIRED(op))
			op &= ~DSPP_OP_PA_EN;
	} else {
		op |= en_bit | DSPP_OP_PA_EN;
	}
	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE, op);
}

static void psyche_setup_dspp_pa_hsic(struct dpu_hw_dspp *ctx,
				      const struct psyche_msm_pa_hsic *hsic)
{
	u32 hue = 0, sat = 0, val = 0, cont = 0;

	if (hsic) {
		if (hsic->flags & PSYCHE_PA_HSIC_HUE_ENABLE)
			hue = hsic->hue;
		if (hsic->flags & PSYCHE_PA_HSIC_SAT_ENABLE)
			sat = hsic->saturation;
		if (hsic->flags & PSYCHE_PA_HSIC_VAL_ENABLE)
			val = hsic->value;
		if (hsic->flags & PSYCHE_PA_HSIC_CONT_ENABLE)
			cont = hsic->contrast;
	}

	psyche_pa_write_field(ctx, PA_HUE_OFF, hue, PA_HUE_MASK, DSPP_OP_PA_HUE_EN);
	psyche_pa_write_field(ctx, PA_SAT_OFF, sat, PA_SAT_MASK, DSPP_OP_PA_SAT_EN);
	psyche_pa_write_field(ctx, PA_VAL_OFF, val, PA_VAL_MASK, DSPP_OP_PA_VAL_EN);
	psyche_pa_write_field(ctx, PA_CONT_OFF, cont, PA_CONT_MASK, DSPP_OP_PA_CONT_EN);
}

static void psyche_setup_dspp_sixzone(struct dpu_hw_dspp *ctx,
				      const struct psyche_msm_sixzone *sz)
{
	u32 op = DPU_REG_READ(&ctx->hw, SM8250_DSPP_PA_BASE);
	u32 local_op = 0, hold, addr;
	int i;

	if (!sz) {
		op &= ~(DSPP_OP_SZ_HUE_EN | DSPP_OP_SZ_SAT_EN | DSPP_OP_SZ_VAL_EN);
		if (PA_DSPP_DISABLE_REQUIRED(op))
			op &= ~DSPP_OP_PA_EN;
		DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE, op);
		return;
	}

	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_SIXZONE_BASE, BIT(26));
	addr = SM8250_DSPP_SIXZONE_BASE + SIXZONE_ADJ_CURVE_P1_OFF;
	for (i = 0; i < PSYCHE_SIXZONE_LUT_SIZE; i++) {
		DPU_REG_WRITE(&ctx->hw, addr, sz->curve[i].p1);
		DPU_REG_WRITE(&ctx->hw, addr - 4, sz->curve[i].p0);
	}

	addr = SM8250_DSPP_SIXZONE_BASE + SIXZONE_THRESHOLDS_OFF;
	DPU_REG_WRITE(&ctx->hw, addr, sz->threshold);
	DPU_REG_WRITE(&ctx->hw, addr + 4, sz->adjust_p0);
	DPU_REG_WRITE(&ctx->hw, addr + 8, sz->adjust_p1);

	hold = DPU_REG_READ(&ctx->hw, SM8250_DSPP_PA_BASE + PA_PWL_HOLD_OFF);
	hold &= ~(0xfU << 12);
	hold |= ((sz->sat_hold & 0x3U) << 12) | ((sz->val_hold & 0x3U) << 14);
	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE + PA_PWL_HOLD_OFF, hold);

	if (sz->flags & PSYCHE_SIXZONE_HUE_ENABLE)
		local_op |= DSPP_OP_SZ_HUE_EN;
	if (sz->flags & PSYCHE_SIXZONE_SAT_ENABLE)
		local_op |= DSPP_OP_SZ_SAT_EN;
	if (sz->flags & PSYCHE_SIXZONE_VAL_ENABLE)
		local_op |= DSPP_OP_SZ_VAL_EN;
	if (local_op)
		local_op |= DSPP_OP_PA_EN;

	op &= ~(0x7U << 29);
	op |= local_op;
	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE, op);
}

static void psyche_setup_dspp_memcol(struct dpu_hw_dspp *ctx, u32 idx, u32 en_bit,
				     const struct psyche_msm_memcol *mc)
{
	u32 op = DPU_REG_READ(&ctx->hw, SM8250_DSPP_PA_BASE);
	u32 addr, hold, hold_shift;

	if (!mc) {
		op &= ~en_bit;
		if (PA_DSPP_DISABLE_REQUIRED(op))
			op &= ~DSPP_OP_PA_EN;
		DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE, op);
		return;
	}

	addr = SM8250_DSPP_MEMCOL_BASE + MEMCOL_PWL0_OFF + idx * MEMCOL_SIZE0;
	DPU_REG_WRITE(&ctx->hw, addr, mc->color_adjust_p0);
	DPU_REG_WRITE(&ctx->hw, addr + 4, mc->color_adjust_p1);
	DPU_REG_WRITE(&ctx->hw, addr + 8, mc->hue_region);
	DPU_REG_WRITE(&ctx->hw, addr + 12, mc->sat_region);
	DPU_REG_WRITE(&ctx->hw, addr + 16, mc->val_region);

	addr = SM8250_DSPP_MEMCOL_BASE + MEMCOL_PWL2_OFF + idx * MEMCOL_SIZE1;
	DPU_REG_WRITE(&ctx->hw, addr, mc->color_adjust_p2);
	DPU_REG_WRITE(&ctx->hw, addr + 4, mc->blend_gain);

	hold_shift = idx * 4;
	hold = DPU_REG_READ(&ctx->hw, SM8250_DSPP_PA_BASE + PA_PWL_HOLD_OFF);
	hold &= ~(0xfU << hold_shift);
	hold |= ((mc->sat_hold & 0x3U) << hold_shift) |
		((mc->val_hold & 0x3U) << (hold_shift + 2));
	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE + PA_PWL_HOLD_OFF, hold);

	op |= en_bit | DSPP_OP_PA_EN;
	DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE, op);
}

static void psyche_setup_dspp_memcol_prot(struct dpu_hw_dspp *ctx,
					  const struct psyche_msm_memcol *mc)
{
	u32 op = DPU_REG_READ(&ctx->hw, SM8250_DSPP_PA_BASE);
	u32 local_op = 0;

	if (!mc) {
		op &= ~DSPP_MEMCOL_PROT_MASK;
		if (PA_DSPP_DISABLE_REQUIRED(op))
			op &= ~DSPP_OP_PA_EN;
		DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE, op);
		return;
	}

	if (mc->prot_flags & PSYCHE_MEMCOL_PROT_HUE)
		local_op |= DSPP_MEMCOL_PROT_HUE_EN;
	if (mc->prot_flags & PSYCHE_MEMCOL_PROT_SAT)
		local_op |= DSPP_MEMCOL_PROT_SAT_EN;
	if (mc->prot_flags & PSYCHE_MEMCOL_PROT_VAL)
		local_op |= DSPP_MEMCOL_PROT_VAL_EN;
	if (mc->prot_flags & PSYCHE_MEMCOL_PROT_CONT)
		local_op |= DSPP_MEMCOL_PROT_CONT_EN;
	if (mc->prot_flags & PSYCHE_MEMCOL_PROT_SIXZONE)
		local_op |= DSPP_MEMCOL_PROT_SIXZONE_EN;
	if (mc->prot_flags & PSYCHE_MEMCOL_PROT_BLEND)
		local_op |= DSPP_MEMCOL_PROT_BLEND_EN;

	if (local_op) {
		op &= ~DSPP_MEMCOL_PROT_MASK;
		op |= local_op | DSPP_OP_PA_EN;
		DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_PA_BASE, op);
	}
}

static void psyche_setup_dspp_pa_dither(struct dpu_hw_dspp *ctx,
					const struct psyche_msm_pa_dither *dith)
{
	u32 ctrl_off = SM8250_DSPP_PA_DITHER_BASE;
	u32 matrix_off = ctrl_off + PA_DITH_MATRIX_OFF;
	u32 op, i;

	if (!dith) {
		DPU_REG_WRITE(&ctx->hw, ctrl_off, 0);
		return;
	}

	for (i = 0; i < PSYCHE_DITHER_MATRIX_SZ; i += 4) {
		u32 data = (dith->matrix[i] & 0xfU) |
			   ((dith->matrix[i + 1] & 0xfU) << 4) |
			   ((dith->matrix[i + 2] & 0xfU) << 8) |
			   ((dith->matrix[i + 3] & 0xfU) << 12);

		DPU_REG_WRITE(&ctx->hw, matrix_off + i, data);
	}

	op = BIT(0) | (dith->offset_en ? BIT(1) : 0) | ((dith->strength & 0xfU) << 4);
	DPU_REG_WRITE(&ctx->hw, ctrl_off, op);
}

static void psyche_setup_dspp_vlut(struct dpu_hw_dspp *ctx,
				   const struct psyche_msm_pa_vlut *vlut)
{
	u32 ctrl_off = SM8250_DSPP_PA_BASE + PA_LUTV_CTRL_OFF;
	u32 swap_off = SM8250_DSPP_PA_BASE + PA_LUTV_SWAP_OFF;
	int i, j;

	if (!vlut) {
		DPU_REG_WRITE(&ctx->hw, ctrl_off, 0);
		return;
	}

	for (i = 0, j = 0; i < PSYCHE_PA_VLUT_SIZE; i += 2, j += 4) {
		u32 tmp = (vlut->val[i] & 0x3ffU) | ((vlut->val[i + 1] & 0x3ffU) << 16);

		DPU_REG_WRITE(&ctx->hw, SM8250_DSPP_VLUT_BASE + j, tmp);
	}
	DPU_REG_WRITE(&ctx->hw, ctrl_off, 1);
	DPU_REG_WRITE(&ctx->hw, swap_off, 1);
}

void dpu_dspp_setup_psyche_feature(struct dpu_hw_dspp *ctx,
				   enum psyche_dspp_prop prop,
				   const void *payload, size_t len)
{
	/* Compile-time ABI verification against vendor libsdmcore.so */
	BUILD_BUG_ON(sizeof(struct psyche_msm_pcc) != 144);
	BUILD_BUG_ON(sizeof(struct psyche_msm_3d_gamut) != 39536);
	BUILD_BUG_ON(sizeof(struct psyche_msm_igc_lut) != 3096);
	BUILD_BUG_ON(sizeof(struct psyche_msm_pgc_lut) != 6152);
	BUILD_BUG_ON(sizeof(struct psyche_msm_pa_hsic) != 24);
	BUILD_BUG_ON(sizeof(struct psyche_msm_sixzone) != 3104);
	BUILD_BUG_ON(sizeof(struct psyche_msm_memcol) != 56);
	BUILD_BUG_ON(sizeof(struct psyche_msm_pa_dither) != 80);
	BUILD_BUG_ON(sizeof(struct psyche_msm_pa_vlut) != 1032);

	if (!ctx)
		return;
	if (payload && len != dpu_dspp_psyche_prop_size(prop)) {
		DRM_ERROR("psyche dspp prop %d bad size %zu (expected %zu)\n",
			  prop, len, dpu_dspp_psyche_prop_size(prop));
		return;
	}

	switch (prop) {
	case PSYCHE_DSPP_PCC_V4:
		psyche_setup_dspp_pccv4(ctx, payload);
		break;
	case PSYCHE_DSPP_GAMUT_V4:
		psyche_setup_dspp_gamutv42(ctx, payload);
		break;
	case PSYCHE_DSPP_IGC_V3:
		psyche_setup_dspp_igcv3(ctx, payload);
		break;
	case PSYCHE_DSPP_GC_V1:
		psyche_setup_dspp_gcv18(ctx, payload);
		break;
	case PSYCHE_DSPP_PA_HSIC_V1:
		psyche_setup_dspp_pa_hsic(ctx, payload);
		break;
	case PSYCHE_DSPP_PA_SIXZONE_V1:
		psyche_setup_dspp_sixzone(ctx, payload);
		break;
	case PSYCHE_DSPP_PA_MEMCOL_SKIN_V1:
		psyche_setup_dspp_memcol(ctx, 0, DSPP_OP_PA_SKIN_EN, payload);
		break;
	case PSYCHE_DSPP_PA_MEMCOL_SKY_V1:
		psyche_setup_dspp_memcol(ctx, 1, DSPP_OP_PA_SKY_EN, payload);
		break;
	case PSYCHE_DSPP_PA_MEMCOL_FOLIAGE_V1:
		psyche_setup_dspp_memcol(ctx, 2, DSPP_OP_PA_FOL_EN, payload);
		break;
	case PSYCHE_DSPP_PA_MEMCOL_PROT_V1:
		psyche_setup_dspp_memcol_prot(ctx, payload);
		break;
	case PSYCHE_DSPP_PA_DITHER_V1:
		psyche_setup_dspp_pa_dither(ctx, payload);
		break;
	case PSYCHE_DSPP_VLUT_V1:
		psyche_setup_dspp_vlut(ctx, payload);
		break;
	default:
		break;
	}
}

/**
 * dpu_hw_dspp_init() - Initializes the DSPP hw driver object.
 * should be called once before accessing every DSPP.
 * @dev:  Corresponding device for devres management
 * @cfg:  DSPP catalog entry for which driver object is required
 * @addr: Mapped register io address of MDP
 * Return: pointer to structure or ERR_PTR
 */
struct dpu_hw_dspp *dpu_hw_dspp_init(struct drm_device *dev,
				     const struct dpu_dspp_cfg *cfg,
				     void __iomem *addr)
{
	struct dpu_hw_dspp *c;

	if (!addr)
		return ERR_PTR(-EINVAL);

	c = drmm_kzalloc(dev, sizeof(*c), GFP_KERNEL);
	if (!c)
		return ERR_PTR(-ENOMEM);

	c->hw.blk_addr = addr + cfg->base;
	c->hw.log_mask = DPU_DBG_MASK_DSPP;
	c->hw_top.blk_addr = addr + SM8250_DSPP_TOP_OFF;
	c->hw_top.log_mask = DPU_DBG_MASK_DSPP;

	/* Assign ops */
	c->idx = cfg->id;
	c->cap = cfg;
	if (c->cap->sblk->pcc.base)
		c->ops.setup_pcc = dpu_setup_dspp_pcc;

	return c;
}
