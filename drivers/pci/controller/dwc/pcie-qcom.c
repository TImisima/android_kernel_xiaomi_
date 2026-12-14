// SPDX-License-Identifier: GPL-2.0
/*
 * Qualcomm PCIe root complex driver
 *
 * Copyright (c) 2014-2015, The Linux Foundation. All rights reserved.
 * Copyright 2015 Linaro Limited.
 *
 * Author: Stanimir Varbanov <svarbanov@mm-sol.com>
 */

#include <linux/clk.h>
#include <linux/crc8.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/interconnect.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kernel.h>
#include <linux/limits.h>
#include <linux/init.h>
#include <linux/mhi.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_pci.h>
#include <linux/pci.h>
#include <linux/pci-ecam.h>
#include <linux/pm_opp.h>
#include <linux/pm_runtime.h>
#include <linux/pm_wakeirq.h>
#include <linux/kernel_stat.h>
#include <linux/platform_device.h>
#include <linux/phy/pcie.h>
#include <linux/phy/phy.h>
#include <linux/regulator/consumer.h>
#include <linux/reset.h>
#include <linux/rpmsg.h>
#include <linux/slab.h>
#include <linux/suspend.h>
#include <linux/types.h>
#include <linux/units.h>

#include "../../../soc/qcom/psyche-rpmh.h"
#include "../../pci.h"
#include "../pci-host-common.h"
#include "pcie-designware.h"
#include "pcie-qcom-common.h"

/* PARF registers */
#define PARF_SYS_CTRL				0x00
#define PARF_PM_CTRL				0x20
#define PARF_PM_STTS				0x24
#define PM_ENTER_L23				BIT(5)
#define PARF_PCS_DEEMPH				0x34
#define PARF_PCS_SWING				0x38
#define PARF_PHY_CTRL				0x40
#define PARF_PHY_REFCLK				0x4c
#define PARF_CONFIG_BITS			0x50
#define PARF_DBI_BASE_ADDR			0x168
#define PARF_SLV_ADDR_SPACE_SIZE		0x16c
#define PARF_MHI_CLOCK_RESET_CTRL		0x174
#define PARF_AXI_MSTR_WR_ADDR_HALT		0x178
#define PARF_AXI_MSTR_WR_ADDR_HALT_V2		0x1a8
#define PARF_Q2A_FLUSH				0x1ac
#define PARF_LTSSM				0x1b0
#define PARF_SLV_DBI_ELBI			0x1b4
#define PARF_SID_OFFSET				0x234
#define PARF_BDF_TRANSLATE_CFG			0x24c
#define PARF_DBI_BASE_ADDR_V2			0x350
#define PARF_DBI_BASE_ADDR_V2_HI		0x354
#define PARF_SLV_ADDR_SPACE_SIZE_V2		0x358
#define PARF_SLV_ADDR_SPACE_SIZE_V2_HI		0x35c
#define PARF_BLOCK_SLV_AXI_WR_BASE		0x360
#define PARF_BLOCK_SLV_AXI_WR_BASE_HI		0x364
#define PARF_BLOCK_SLV_AXI_WR_LIMIT		0x368
#define PARF_BLOCK_SLV_AXI_WR_LIMIT_HI		0x36c
#define PARF_BLOCK_SLV_AXI_RD_BASE		0x370
#define PARF_BLOCK_SLV_AXI_RD_BASE_HI		0x374
#define PARF_BLOCK_SLV_AXI_RD_LIMIT		0x378
#define PARF_BLOCK_SLV_AXI_RD_LIMIT_HI		0x37c
#define PARF_ECAM_BASE				0x380
#define PARF_ECAM_BASE_HI			0x384
#define PARF_NO_SNOOP_OVERRIDE			0x3d4
#define PARF_ATU_BASE_ADDR			0x634
#define PARF_ATU_BASE_ADDR_HI			0x638
#define PARF_DEVICE_TYPE			0x1000
#define PARF_BDF_TO_SID_TABLE_N			0x2000
#define PARF_BDF_TO_SID_CFG			0x2c00

/* ELBI registers */
#define ELBI_SYS_CTRL				0x04

/* DBI registers */
#define AXI_MSTR_RESP_COMP_CTRL0		0x818
#define AXI_MSTR_RESP_COMP_CTRL1		0x81c

/* MHI registers */
#define PARF_DEBUG_CNT_PM_LINKST_IN_L2		0xc04
#define PARF_DEBUG_CNT_PM_LINKST_IN_L1		0xc0c
#define PARF_DEBUG_CNT_PM_LINKST_IN_L0S		0xc10
#define PARF_DEBUG_CNT_AUX_CLK_IN_L1SUB_L1	0xc84
#define PARF_DEBUG_CNT_AUX_CLK_IN_L1SUB_L2	0xc88

/* PARF_SYS_CTRL register fields */
#define MAC_PHY_POWERDOWN_IN_P2_D_MUX_EN	BIT(29)
#define PCIE_ECAM_BLOCKER_EN			BIT(26)
#define MST_WAKEUP_EN				BIT(13)
#define SLV_WAKEUP_EN				BIT(12)
#define MSTR_ACLK_CGC_DIS			BIT(10)
#define SLV_ACLK_CGC_DIS			BIT(9)
#define CORE_CLK_CGC_DIS			BIT(6)
#define AUX_PWR_DET				BIT(4)
#define L23_CLK_RMV_DIS				BIT(2)
#define L1_CLK_RMV_DIS				BIT(1)

/* PARF_PM_CTRL register fields */
#define REQ_NOT_ENTR_L1				BIT(5)

/* PARF_PCS_DEEMPH register fields */
#define PCS_DEEMPH_TX_DEEMPH_GEN1(x)		FIELD_PREP(GENMASK(21, 16), x)
#define PCS_DEEMPH_TX_DEEMPH_GEN2_3_5DB(x)	FIELD_PREP(GENMASK(13, 8), x)
#define PCS_DEEMPH_TX_DEEMPH_GEN2_6DB(x)	FIELD_PREP(GENMASK(5, 0), x)

/* PARF_PCS_SWING register fields */
#define PCS_SWING_TX_SWING_FULL(x)		FIELD_PREP(GENMASK(14, 8), x)
#define PCS_SWING_TX_SWING_LOW(x)		FIELD_PREP(GENMASK(6, 0), x)

/* PARF_PHY_CTRL register fields */
#define PHY_CTRL_PHY_TX0_TERM_OFFSET_MASK	GENMASK(20, 16)
#define PHY_CTRL_PHY_TX0_TERM_OFFSET(x)		FIELD_PREP(PHY_CTRL_PHY_TX0_TERM_OFFSET_MASK, x)
#define PHY_TEST_PWR_DOWN			BIT(0)

/* PARF_PHY_REFCLK register fields */
#define PHY_REFCLK_SSP_EN			BIT(16)
#define PHY_REFCLK_USE_PAD			BIT(12)

/* PARF_CONFIG_BITS register fields */
#define PHY_RX0_EQ(x)				FIELD_PREP(GENMASK(26, 24), x)

/* PARF_SLV_ADDR_SPACE_SIZE register value */
#define SLV_ADDR_SPACE_SZ			0x80000000

/* PARF_MHI_CLOCK_RESET_CTRL register fields */
#define AHB_CLK_EN				BIT(0)
#define MSTR_AXI_CLK_EN				BIT(1)
#define BYPASS					BIT(4)

/* PARF_AXI_MSTR_WR_ADDR_HALT register fields */
#define EN					BIT(31)

/* PARF_LTSSM register fields */
#define LTSSM_EN				BIT(8)

/* PARF_SLV_DBI_ELBI */
#define SLV_DBI_ELBI_ADDR_BASE			GENMASK(11, 0)

/* PARF_NO_SNOOP_OVERRIDE register fields */
#define WR_NO_SNOOP_OVERRIDE_EN			BIT(1)
#define RD_NO_SNOOP_OVERRIDE_EN			BIT(3)

/* PARF_DEVICE_TYPE register fields */
#define DEVICE_TYPE_RC				0x4

/* PARF_BDF_TO_SID_CFG fields */
#define BDF_TO_SID_BYPASS			BIT(0)

/* ELBI_SYS_CTRL register fields */
#define ELBI_PME_TURN_OFF			BIT(4)
#define ELBI_SYS_CTRL_LT_ENABLE			BIT(0)

/* AXI_MSTR_RESP_COMP_CTRL0 register fields */
#define CFG_REMOTE_RD_REQ_BRIDGE_SIZE_2K	0x4
#define CFG_REMOTE_RD_REQ_BRIDGE_SIZE_4K	0x5

/* AXI_MSTR_RESP_COMP_CTRL1 register fields */
#define CFG_BRIDGE_SB_INIT			BIT(0)

/* PCI_EXP_SLTCAP register fields */
#define PCIE_CAP_SLOT_POWER_LIMIT_VAL		FIELD_PREP(PCI_EXP_SLTCAP_SPLV, 250)
#define PCIE_CAP_SLOT_POWER_LIMIT_SCALE		FIELD_PREP(PCI_EXP_SLTCAP_SPLS, 1)
#define PCIE_CAP_SLOT_VAL			(PCI_EXP_SLTCAP_ABP | \
						PCI_EXP_SLTCAP_PCP | \
						PCI_EXP_SLTCAP_MRLSP | \
						PCI_EXP_SLTCAP_AIP | \
						PCI_EXP_SLTCAP_PIP | \
						PCI_EXP_SLTCAP_HPS | \
						PCI_EXP_SLTCAP_EIP | \
						PCIE_CAP_SLOT_POWER_LIMIT_VAL | \
						PCIE_CAP_SLOT_POWER_LIMIT_SCALE)

#define PERST_DELAY_US				1000

#define QCOM_PCIE_CRC8_POLYNOMIAL		(BIT(2) | BIT(1) | BIT(0))

#define QCOM_PCIE_LINK_SPEED_TO_BW(speed) \
		Mbps_to_icc(PCIE_SPEED2MBS_ENC(pcie_link_speed[speed]))

struct qcom_pcie_resources_1_0_0 {
	struct clk_bulk_data *clks;
	int num_clks;
	struct reset_control *core;
	struct regulator *vdda;
};

#define QCOM_PCIE_2_1_0_MAX_RESETS		6
#define QCOM_PCIE_2_1_0_MAX_SUPPLY		3
struct qcom_pcie_resources_2_1_0 {
	struct clk_bulk_data *clks;
	int num_clks;
	struct reset_control_bulk_data resets[QCOM_PCIE_2_1_0_MAX_RESETS];
	int num_resets;
	struct regulator_bulk_data supplies[QCOM_PCIE_2_1_0_MAX_SUPPLY];
};

#define QCOM_PCIE_2_3_2_MAX_SUPPLY		2
struct qcom_pcie_resources_2_3_2 {
	struct clk_bulk_data *clks;
	int num_clks;
	struct regulator_bulk_data supplies[QCOM_PCIE_2_3_2_MAX_SUPPLY];
};

#define QCOM_PCIE_2_3_3_MAX_RESETS		7
struct qcom_pcie_resources_2_3_3 {
	struct clk_bulk_data *clks;
	int num_clks;
	struct reset_control_bulk_data rst[QCOM_PCIE_2_3_3_MAX_RESETS];
};

#define QCOM_PCIE_2_4_0_MAX_RESETS		12
struct qcom_pcie_resources_2_4_0 {
	struct clk_bulk_data *clks;
	int num_clks;
	struct reset_control_bulk_data resets[QCOM_PCIE_2_4_0_MAX_RESETS];
	int num_resets;
};

#define QCOM_PCIE_2_7_0_MAX_SUPPLIES		2
struct qcom_pcie_resources_2_7_0 {
	struct clk_bulk_data *clks;
	int num_clks;
	struct regulator_bulk_data supplies[QCOM_PCIE_2_7_0_MAX_SUPPLIES];
	struct reset_control *rst;
};

struct qcom_pcie_resources_2_9_0 {
	struct clk_bulk_data *clks;
	int num_clks;
	struct reset_control *rst;
};

union qcom_pcie_resources {
	struct qcom_pcie_resources_1_0_0 v1_0_0;
	struct qcom_pcie_resources_2_1_0 v2_1_0;
	struct qcom_pcie_resources_2_3_2 v2_3_2;
	struct qcom_pcie_resources_2_3_3 v2_3_3;
	struct qcom_pcie_resources_2_4_0 v2_4_0;
	struct qcom_pcie_resources_2_7_0 v2_7_0;
	struct qcom_pcie_resources_2_9_0 v2_9_0;
};

struct qcom_pcie;

struct qcom_pcie_ops {
	int (*get_resources)(struct qcom_pcie *pcie);
	int (*init)(struct qcom_pcie *pcie);
	int (*post_init)(struct qcom_pcie *pcie);
	void (*host_post_init)(struct qcom_pcie *pcie);
	void (*deinit)(struct qcom_pcie *pcie);
	void (*ltssm_enable)(struct qcom_pcie *pcie);
	int (*config_sid)(struct qcom_pcie *pcie);
};

 /**
  * struct qcom_pcie_cfg - Per SoC config struct
  * @ops: qcom PCIe ops structure
  * @override_no_snoop: Override NO_SNOOP attribute in TLP to enable cache
  * snooping
  * @firmware_managed: Set if the Root Complex is firmware managed
  */
struct qcom_pcie_cfg {
	const struct qcom_pcie_ops *ops;
	bool override_no_snoop;
	bool firmware_managed;
	bool no_l0s;
};

struct qcom_pcie_port {
	struct list_head list;
	struct gpio_desc *reset;
	struct phy *phy;
};

struct qcom_pcie {
	struct dw_pcie *pci;
	void __iomem *parf;			/* DT parf */
	void __iomem *mhi;
	union qcom_pcie_resources res;
	struct icc_path *icc_mem;
	struct icc_path *icc_cpu;
	const struct qcom_pcie_cfg *cfg;
	struct dentry *debugfs;
	struct list_head ports;
	bool suspended;
	struct pci_bus *wifi_bus;
	struct pci_ops *wifi_root_ops;
	struct pci_ops *wifi_child_ops;
	struct gpio_desc *wake_gpio;
	int diag_wake_irq;
	unsigned int diag_irq_count;
	bool use_pm_opp;
};

#define to_qcom_pcie(x)		dev_get_drvdata((x)->dev)

static void qcom_perst_assert(struct qcom_pcie *pcie, bool assert)
{
	struct qcom_pcie_port *port;
	int val = assert ? 1 : 0;

	list_for_each_entry(port, &pcie->ports, list)
		gpiod_set_value_cansleep(port->reset, val);

	usleep_range(PERST_DELAY_US, PERST_DELAY_US + 500);
}

static void qcom_ep_reset_assert(struct qcom_pcie *pcie)
{
	qcom_perst_assert(pcie, true);
}

static void qcom_ep_reset_deassert(struct qcom_pcie *pcie)
{
	/* Ensure that PERST has been asserted for at least 100 ms */
	msleep(PCIE_T_PVPERL_MS);
	qcom_perst_assert(pcie, false);
}

static void qcom_pci_config_ecam(struct dw_pcie_rp *pp)
{
	struct dw_pcie *pci = to_dw_pcie_from_pp(pp);
	struct qcom_pcie *pcie = to_qcom_pcie(pci);
	u64 addr, addr_end;
	u32 val;

	writel_relaxed(lower_32_bits(pci->dbi_phys_addr), pcie->parf + PARF_ECAM_BASE);
	writel_relaxed(upper_32_bits(pci->dbi_phys_addr), pcie->parf + PARF_ECAM_BASE_HI);

	/*
	 * The only device on the root bus is a single Root Port. If we try to
	 * access any devices other than Device/Function 00.0 on Bus 0, the TLP
	 * will go outside of the controller to the PCI bus. But with CFG Shift
	 * Feature (ECAM) enabled in iATU, there is no guarantee that the
	 * response is going to be all F's. Hence, to make sure that the
	 * requester gets all F's response for accesses other than the Root
	 * Port, configure iATU to block the transactions starting from
	 * function 1 of the root bus to the end of the root bus (i.e., from
	 * dbi_base + 4KB to dbi_base + 1MB).
	 */
	addr = pci->dbi_phys_addr + SZ_4K;
	writel_relaxed(lower_32_bits(addr), pcie->parf + PARF_BLOCK_SLV_AXI_WR_BASE);
	writel_relaxed(upper_32_bits(addr), pcie->parf + PARF_BLOCK_SLV_AXI_WR_BASE_HI);

	writel_relaxed(lower_32_bits(addr), pcie->parf + PARF_BLOCK_SLV_AXI_RD_BASE);
	writel_relaxed(upper_32_bits(addr), pcie->parf + PARF_BLOCK_SLV_AXI_RD_BASE_HI);

	addr_end = pci->dbi_phys_addr + SZ_1M - 1;

	writel_relaxed(lower_32_bits(addr_end), pcie->parf + PARF_BLOCK_SLV_AXI_WR_LIMIT);
	writel_relaxed(upper_32_bits(addr_end), pcie->parf + PARF_BLOCK_SLV_AXI_WR_LIMIT_HI);

	writel_relaxed(lower_32_bits(addr_end), pcie->parf + PARF_BLOCK_SLV_AXI_RD_LIMIT);
	writel_relaxed(upper_32_bits(addr_end), pcie->parf + PARF_BLOCK_SLV_AXI_RD_LIMIT_HI);

	val = readl_relaxed(pcie->parf + PARF_SYS_CTRL);
	val |= PCIE_ECAM_BLOCKER_EN;
	writel_relaxed(val, pcie->parf + PARF_SYS_CTRL);
}

static int qcom_pcie_start_link(struct dw_pcie *pci)
{
	struct qcom_pcie *pcie = to_qcom_pcie(pci);

	qcom_pcie_common_set_equalization(pci);

	if (pcie_link_speed[pci->max_link_speed] == PCIE_SPEED_16_0GT)
		qcom_pcie_common_set_16gt_lane_margining(pci);

	/* Enable Link Training state machine */
	if (pcie->cfg->ops->ltssm_enable)
		pcie->cfg->ops->ltssm_enable(pcie);

	return 0;
}

static void qcom_pcie_clear_aspm_l0s(struct dw_pcie *pci)
{
	struct qcom_pcie *pcie = to_qcom_pcie(pci);
	u16 offset;
	u32 val;

	if (!pcie->cfg->no_l0s)
		return;

	offset = dw_pcie_find_capability(pci, PCI_CAP_ID_EXP);

	dw_pcie_dbi_ro_wr_en(pci);

	val = readl(pci->dbi_base + offset + PCI_EXP_LNKCAP);
	val &= ~PCI_EXP_LNKCAP_ASPM_L0S;
	writel(val, pci->dbi_base + offset + PCI_EXP_LNKCAP);

	dw_pcie_dbi_ro_wr_dis(pci);
}

static void qcom_pcie_set_slot_nccs(struct dw_pcie *pci)
{
	u16 offset = dw_pcie_find_capability(pci, PCI_CAP_ID_EXP);
	u32 val;

	dw_pcie_dbi_ro_wr_en(pci);

	/*
	 * Qcom PCIe Root Ports do not support generating command completion
	 * notifications for the Hot-Plug commands. So set the NCCS field to
	 * avoid waiting for the completions.
	 */
	val = readl(pci->dbi_base + offset + PCI_EXP_SLTCAP);
	val |= PCI_EXP_SLTCAP_NCCS;
	writel(val, pci->dbi_base + offset + PCI_EXP_SLTCAP);

	dw_pcie_dbi_ro_wr_dis(pci);
}

static void qcom_pcie_configure_dbi_base(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;

	if (pci->dbi_phys_addr) {
		/*
		 * PARF_DBI_BASE_ADDR register is in CPU domain and require to
		 * be programmed with CPU physical address.
		 */
		writel(lower_32_bits(pci->dbi_phys_addr), pcie->parf +
							PARF_DBI_BASE_ADDR);
		writel(SLV_ADDR_SPACE_SZ, pcie->parf +
						PARF_SLV_ADDR_SPACE_SIZE);
	}
}

static void qcom_pcie_configure_dbi_atu_base(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;

	if (pci->dbi_phys_addr) {
		/*
		 * PARF_DBI_BASE_ADDR_V2 and PARF_ATU_BASE_ADDR registers are
		 * in CPU domain and require to be programmed with CPU
		 * physical addresses.
		 */
		writel(lower_32_bits(pci->dbi_phys_addr), pcie->parf +
							PARF_DBI_BASE_ADDR_V2);
		writel(upper_32_bits(pci->dbi_phys_addr), pcie->parf +
						PARF_DBI_BASE_ADDR_V2_HI);

		if (pci->atu_phys_addr) {
			writel(lower_32_bits(pci->atu_phys_addr), pcie->parf +
							PARF_ATU_BASE_ADDR);
			writel(upper_32_bits(pci->atu_phys_addr), pcie->parf +
							PARF_ATU_BASE_ADDR_HI);
		}

		writel(0x0, pcie->parf + PARF_SLV_ADDR_SPACE_SIZE_V2);
		writel(SLV_ADDR_SPACE_SZ, pcie->parf +
					PARF_SLV_ADDR_SPACE_SIZE_V2_HI);
	}
}

static void qcom_pcie_2_1_0_ltssm_enable(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;
	u32 val;

	if (!pci->elbi_base) {
		dev_err(pci->dev, "ELBI is not present\n");
		return;
	}
	/* enable link training */
	val = readl(pci->elbi_base + ELBI_SYS_CTRL);
	val |= ELBI_SYS_CTRL_LT_ENABLE;
	writel(val, pci->elbi_base + ELBI_SYS_CTRL);
}

static int qcom_pcie_get_resources_2_1_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_1_0 *res = &pcie->res.v2_1_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	bool is_apq = of_device_is_compatible(dev->of_node, "qcom,pcie-apq8064");
	int ret;

	res->supplies[0].supply = "vdda";
	res->supplies[1].supply = "vdda_phy";
	res->supplies[2].supply = "vdda_refclk";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(res->supplies),
				      res->supplies);
	if (ret)
		return ret;

	res->num_clks = devm_clk_bulk_get_all(dev, &res->clks);
	if (res->num_clks < 0) {
		dev_err(dev, "Failed to get clocks\n");
		return res->num_clks;
	}

	res->resets[0].id = "pci";
	res->resets[1].id = "axi";
	res->resets[2].id = "ahb";
	res->resets[3].id = "por";
	res->resets[4].id = "phy";
	res->resets[5].id = "ext";

	/* ext is optional on APQ8016 */
	res->num_resets = is_apq ? 5 : 6;
	ret = devm_reset_control_bulk_get_exclusive(dev, res->num_resets, res->resets);
	if (ret < 0)
		return ret;

	return 0;
}

static void qcom_pcie_deinit_2_1_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_1_0 *res = &pcie->res.v2_1_0;

	clk_bulk_disable_unprepare(res->num_clks, res->clks);
	reset_control_bulk_assert(res->num_resets, res->resets);

	writel(1, pcie->parf + PARF_PHY_CTRL);

	regulator_bulk_disable(ARRAY_SIZE(res->supplies), res->supplies);
}

static int qcom_pcie_init_2_1_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_1_0 *res = &pcie->res.v2_1_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	/* reset the PCIe interface as uboot can leave it undefined state */
	ret = reset_control_bulk_assert(res->num_resets, res->resets);
	if (ret < 0) {
		dev_err(dev, "cannot assert resets\n");
		return ret;
	}

	ret = regulator_bulk_enable(ARRAY_SIZE(res->supplies), res->supplies);
	if (ret < 0) {
		dev_err(dev, "cannot enable regulators\n");
		return ret;
	}

	ret = reset_control_bulk_deassert(res->num_resets, res->resets);
	if (ret < 0) {
		dev_err(dev, "cannot deassert resets\n");
		regulator_bulk_disable(ARRAY_SIZE(res->supplies), res->supplies);
		return ret;
	}

	return 0;
}

static int qcom_pcie_post_init_2_1_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_1_0 *res = &pcie->res.v2_1_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	struct device_node *node = dev->of_node;
	u32 val;
	int ret;

	/* enable PCIe clocks and resets */
	val = readl(pcie->parf + PARF_PHY_CTRL);
	val &= ~PHY_TEST_PWR_DOWN;
	writel(val, pcie->parf + PARF_PHY_CTRL);

	ret = clk_bulk_prepare_enable(res->num_clks, res->clks);
	if (ret)
		return ret;

	if (of_device_is_compatible(node, "qcom,pcie-ipq8064") ||
	    of_device_is_compatible(node, "qcom,pcie-ipq8064-v2")) {
		writel(PCS_DEEMPH_TX_DEEMPH_GEN1(24) |
			       PCS_DEEMPH_TX_DEEMPH_GEN2_3_5DB(24) |
			       PCS_DEEMPH_TX_DEEMPH_GEN2_6DB(34),
		       pcie->parf + PARF_PCS_DEEMPH);
		writel(PCS_SWING_TX_SWING_FULL(120) |
			       PCS_SWING_TX_SWING_LOW(120),
		       pcie->parf + PARF_PCS_SWING);
		writel(PHY_RX0_EQ(4), pcie->parf + PARF_CONFIG_BITS);
	}

	if (of_device_is_compatible(node, "qcom,pcie-ipq8064")) {
		/* set TX termination offset */
		val = readl(pcie->parf + PARF_PHY_CTRL);
		val &= ~PHY_CTRL_PHY_TX0_TERM_OFFSET_MASK;
		val |= PHY_CTRL_PHY_TX0_TERM_OFFSET(7);
		writel(val, pcie->parf + PARF_PHY_CTRL);
	}

	/* enable external reference clock */
	val = readl(pcie->parf + PARF_PHY_REFCLK);
	/* USE_PAD is required only for ipq806x */
	if (!of_device_is_compatible(node, "qcom,pcie-apq8064"))
		val &= ~PHY_REFCLK_USE_PAD;
	val |= PHY_REFCLK_SSP_EN;
	writel(val, pcie->parf + PARF_PHY_REFCLK);

	/* wait for clock acquisition */
	usleep_range(1000, 1500);

	/* Set the Max TLP size to 2K, instead of using default of 4K */
	writel(CFG_REMOTE_RD_REQ_BRIDGE_SIZE_2K,
	       pci->dbi_base + AXI_MSTR_RESP_COMP_CTRL0);
	writel(CFG_BRIDGE_SB_INIT,
	       pci->dbi_base + AXI_MSTR_RESP_COMP_CTRL1);

	qcom_pcie_set_slot_nccs(pcie->pci);

	return 0;
}

static int qcom_pcie_get_resources_1_0_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_1_0_0 *res = &pcie->res.v1_0_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;

	res->vdda = devm_regulator_get(dev, "vdda");
	if (IS_ERR(res->vdda))
		return PTR_ERR(res->vdda);

	res->num_clks = devm_clk_bulk_get_all(dev, &res->clks);
	if (res->num_clks < 0) {
		dev_err(dev, "Failed to get clocks\n");
		return res->num_clks;
	}

	res->core = devm_reset_control_get_exclusive(dev, "core");
	return PTR_ERR_OR_ZERO(res->core);
}

static void qcom_pcie_deinit_1_0_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_1_0_0 *res = &pcie->res.v1_0_0;

	reset_control_assert(res->core);
	clk_bulk_disable_unprepare(res->num_clks, res->clks);
	regulator_disable(res->vdda);
}

static int qcom_pcie_init_1_0_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_1_0_0 *res = &pcie->res.v1_0_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	ret = reset_control_deassert(res->core);
	if (ret) {
		dev_err(dev, "cannot deassert core reset\n");
		return ret;
	}

	ret = clk_bulk_prepare_enable(res->num_clks, res->clks);
	if (ret) {
		dev_err(dev, "cannot prepare/enable clocks\n");
		goto err_assert_reset;
	}

	ret = regulator_enable(res->vdda);
	if (ret) {
		dev_err(dev, "cannot enable vdda regulator\n");
		goto err_disable_clks;
	}

	return 0;

err_disable_clks:
	clk_bulk_disable_unprepare(res->num_clks, res->clks);
err_assert_reset:
	reset_control_assert(res->core);

	return ret;
}

static int qcom_pcie_post_init_1_0_0(struct qcom_pcie *pcie)
{
	qcom_pcie_configure_dbi_base(pcie);

	if (IS_ENABLED(CONFIG_PCI_MSI)) {
		u32 val = readl(pcie->parf + PARF_AXI_MSTR_WR_ADDR_HALT);

		val |= EN;
		writel(val, pcie->parf + PARF_AXI_MSTR_WR_ADDR_HALT);
	}

	qcom_pcie_set_slot_nccs(pcie->pci);

	return 0;
}

static void qcom_pcie_2_3_2_ltssm_enable(struct qcom_pcie *pcie)
{
	u32 val;

	/* enable link training */
	val = readl(pcie->parf + PARF_LTSSM);
	val |= LTSSM_EN;
	writel(val, pcie->parf + PARF_LTSSM);
}

static int qcom_pcie_get_resources_2_3_2(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_3_2 *res = &pcie->res.v2_3_2;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	res->supplies[0].supply = "vdda";
	res->supplies[1].supply = "vddpe-3v3";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(res->supplies),
				      res->supplies);
	if (ret)
		return ret;

	res->num_clks = devm_clk_bulk_get_all(dev, &res->clks);
	if (res->num_clks < 0) {
		dev_err(dev, "Failed to get clocks\n");
		return res->num_clks;
	}

	return 0;
}

static void qcom_pcie_deinit_2_3_2(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_3_2 *res = &pcie->res.v2_3_2;

	clk_bulk_disable_unprepare(res->num_clks, res->clks);
	regulator_bulk_disable(ARRAY_SIZE(res->supplies), res->supplies);
}

static int qcom_pcie_init_2_3_2(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_3_2 *res = &pcie->res.v2_3_2;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(res->supplies), res->supplies);
	if (ret < 0) {
		dev_err(dev, "cannot enable regulators\n");
		return ret;
	}

	ret = clk_bulk_prepare_enable(res->num_clks, res->clks);
	if (ret) {
		dev_err(dev, "cannot prepare/enable clocks\n");
		regulator_bulk_disable(ARRAY_SIZE(res->supplies), res->supplies);
		return ret;
	}

	return 0;
}

static int qcom_pcie_post_init_2_3_2(struct qcom_pcie *pcie)
{
	u32 val;

	/* enable PCIe clocks and resets */
	val = readl(pcie->parf + PARF_PHY_CTRL);
	val &= ~PHY_TEST_PWR_DOWN;
	writel(val, pcie->parf + PARF_PHY_CTRL);

	qcom_pcie_configure_dbi_base(pcie);

	/* MAC PHY_POWERDOWN MUX DISABLE  */
	val = readl(pcie->parf + PARF_SYS_CTRL);
	val &= ~MAC_PHY_POWERDOWN_IN_P2_D_MUX_EN;
	writel(val, pcie->parf + PARF_SYS_CTRL);

	val = readl(pcie->parf + PARF_MHI_CLOCK_RESET_CTRL);
	val |= BYPASS;
	writel(val, pcie->parf + PARF_MHI_CLOCK_RESET_CTRL);

	val = readl(pcie->parf + PARF_AXI_MSTR_WR_ADDR_HALT_V2);
	val |= EN;
	writel(val, pcie->parf + PARF_AXI_MSTR_WR_ADDR_HALT_V2);

	qcom_pcie_set_slot_nccs(pcie->pci);

	return 0;
}

static int qcom_pcie_get_resources_2_4_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_4_0 *res = &pcie->res.v2_4_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	bool is_ipq = of_device_is_compatible(dev->of_node, "qcom,pcie-ipq4019");
	int ret;

	res->num_clks = devm_clk_bulk_get_all(dev, &res->clks);
	if (res->num_clks < 0) {
		dev_err(dev, "Failed to get clocks\n");
		return res->num_clks;
	}

	res->resets[0].id = "axi_m";
	res->resets[1].id = "axi_s";
	res->resets[2].id = "axi_m_sticky";
	res->resets[3].id = "pipe_sticky";
	res->resets[4].id = "pwr";
	res->resets[5].id = "ahb";
	res->resets[6].id = "pipe";
	res->resets[7].id = "axi_m_vmid";
	res->resets[8].id = "axi_s_xpu";
	res->resets[9].id = "parf";
	res->resets[10].id = "phy";
	res->resets[11].id = "phy_ahb";

	res->num_resets = is_ipq ? 12 : 6;

	ret = devm_reset_control_bulk_get_exclusive(dev, res->num_resets, res->resets);
	if (ret < 0)
		return ret;

	return 0;
}

static void qcom_pcie_deinit_2_4_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_4_0 *res = &pcie->res.v2_4_0;

	reset_control_bulk_assert(res->num_resets, res->resets);
	clk_bulk_disable_unprepare(res->num_clks, res->clks);
}

static int qcom_pcie_init_2_4_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_4_0 *res = &pcie->res.v2_4_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	ret = reset_control_bulk_assert(res->num_resets, res->resets);
	if (ret < 0) {
		dev_err(dev, "cannot assert resets\n");
		return ret;
	}

	usleep_range(10000, 12000);

	ret = reset_control_bulk_deassert(res->num_resets, res->resets);
	if (ret < 0) {
		dev_err(dev, "cannot deassert resets\n");
		return ret;
	}

	usleep_range(10000, 12000);

	ret = clk_bulk_prepare_enable(res->num_clks, res->clks);
	if (ret) {
		reset_control_bulk_assert(res->num_resets, res->resets);
		return ret;
	}

	return 0;
}

static int qcom_pcie_get_resources_2_3_3(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_3_3 *res = &pcie->res.v2_3_3;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	res->num_clks = devm_clk_bulk_get_all(dev, &res->clks);
	if (res->num_clks < 0) {
		dev_err(dev, "Failed to get clocks\n");
		return res->num_clks;
	}

	res->rst[0].id = "axi_m";
	res->rst[1].id = "axi_s";
	res->rst[2].id = "pipe";
	res->rst[3].id = "axi_m_sticky";
	res->rst[4].id = "sticky";
	res->rst[5].id = "ahb";
	res->rst[6].id = "sleep";

	ret = devm_reset_control_bulk_get_exclusive(dev, ARRAY_SIZE(res->rst), res->rst);
	if (ret < 0)
		return ret;

	return 0;
}

static void qcom_pcie_deinit_2_3_3(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_3_3 *res = &pcie->res.v2_3_3;

	clk_bulk_disable_unprepare(res->num_clks, res->clks);
}

static int qcom_pcie_init_2_3_3(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_3_3 *res = &pcie->res.v2_3_3;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	ret = reset_control_bulk_assert(ARRAY_SIZE(res->rst), res->rst);
	if (ret < 0) {
		dev_err(dev, "cannot assert resets\n");
		return ret;
	}

	usleep_range(2000, 2500);

	ret = reset_control_bulk_deassert(ARRAY_SIZE(res->rst), res->rst);
	if (ret < 0) {
		dev_err(dev, "cannot deassert resets\n");
		return ret;
	}

	/*
	 * Don't have a way to see if the reset has completed.
	 * Wait for some time.
	 */
	usleep_range(2000, 2500);

	ret = clk_bulk_prepare_enable(res->num_clks, res->clks);
	if (ret) {
		dev_err(dev, "cannot prepare/enable clocks\n");
		goto err_assert_resets;
	}

	return 0;

err_assert_resets:
	/*
	 * Not checking for failure, will anyway return
	 * the original failure in 'ret'.
	 */
	reset_control_bulk_assert(ARRAY_SIZE(res->rst), res->rst);

	return ret;
}

static int qcom_pcie_post_init_2_3_3(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;
	u16 offset = dw_pcie_find_capability(pci, PCI_CAP_ID_EXP);
	u32 val;

	val = readl(pcie->parf + PARF_PHY_CTRL);
	val &= ~PHY_TEST_PWR_DOWN;
	writel(val, pcie->parf + PARF_PHY_CTRL);

	qcom_pcie_configure_dbi_atu_base(pcie);

	writel(MST_WAKEUP_EN | SLV_WAKEUP_EN | MSTR_ACLK_CGC_DIS
		| SLV_ACLK_CGC_DIS | CORE_CLK_CGC_DIS |
		AUX_PWR_DET | L23_CLK_RMV_DIS | L1_CLK_RMV_DIS,
		pcie->parf + PARF_SYS_CTRL);
	writel(0, pcie->parf + PARF_Q2A_FLUSH);

	writel(PCI_COMMAND_MASTER, pci->dbi_base + PCI_COMMAND);

	dw_pcie_dbi_ro_wr_en(pci);

	writel(PCIE_CAP_SLOT_VAL, pci->dbi_base + offset + PCI_EXP_SLTCAP);

	val = readl(pci->dbi_base + offset + PCI_EXP_LNKCAP);
	val &= ~PCI_EXP_LNKCAP_ASPMS;
	writel(val, pci->dbi_base + offset + PCI_EXP_LNKCAP);

	writel(PCI_EXP_DEVCTL2_COMP_TMOUT_DIS, pci->dbi_base + offset +
		PCI_EXP_DEVCTL2);

	dw_pcie_dbi_ro_wr_dis(pci);

	return 0;
}

static int qcom_pcie_get_resources_2_7_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_7_0 *res = &pcie->res.v2_7_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	int ret;

	res->rst = devm_reset_control_array_get_exclusive(dev);
	if (IS_ERR(res->rst))
		return PTR_ERR(res->rst);

	res->supplies[0].supply = "vdda";
	res->supplies[1].supply = "vddpe-3v3";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(res->supplies),
				      res->supplies);
	if (ret)
		return ret;

	res->num_clks = devm_clk_bulk_get_all(dev, &res->clks);
	if (res->num_clks < 0) {
		dev_err(dev, "Failed to get clocks\n");
		return res->num_clks;
	}

	return 0;
}

static int qcom_pcie_init_2_7_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_7_0 *res = &pcie->res.v2_7_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	u32 val;
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(res->supplies), res->supplies);
	if (ret < 0) {
		dev_err(dev, "cannot enable regulators\n");
		return ret;
	}

	ret = clk_bulk_prepare_enable(res->num_clks, res->clks);
	if (ret < 0)
		goto err_disable_regulators;

	ret = reset_control_assert(res->rst);
	if (ret) {
		dev_err(dev, "reset assert failed (%d)\n", ret);
		goto err_disable_clocks;
	}

	usleep_range(1000, 1500);

	ret = reset_control_deassert(res->rst);
	if (ret) {
		dev_err(dev, "reset deassert failed (%d)\n", ret);
		goto err_disable_clocks;
	}

	/* Wait for reset to complete, required on SM8450 */
	usleep_range(1000, 1500);

	/* configure PCIe to RC mode */
	writel(DEVICE_TYPE_RC, pcie->parf + PARF_DEVICE_TYPE);

	/* enable PCIe clocks and resets */
	val = readl(pcie->parf + PARF_PHY_CTRL);
	val &= ~PHY_TEST_PWR_DOWN;
	writel(val, pcie->parf + PARF_PHY_CTRL);

	qcom_pcie_configure_dbi_atu_base(pcie);

	/* MAC PHY_POWERDOWN MUX DISABLE  */
	val = readl(pcie->parf + PARF_SYS_CTRL);
	val &= ~MAC_PHY_POWERDOWN_IN_P2_D_MUX_EN;
	writel(val, pcie->parf + PARF_SYS_CTRL);

	val = readl(pcie->parf + PARF_MHI_CLOCK_RESET_CTRL);
	val |= BYPASS;
	writel(val, pcie->parf + PARF_MHI_CLOCK_RESET_CTRL);

	/* Enable L1 and L1SS */
	val = readl(pcie->parf + PARF_PM_CTRL);
	val &= ~REQ_NOT_ENTR_L1;
	writel(val, pcie->parf + PARF_PM_CTRL);

	pci->l1ss_support = true;

	val = readl(pcie->parf + PARF_AXI_MSTR_WR_ADDR_HALT_V2);
	val |= EN;
	writel(val, pcie->parf + PARF_AXI_MSTR_WR_ADDR_HALT_V2);

	return 0;
err_disable_clocks:
	clk_bulk_disable_unprepare(res->num_clks, res->clks);
err_disable_regulators:
	regulator_bulk_disable(ARRAY_SIZE(res->supplies), res->supplies);

	return ret;
}

static int qcom_pcie_post_init_2_7_0(struct qcom_pcie *pcie)
{
	const struct qcom_pcie_cfg *pcie_cfg = pcie->cfg;

	if (pcie_cfg->override_no_snoop)
		writel(WR_NO_SNOOP_OVERRIDE_EN | RD_NO_SNOOP_OVERRIDE_EN,
				pcie->parf + PARF_NO_SNOOP_OVERRIDE);

	qcom_pcie_set_slot_nccs(pcie->pci);

	return 0;
}

static int qcom_pcie_enable_aspm(struct pci_dev *pdev, void *userdata)
{
	/*
	 * Downstream devices need to be in D0 state before enabling PCI PM
	 * substates.
	 */
	pci_set_power_state_locked(pdev, PCI_D0);
	pci_enable_link_state_locked(pdev, PCIE_LINK_STATE_ALL);

	return 0;
}

static void qcom_pcie_host_post_init_2_7_0(struct qcom_pcie *pcie)
{
	struct dw_pcie_rp *pp = &pcie->pci->pp;

	pci_walk_bus(pp->bridge->bus, qcom_pcie_enable_aspm, NULL);
}

static void qcom_pcie_deinit_2_7_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_7_0 *res = &pcie->res.v2_7_0;

	clk_bulk_disable_unprepare(res->num_clks, res->clks);

	regulator_bulk_disable(ARRAY_SIZE(res->supplies), res->supplies);
}

static int qcom_pcie_config_sid_1_9_0(struct qcom_pcie *pcie)
{
	/* iommu map structure */
	struct {
		u32 bdf;
		u32 phandle;
		u32 smmu_sid;
		u32 smmu_sid_len;
	} *map;
	void __iomem *bdf_to_sid_base = pcie->parf + PARF_BDF_TO_SID_TABLE_N;
	struct device *dev = pcie->pci->dev;
	u8 qcom_pcie_crc8_table[CRC8_TABLE_SIZE];
	int i, nr_map, size = 0;
	u32 smmu_sid_base;
	u32 val;

	of_get_property(dev->of_node, "iommu-map", &size);
	if (!size)
		return 0;

	/* Enable BDF to SID translation by disabling bypass mode (default) */
	val = readl(pcie->parf + PARF_BDF_TO_SID_CFG);
	val &= ~BDF_TO_SID_BYPASS;
	writel(val, pcie->parf + PARF_BDF_TO_SID_CFG);

	map = kzalloc(size, GFP_KERNEL);
	if (!map)
		return -ENOMEM;

	of_property_read_u32_array(dev->of_node, "iommu-map", (u32 *)map,
				   size / sizeof(u32));

	nr_map = size / (sizeof(*map));

	crc8_populate_msb(qcom_pcie_crc8_table, QCOM_PCIE_CRC8_POLYNOMIAL);

	/* Registers need to be zero out first */
	memset_io(bdf_to_sid_base, 0, CRC8_TABLE_SIZE * sizeof(u32));

	/* Extract the SMMU SID base from the first entry of iommu-map */
	smmu_sid_base = map[0].smmu_sid;

	/* Look for an available entry to hold the mapping */
	for (i = 0; i < nr_map; i++) {
		__be16 bdf_be = cpu_to_be16(map[i].bdf);
		u32 val;
		u8 hash;

		hash = crc8(qcom_pcie_crc8_table, (u8 *)&bdf_be, sizeof(bdf_be), 0);

		val = readl(bdf_to_sid_base + hash * sizeof(u32));

		/* If the register is already populated, look for next available entry */
		while (val) {
			u8 current_hash = hash++;
			u8 next_mask = 0xff;

			/* If NEXT field is NULL then update it with next hash */
			if (!(val & next_mask)) {
				val |= (u32)hash;
				writel(val, bdf_to_sid_base + current_hash * sizeof(u32));
			}

			val = readl(bdf_to_sid_base + hash * sizeof(u32));
		}

		/* BDF [31:16] | SID [15:8] | NEXT [7:0] */
		val = map[i].bdf << 16 | (map[i].smmu_sid - smmu_sid_base) << 8 | 0;
		writel(val, bdf_to_sid_base + hash * sizeof(u32));
	}

	kfree(map);

	return 0;
}

static int qcom_pcie_get_resources_2_9_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_9_0 *res = &pcie->res.v2_9_0;
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;

	res->num_clks = devm_clk_bulk_get_all(dev, &res->clks);
	if (res->num_clks < 0) {
		dev_err(dev, "Failed to get clocks\n");
		return res->num_clks;
	}

	res->rst = devm_reset_control_array_get_exclusive(dev);
	if (IS_ERR(res->rst))
		return PTR_ERR(res->rst);

	return 0;
}

static void qcom_pcie_deinit_2_9_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_9_0 *res = &pcie->res.v2_9_0;

	clk_bulk_disable_unprepare(res->num_clks, res->clks);
}

static int qcom_pcie_init_2_9_0(struct qcom_pcie *pcie)
{
	struct qcom_pcie_resources_2_9_0 *res = &pcie->res.v2_9_0;
	struct device *dev = pcie->pci->dev;
	int ret;

	ret = reset_control_assert(res->rst);
	if (ret) {
		dev_err(dev, "reset assert failed (%d)\n", ret);
		return ret;
	}

	/*
	 * Delay periods before and after reset deassert are working values
	 * from downstream Codeaurora kernel
	 */
	usleep_range(2000, 2500);

	ret = reset_control_deassert(res->rst);
	if (ret) {
		dev_err(dev, "reset deassert failed (%d)\n", ret);
		return ret;
	}

	usleep_range(2000, 2500);

	return clk_bulk_prepare_enable(res->num_clks, res->clks);
}

static int qcom_pcie_post_init_2_9_0(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;
	u16 offset = dw_pcie_find_capability(pci, PCI_CAP_ID_EXP);
	u32 val;
	int i;

	val = readl(pcie->parf + PARF_PHY_CTRL);
	val &= ~PHY_TEST_PWR_DOWN;
	writel(val, pcie->parf + PARF_PHY_CTRL);

	qcom_pcie_configure_dbi_atu_base(pcie);

	writel(DEVICE_TYPE_RC, pcie->parf + PARF_DEVICE_TYPE);
	writel(BYPASS | MSTR_AXI_CLK_EN | AHB_CLK_EN,
		pcie->parf + PARF_MHI_CLOCK_RESET_CTRL);
	writel(GEN3_RELATED_OFF_RXEQ_RGRDLESS_RXTS |
		GEN3_RELATED_OFF_GEN3_ZRXDC_NONCOMPL,
		pci->dbi_base + GEN3_RELATED_OFF);

	writel(MST_WAKEUP_EN | SLV_WAKEUP_EN | MSTR_ACLK_CGC_DIS |
		SLV_ACLK_CGC_DIS | CORE_CLK_CGC_DIS |
		AUX_PWR_DET | L23_CLK_RMV_DIS | L1_CLK_RMV_DIS,
		pcie->parf + PARF_SYS_CTRL);

	writel(0, pcie->parf + PARF_Q2A_FLUSH);

	dw_pcie_dbi_ro_wr_en(pci);

	writel(PCIE_CAP_SLOT_VAL, pci->dbi_base + offset + PCI_EXP_SLTCAP);

	val = readl(pci->dbi_base + offset + PCI_EXP_LNKCAP);
	val &= ~PCI_EXP_LNKCAP_ASPMS;
	writel(val, pci->dbi_base + offset + PCI_EXP_LNKCAP);

	writel(PCI_EXP_DEVCTL2_COMP_TMOUT_DIS, pci->dbi_base + offset +
			PCI_EXP_DEVCTL2);

	dw_pcie_dbi_ro_wr_dis(pci);

	for (i = 0; i < 256; i++)
		writel(0, pcie->parf + PARF_BDF_TO_SID_TABLE_N + (4 * i));

	return 0;
}

static bool qcom_pcie_link_up(struct dw_pcie *pci)
{
	u16 offset = dw_pcie_find_capability(pci, PCI_CAP_ID_EXP);
	u16 val = readw(pci->dbi_base + offset + PCI_EXP_LNKSTA);

	return val & PCI_EXP_LNKSTA_DLLLA;
}

static void qcom_pcie_phy_power_off(struct qcom_pcie *pcie)
{
	struct qcom_pcie_port *port;

	list_for_each_entry(port, &pcie->ports, list)
		phy_power_off(port->phy);
}

static int qcom_pcie_phy_power_on(struct qcom_pcie *pcie)
{
	struct qcom_pcie_port *port;
	int ret;

	list_for_each_entry(port, &pcie->ports, list) {
		ret = phy_set_mode_ext(port->phy, PHY_MODE_PCIE, PHY_MODE_PCIE_RC);
		if (ret)
			return ret;

		ret = phy_power_on(port->phy);
		if (ret) {
			qcom_pcie_phy_power_off(pcie);
			return ret;
		}
	}

	return 0;
}

static int qcom_pcie_host_init(struct dw_pcie_rp *pp)
{
	struct dw_pcie *pci = to_dw_pcie_from_pp(pp);
	struct qcom_pcie *pcie = to_qcom_pcie(pci);
	u16 offset;
	int ret;

	qcom_ep_reset_assert(pcie);

	ret = pcie->cfg->ops->init(pcie);
	if (ret)
		return ret;

	if (pp->ecam_enabled) {
		/*
		 * Override ELBI when ECAM is enabled, as when ECAM is enabled,
		 * ELBI moves under the 'config' space.
		 */
		offset = FIELD_GET(SLV_DBI_ELBI_ADDR_BASE, readl(pcie->parf + PARF_SLV_DBI_ELBI));
		pci->elbi_base = pci->dbi_base + offset;

		qcom_pci_config_ecam(pp);
	}

	ret = qcom_pcie_phy_power_on(pcie);
	if (ret)
		goto err_deinit;

	if (pcie->cfg->ops->post_init) {
		ret = pcie->cfg->ops->post_init(pcie);
		if (ret)
			goto err_disable_phy;
	}

	qcom_pcie_clear_aspm_l0s(pcie->pci);

	qcom_ep_reset_deassert(pcie);

	if (pcie->cfg->ops->config_sid) {
		ret = pcie->cfg->ops->config_sid(pcie);
		if (ret)
			goto err_assert_reset;
	}

	return 0;

err_assert_reset:
	qcom_ep_reset_assert(pcie);
err_disable_phy:
	qcom_pcie_phy_power_off(pcie);
err_deinit:
	pcie->cfg->ops->deinit(pcie);

	return ret;
}

static void qcom_pcie_host_deinit(struct dw_pcie_rp *pp)
{
	struct dw_pcie *pci = to_dw_pcie_from_pp(pp);
	struct qcom_pcie *pcie = to_qcom_pcie(pci);

	qcom_ep_reset_assert(pcie);
	qcom_pcie_phy_power_off(pcie);
	pcie->cfg->ops->deinit(pcie);
}

static void qcom_pcie_host_post_init(struct dw_pcie_rp *pp)
{
	struct dw_pcie *pci = to_dw_pcie_from_pp(pp);
	struct qcom_pcie *pcie = to_qcom_pcie(pci);

	if (pcie->cfg->ops->host_post_init)
		pcie->cfg->ops->host_post_init(pcie);
}

static const struct dw_pcie_host_ops qcom_pcie_dw_ops = {
	.init		= qcom_pcie_host_init,
	.deinit		= qcom_pcie_host_deinit,
	.post_init	= qcom_pcie_host_post_init,
};

/* Qcom IP rev.: 2.1.0	Synopsys IP rev.: 4.01a */
static const struct qcom_pcie_ops ops_2_1_0 = {
	.get_resources = qcom_pcie_get_resources_2_1_0,
	.init = qcom_pcie_init_2_1_0,
	.post_init = qcom_pcie_post_init_2_1_0,
	.deinit = qcom_pcie_deinit_2_1_0,
	.ltssm_enable = qcom_pcie_2_1_0_ltssm_enable,
};

/* Qcom IP rev.: 1.0.0	Synopsys IP rev.: 4.11a */
static const struct qcom_pcie_ops ops_1_0_0 = {
	.get_resources = qcom_pcie_get_resources_1_0_0,
	.init = qcom_pcie_init_1_0_0,
	.post_init = qcom_pcie_post_init_1_0_0,
	.deinit = qcom_pcie_deinit_1_0_0,
	.ltssm_enable = qcom_pcie_2_1_0_ltssm_enable,
};

/* Qcom IP rev.: 2.3.2	Synopsys IP rev.: 4.21a */
static const struct qcom_pcie_ops ops_2_3_2 = {
	.get_resources = qcom_pcie_get_resources_2_3_2,
	.init = qcom_pcie_init_2_3_2,
	.post_init = qcom_pcie_post_init_2_3_2,
	.deinit = qcom_pcie_deinit_2_3_2,
	.ltssm_enable = qcom_pcie_2_3_2_ltssm_enable,
};

/* Qcom IP rev.: 2.4.0	Synopsys IP rev.: 4.20a */
static const struct qcom_pcie_ops ops_2_4_0 = {
	.get_resources = qcom_pcie_get_resources_2_4_0,
	.init = qcom_pcie_init_2_4_0,
	.post_init = qcom_pcie_post_init_2_3_2,
	.deinit = qcom_pcie_deinit_2_4_0,
	.ltssm_enable = qcom_pcie_2_3_2_ltssm_enable,
};

/* Qcom IP rev.: 2.3.3	Synopsys IP rev.: 4.30a */
static const struct qcom_pcie_ops ops_2_3_3 = {
	.get_resources = qcom_pcie_get_resources_2_3_3,
	.init = qcom_pcie_init_2_3_3,
	.post_init = qcom_pcie_post_init_2_3_3,
	.deinit = qcom_pcie_deinit_2_3_3,
	.ltssm_enable = qcom_pcie_2_3_2_ltssm_enable,
};

/* Qcom IP rev.: 2.7.0	Synopsys IP rev.: 4.30a */
static const struct qcom_pcie_ops ops_2_7_0 = {
	.get_resources = qcom_pcie_get_resources_2_7_0,
	.init = qcom_pcie_init_2_7_0,
	.post_init = qcom_pcie_post_init_2_7_0,
	.deinit = qcom_pcie_deinit_2_7_0,
	.ltssm_enable = qcom_pcie_2_3_2_ltssm_enable,
};

/* Qcom IP rev.: 1.9.0 */
static const struct qcom_pcie_ops ops_1_9_0 = {
	.get_resources = qcom_pcie_get_resources_2_7_0,
	.init = qcom_pcie_init_2_7_0,
	.post_init = qcom_pcie_post_init_2_7_0,
	.host_post_init = qcom_pcie_host_post_init_2_7_0,
	.deinit = qcom_pcie_deinit_2_7_0,
	.ltssm_enable = qcom_pcie_2_3_2_ltssm_enable,
	.config_sid = qcom_pcie_config_sid_1_9_0,
};

/* Qcom IP rev.: 1.21.0  Synopsys IP rev.: 5.60a */
static const struct qcom_pcie_ops ops_1_21_0 = {
	.get_resources = qcom_pcie_get_resources_2_7_0,
	.init = qcom_pcie_init_2_7_0,
	.post_init = qcom_pcie_post_init_2_7_0,
	.host_post_init = qcom_pcie_host_post_init_2_7_0,
	.deinit = qcom_pcie_deinit_2_7_0,
	.ltssm_enable = qcom_pcie_2_3_2_ltssm_enable,
};

/* Qcom IP rev.: 2.9.0  Synopsys IP rev.: 5.00a */
static const struct qcom_pcie_ops ops_2_9_0 = {
	.get_resources = qcom_pcie_get_resources_2_9_0,
	.init = qcom_pcie_init_2_9_0,
	.post_init = qcom_pcie_post_init_2_9_0,
	.deinit = qcom_pcie_deinit_2_9_0,
	.ltssm_enable = qcom_pcie_2_3_2_ltssm_enable,
};

static const struct qcom_pcie_cfg cfg_1_0_0 = {
	.ops = &ops_1_0_0,
};

static const struct qcom_pcie_cfg cfg_1_9_0 = {
	.ops = &ops_1_9_0,
};

static const struct qcom_pcie_cfg cfg_1_34_0 = {
	.ops = &ops_1_9_0,
	.override_no_snoop = true,
};

static const struct qcom_pcie_cfg cfg_2_1_0 = {
	.ops = &ops_2_1_0,
};

static const struct qcom_pcie_cfg cfg_2_3_2 = {
	.ops = &ops_2_3_2,
	.no_l0s = true,
};

static const struct qcom_pcie_cfg cfg_2_3_3 = {
	.ops = &ops_2_3_3,
};

static const struct qcom_pcie_cfg cfg_2_4_0 = {
	.ops = &ops_2_4_0,
};

static const struct qcom_pcie_cfg cfg_2_7_0 = {
	.ops = &ops_2_7_0,
};

static const struct qcom_pcie_cfg cfg_2_9_0 = {
	.ops = &ops_2_9_0,
};

static const struct qcom_pcie_cfg cfg_sc8280xp = {
	.ops = &ops_1_21_0,
	.no_l0s = true,
};

static const struct qcom_pcie_cfg cfg_fw_managed = {
	.firmware_managed = true,
};

static const struct dw_pcie_ops dw_pcie_ops = {
	.link_up = qcom_pcie_link_up,
	.start_link = qcom_pcie_start_link,
};

static int qcom_pcie_icc_init(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;
	int ret;

	pcie->icc_mem = devm_of_icc_get(pci->dev, "pcie-mem");
	if (IS_ERR(pcie->icc_mem))
		return PTR_ERR(pcie->icc_mem);

	pcie->icc_cpu = devm_of_icc_get(pci->dev, "cpu-pcie");
	if (IS_ERR(pcie->icc_cpu))
		return PTR_ERR(pcie->icc_cpu);
	/*
	 * Some Qualcomm platforms require interconnect bandwidth constraints
	 * to be set before enabling interconnect clocks.
	 *
	 * Set an initial peak bandwidth corresponding to single-lane Gen 1
	 * for the pcie-mem path.
	 */
	ret = icc_set_bw(pcie->icc_mem, 0, QCOM_PCIE_LINK_SPEED_TO_BW(1));
	if (ret) {
		dev_err(pci->dev, "Failed to set bandwidth for PCIe-MEM interconnect path: %d\n",
			ret);
		return ret;
	}

	/*
	 * Since the CPU-PCIe path is only used for activities like register
	 * access of the host controller and endpoint Config/BAR space access,
	 * HW team has recommended to use a minimal bandwidth of 1KBps just to
	 * keep the path active.
	 */
	ret = icc_set_bw(pcie->icc_cpu, 0, kBps_to_icc(1));
	if (ret) {
		dev_err(pci->dev, "Failed to set bandwidth for CPU-PCIe interconnect path: %d\n",
			ret);
		icc_set_bw(pcie->icc_mem, 0, 0);
		return ret;
	}

	return 0;
}

static void qcom_pcie_icc_opp_update(struct qcom_pcie *pcie)
{
	u32 offset, status, width, speed;
	struct dw_pcie *pci = pcie->pci;
	unsigned long freq_kbps;
	struct dev_pm_opp *opp;
	int ret, freq_mbps;

	offset = dw_pcie_find_capability(pci, PCI_CAP_ID_EXP);
	status = readw(pci->dbi_base + offset + PCI_EXP_LNKSTA);

	/* Only update constraints if link is up. */
	if (!(status & PCI_EXP_LNKSTA_DLLLA))
		return;

	speed = FIELD_GET(PCI_EXP_LNKSTA_CLS, status);
	width = FIELD_GET(PCI_EXP_LNKSTA_NLW, status);

	if (pcie->icc_mem) {
		ret = icc_set_bw(pcie->icc_mem, 0,
				 width * QCOM_PCIE_LINK_SPEED_TO_BW(speed));
		if (ret) {
			dev_err(pci->dev, "Failed to set bandwidth for PCIe-MEM interconnect path: %d\n",
				ret);
		}
	} else if (pcie->use_pm_opp) {
		freq_mbps = pcie_dev_speed_mbps(pcie_link_speed[speed]);
		if (freq_mbps < 0)
			return;

		freq_kbps = freq_mbps * KILO;
		opp = dev_pm_opp_find_freq_exact(pci->dev, freq_kbps * width,
						 true);
		if (!IS_ERR(opp)) {
			ret = dev_pm_opp_set_opp(pci->dev, opp);
			if (ret)
				dev_err(pci->dev, "Failed to set OPP for freq (%lu): %d\n",
					freq_kbps * width, ret);
			dev_pm_opp_put(opp);
		}
	}
}

static int qcom_pcie_link_transition_count(struct seq_file *s, void *data)
{
	struct qcom_pcie *pcie = (struct qcom_pcie *)dev_get_drvdata(s->private);

	seq_printf(s, "L0s transition count: %u\n",
		   readl_relaxed(pcie->mhi + PARF_DEBUG_CNT_PM_LINKST_IN_L0S));

	seq_printf(s, "L1 transition count: %u\n",
		   readl_relaxed(pcie->mhi + PARF_DEBUG_CNT_PM_LINKST_IN_L1));

	seq_printf(s, "L1.1 transition count: %u\n",
		   readl_relaxed(pcie->mhi + PARF_DEBUG_CNT_AUX_CLK_IN_L1SUB_L1));

	seq_printf(s, "L1.2 transition count: %u\n",
		   readl_relaxed(pcie->mhi + PARF_DEBUG_CNT_AUX_CLK_IN_L1SUB_L2));

	seq_printf(s, "L2 transition count: %u\n",
		   readl_relaxed(pcie->mhi + PARF_DEBUG_CNT_PM_LINKST_IN_L2));

	return 0;
}

static void qcom_pcie_init_debugfs(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;
	struct device *dev = pci->dev;
	char *name;

	name = devm_kasprintf(dev, GFP_KERNEL, "%pOFP", dev->of_node);
	if (!name)
		return;

	pcie->debugfs = debugfs_create_dir(name, NULL);
	debugfs_create_devm_seqfile(dev, "link_transition_count", pcie->debugfs,
				    qcom_pcie_link_transition_count);
}

static void qcom_pci_free_msi(void *ptr)
{
	struct dw_pcie_rp *pp = (struct dw_pcie_rp *)ptr;

	if (pp && pp->has_msi_ctrl)
		dw_pcie_free_msi(pp);
}

static int qcom_pcie_ecam_host_init(struct pci_config_window *cfg)
{
	struct device *dev = cfg->parent;
	struct dw_pcie_rp *pp;
	struct dw_pcie *pci;
	int ret;

	pci = devm_kzalloc(dev, sizeof(*pci), GFP_KERNEL);
	if (!pci)
		return -ENOMEM;

	pci->dev = dev;
	pp = &pci->pp;
	pci->dbi_base = cfg->win;
	pp->num_vectors = MSI_DEF_NUM_VECTORS;

	ret = dw_pcie_msi_host_init(pp);
	if (ret)
		return ret;

	pp->has_msi_ctrl = true;
	dw_pcie_msi_init(pp);

	return devm_add_action_or_reset(dev, qcom_pci_free_msi, pp);
}

static const struct pci_ecam_ops pci_qcom_ecam_ops = {
	.init		= qcom_pcie_ecam_host_init,
	.pci_ops	= {
		.map_bus	= pci_ecam_map_bus,
		.read		= pci_generic_config_read,
		.write		= pci_generic_config_write,
	}
};

static int qcom_pcie_parse_port(struct qcom_pcie *pcie, struct device_node *node)
{
	struct device *dev = pcie->pci->dev;
	struct qcom_pcie_port *port;
	struct gpio_desc *reset;
	struct phy *phy;
	int ret;

	reset = devm_fwnode_gpiod_get(dev, of_fwnode_handle(node),
				      "reset", GPIOD_OUT_HIGH, "PERST#");
	if (IS_ERR(reset))
		return PTR_ERR(reset);

	phy = devm_of_phy_get(dev, node, NULL);
	if (IS_ERR(phy))
		return PTR_ERR(phy);

	port = devm_kzalloc(dev, sizeof(*port), GFP_KERNEL);
	if (!port)
		return -ENOMEM;

	ret = phy_init(phy);
	if (ret)
		return ret;

	port->reset = reset;
	port->phy = phy;
	INIT_LIST_HEAD(&port->list);
	list_add_tail(&port->list, &pcie->ports);

	return 0;
}

static int qcom_pcie_parse_ports(struct qcom_pcie *pcie)
{
	struct device *dev = pcie->pci->dev;
	struct qcom_pcie_port *port, *tmp;
	int ret = -ENOENT;

	for_each_available_child_of_node_scoped(dev->of_node, of_port) {
		if (!of_node_is_type(of_port, "pci"))
			continue;
		ret = qcom_pcie_parse_port(pcie, of_port);
		if (ret)
			goto err_port_del;
	}

	return ret;

err_port_del:
	list_for_each_entry_safe(port, tmp, &pcie->ports, list) {
		phy_exit(port->phy);
		list_del(&port->list);
	}

	return ret;
}

static int qcom_pcie_parse_legacy_binding(struct qcom_pcie *pcie)
{
	struct device *dev = pcie->pci->dev;
	struct qcom_pcie_port *port;
	struct gpio_desc *reset;
	struct phy *phy;
	int ret;

	phy = devm_phy_optional_get(dev, "pciephy");
	if (IS_ERR(phy))
		return PTR_ERR(phy);

	reset = devm_gpiod_get_optional(dev, "perst", GPIOD_OUT_HIGH);
	if (IS_ERR(reset))
		return PTR_ERR(reset);

	ret = phy_init(phy);
	if (ret)
		return ret;

	port = devm_kzalloc(dev, sizeof(*port), GFP_KERNEL);
	if (!port)
		return -ENOMEM;

	port->reset = reset;
	port->phy = phy;
	INIT_LIST_HEAD(&port->list);
	list_add_tail(&port->list, &pcie->ports);

	return 0;
}

static int qcom_pcie_probe(struct platform_device *pdev)
{
	const struct qcom_pcie_cfg *pcie_cfg;
	unsigned long max_freq = ULONG_MAX;
	struct qcom_pcie_port *port, *tmp;
	struct device *dev = &pdev->dev;
	struct dev_pm_opp *opp;
	struct qcom_pcie *pcie;
	struct dw_pcie_rp *pp;
	struct resource *res;
	struct dw_pcie *pci;
	int ret;

	pcie_cfg = of_device_get_match_data(dev);
	if (!pcie_cfg) {
		dev_err(dev, "No platform data\n");
		return -ENODATA;
	}

	if (!pcie_cfg->firmware_managed && !pcie_cfg->ops) {
		dev_err(dev, "No platform ops\n");
		return -ENODATA;
	}

	pm_runtime_enable(dev);
	ret = pm_runtime_get_sync(dev);
	if (ret < 0)
		goto err_pm_runtime_put;

	if (pcie_cfg->firmware_managed) {
		struct pci_host_bridge *bridge;
		struct pci_config_window *cfg;

		bridge = devm_pci_alloc_host_bridge(dev, 0);
		if (!bridge) {
			ret = -ENOMEM;
			goto err_pm_runtime_put;
		}

		/* Parse and map our ECAM configuration space area */
		cfg = pci_host_common_ecam_create(dev, bridge,
				&pci_qcom_ecam_ops);
		if (IS_ERR(cfg)) {
			ret = PTR_ERR(cfg);
			goto err_pm_runtime_put;
		}

		bridge->sysdata = cfg;
		bridge->ops = (struct pci_ops *)&pci_qcom_ecam_ops.pci_ops;
		bridge->msi_domain = true;

		ret = pci_host_probe(bridge);
		if (ret)
			goto err_pm_runtime_put;

		return 0;
	}

	pcie = devm_kzalloc(dev, sizeof(*pcie), GFP_KERNEL);
	if (!pcie) {
		ret = -ENOMEM;
		goto err_pm_runtime_put;
	}

	pci = devm_kzalloc(dev, sizeof(*pci), GFP_KERNEL);
	if (!pci) {
		ret = -ENOMEM;
		goto err_pm_runtime_put;
	}

	INIT_LIST_HEAD(&pcie->ports);

	pci->dev = dev;
	pci->ops = &dw_pcie_ops;
	pp = &pci->pp;

	pcie->pci = pci;

	pcie->cfg = pcie_cfg;

	pcie->parf = devm_platform_ioremap_resource_byname(pdev, "parf");
	if (IS_ERR(pcie->parf)) {
		ret = PTR_ERR(pcie->parf);
		goto err_pm_runtime_put;
	}

	/* MHI region is optional */
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mhi");
	if (res) {
		pcie->mhi = devm_ioremap_resource(dev, res);
		if (IS_ERR(pcie->mhi)) {
			ret = PTR_ERR(pcie->mhi);
			goto err_pm_runtime_put;
		}
	}

	/* OPP table is optional */
	ret = devm_pm_opp_of_add_table(dev);
	if (ret && ret != -ENODEV) {
		dev_err_probe(dev, ret, "Failed to add OPP table\n");
		goto err_pm_runtime_put;
	}

	/*
	 * Before the PCIe link is initialized, vote for highest OPP in the OPP
	 * table, so that we are voting for maximum voltage corner for the
	 * link to come up in maximum supported speed. At the end of the
	 * probe(), OPP will be updated using qcom_pcie_icc_opp_update().
	 */
	if (!ret) {
		opp = dev_pm_opp_find_freq_floor(dev, &max_freq);
		if (IS_ERR(opp)) {
			ret = PTR_ERR(opp);
			dev_err_probe(pci->dev, ret,
				      "Unable to find max freq OPP\n");
			goto err_pm_runtime_put;
		} else {
			ret = dev_pm_opp_set_opp(dev, opp);
		}

		dev_pm_opp_put(opp);
		if (ret) {
			dev_err_probe(pci->dev, ret,
				      "Failed to set OPP for freq %lu\n",
				      max_freq);
			goto err_pm_runtime_put;
		}

		pcie->use_pm_opp = true;
	} else {
		/* Skip ICC init if OPP is supported as it is handled by OPP */
		ret = qcom_pcie_icc_init(pcie);
		if (ret)
			goto err_pm_runtime_put;
	}

	ret = pcie->cfg->ops->get_resources(pcie);
	if (ret)
		goto err_pm_runtime_put;

	pp->ops = &qcom_pcie_dw_ops;

	ret = qcom_pcie_parse_ports(pcie);
	if (ret) {
		if (ret != -ENOENT) {
			dev_err_probe(pci->dev, ret,
				      "Failed to parse Root Port: %d\n", ret);
			goto err_pm_runtime_put;
		}

		/*
		 * In the case of properties not populated in Root Port node,
		 * fallback to the legacy method of parsing the Host Bridge
		 * node. This is to maintain DT backwards compatibility.
		 */
		ret = qcom_pcie_parse_legacy_binding(pcie);
		if (ret)
			goto err_pm_runtime_put;
	}

	platform_set_drvdata(pdev, pcie);

	ret = dw_pcie_host_init(pp);
	if (ret) {
		dev_err(dev, "cannot initialize host\n");
		goto err_phy_exit;
	}

	qcom_pcie_icc_opp_update(pcie);

	if (of_property_read_bool(dev->of_node, "wakeup-source")) {
		pcie->wake_gpio = devm_gpiod_get_optional(dev, "wake", GPIOD_IN);
		if (!IS_ERR_OR_NULL(pcie->wake_gpio)) {
			int wake_irq = gpiod_to_irq(pcie->wake_gpio);

			if (wake_irq > 0) {
				irq_set_irq_type(wake_irq, IRQ_TYPE_EDGE_FALLING);
				ret = dev_pm_set_dedicated_wake_irq(dev, wake_irq);
				if (ret) {
					dev_warn(dev, "failed to set PCIe wake IRQ %d: %d\n",
						 wake_irq, ret);
				} else {
					device_init_wakeup(dev, true);
					if (of_machine_is_compatible("xiaomi,psyche") &&
					    !strcmp(dev_name(dev), "1c10000.pcie"))
						pcie->diag_wake_irq = wake_irq;
					dev_info(dev, "registered PCIe WAKE# IRQ %d (raw=%d)\n",
						 wake_irq,
						 gpiod_get_raw_value_cansleep(pcie->wake_gpio));
				}
			}
		}
	}

	if (pcie->mhi)
		qcom_pcie_init_debugfs(pcie);

	return 0;

err_phy_exit:
	list_for_each_entry_safe(port, tmp, &pcie->ports, list) {
		phy_exit(port->phy);
		list_del(&port->list);
	}
err_pm_runtime_put:
	pm_runtime_put(dev);
	pm_runtime_disable(dev);

	return ret;
}

static void psyche_pcie_wake_diag(struct qcom_pcie *pcie, bool resume)
{
	struct device *dev = pcie->pci->dev;
	int irq = pcie->diag_wake_irq;
	unsigned int count = 0;
	u16 link = 0xffff, ctl = 0xffff, pmcsr = 0xffff, vendor;
	struct pci_dev *rp, *ep;
	u32 l1ctl = ~0U;
	bool wifi, up;
	int wake = -1;

	if (pm_suspend_target_state != PM_SUSPEND_TO_IDLE ||
	    !of_machine_is_compatible("xiaomi,psyche"))
		return;

	wifi = !strcmp(dev_name(dev), "1c00000.pcie");
	if (!wifi && strcmp(dev_name(dev), "1c10000.pcie"))
		return;

	if (pcie->wake_gpio)
		wake = gpiod_get_raw_value(pcie->wake_gpio);
	if (irq > 0)
		count = kstat_irqs_usr(irq);
	if (!resume)
		pcie->diag_irq_count = count;

	/* Host deinit also removes DBI access. */
	up = !pcie->suspended && dw_pcie_link_up(pcie->pci);
	if (!up)
		goto report;

	rp = pci_get_slot(pcie->pci->pp.bridge->bus, PCI_DEVFN(0, 0));
	if (!rp)
		goto report;

	pcie_capability_read_word(rp, PCI_EXP_LNKCTL, &ctl);
	if (rp->l1ss)
		pci_read_config_dword(rp, rp->l1ss + PCI_L1SS_CTL1, &l1ctl);
	if (rp->subordinate && !pcie_capability_read_word(rp, PCI_EXP_LNKSTA, &link) &&
	    link != 0xffff && (link & PCI_EXP_LNKSTA_DLLLA) &&
	    !(link & PCI_EXP_LNKSTA_LT) && dw_pcie_link_up(pcie->pci)) {
		ep = pci_get_slot(rp->subordinate, PCI_DEVFN(0, 0));
		if (ep && !strcmp(pci_name(ep), wifi ? "0000:01:00.0" : "0002:01:00.0") &&
		    ep->vendor == PCI_VENDOR_ID_QCOM && ep->device == (wifi ? 0x1101 : 0x0306) &&
		    ep->pm_cap && !pci_read_config_word(ep, PCI_VENDOR_ID, &vendor) &&
		    vendor == ep->vendor)
			pci_read_config_word(ep, ep->pm_cap + PCI_PM_CTRL, &pmcsr);
		pci_dev_put(ep);
	}
	pci_dev_put(rp);

report:
	dev_info(dev, "%s_noirq ns=%llu link_up=%d suspended=%d WAKE#=%d irq=%d delta=%u first_wake=%u LNKSTA=%04x LNKCTL=%04x L1SS_CTL1=%08x PMCSR=%04x\n",
		 resume ? "resume" : "suspend", ktime_get_boottime_ns(), up, pcie->suspended,
		 wake, irq, count - pcie->diag_irq_count, resume ? pm_wakeup_irq() : 0,
		 link, ctl, l1ctl, pmcsr);
}

/*
 * Only the fixed, single-function Wi-Fi hierarchy may lose power.
 * Guard both config buses while PERST is asserted and DBI is offline.
 */
static int psyche_cfg_read(struct pci_bus *bus, unsigned int devfn, int where,
			   int size, u32 *val)
{
	*val = ~0U;
	return PCIBIOS_DEVICE_NOT_FOUND;
}

static int psyche_cfg_write(struct pci_bus *bus, unsigned int devfn, int where,
			    int size, u32 val)
{
	return PCIBIOS_DEVICE_NOT_FOUND;
}

static struct pci_ops psyche_offline_ops = {
	.read = psyche_cfg_read,
	.write = psyche_cfg_write,
};

/*
 * DWC bottom mask/unmask bypass pci_bus ops. Keep their software mask
 * updates, but defer the DBI writes until dw_pcie_msi_init() replays them.
 * The chained parent IRQs are disabled before changing the ops.
 */
static void psyche_wifi_write_dbi(struct dw_pcie *pci, void __iomem *base,
				  u32 reg, size_t size, u32 val)
{
	if (reg >= PCIE_MSI_INTR0_ENABLE &&
	    reg < PCIE_MSI_INTR0_ENABLE + MAX_MSI_CTRLS * MSI_REG_CTRL_BLOCK_SIZE)
		return;

	dw_pcie_write(base + reg, size, val);
}

static const struct dw_pcie_ops psyche_wifi_quiet_ops = {
	.link_up = qcom_pcie_link_up,
	.start_link = qcom_pcie_start_link,
	.write_dbi = psyche_wifi_write_dbi,
};

static void psyche_wifi_msi(struct dw_pcie_rp *pp, bool enable)
{
	unsigned int i;

	for (i = 0; i < pp->num_vectors / MAX_MSI_IRQS_PER_CTRL; i++) {
		if (pp->msi_irq[i] <= 0)
			continue;
		if (enable)
			enable_irq(pp->msi_irq[i]);
		else
			disable_irq(pp->msi_irq[i]);
	}
}

static void psyche_wifi_quiet(struct dw_pcie *pci, bool quiet)
{
	unsigned long flags;

	raw_spin_lock_irqsave(&pci->pp.lock, flags);
	pci->ops = quiet ? &psyche_wifi_quiet_ops : &dw_pcie_ops;
	raw_spin_unlock_irqrestore(&pci->pp.lock, flags);
}

static void psyche_wifi_unblock(struct qcom_pcie *pcie)
{
	struct dw_pcie_rp *pp = &pcie->pci->pp;

	pci_bus_set_ops(pp->bridge->bus, pcie->wifi_root_ops);
	pci_bus_set_ops(pcie->wifi_bus, pcie->wifi_child_ops);
	pcie->wifi_bus = NULL;
	psyche_wifi_msi(pp, true);
}

static int psyche_wifi_restore(struct qcom_pcie *pcie, bool restore_gdsc)
{
	struct dw_pcie *pci = pcie->pci;
	struct dw_pcie_rp *pp = &pci->pp;
	ktime_t start = ktime_get();
	u32 gdsc = 0;
	int ret = -EIO, attempt;

	if (restore_gdsc && IS_BUILTIN(CONFIG_PCIE_QCOM) && IS_BUILTIN(CONFIG_SM_GCC_8250)) {
		for (attempt = 0; attempt < 2; attempt++) {
			ret = psyche_pcie0_gdsc(false, &gdsc);
			if (!ret)
				break;
			dev_err(pci->dev, "Wi-Fi GDSC restore try=%d ret=%d gdsc=0x%08x\n",
				attempt + 1, ret, gdsc);
		}
		/* Leave both buses guarded and MSI disabled if power is unconfirmed. */
		if (ret)
			return ret;
	}

	for (attempt = 0; attempt < 2; attempt++) {
		ret = qcom_pcie_host_init(pp);
		if (!ret) {
			psyche_wifi_quiet(pci, false);
			ret = dw_pcie_setup_rc(pp);
			if (!ret)
				ret = dw_pcie_start_link(pci);
			if (!ret)
				ret = dw_pcie_wait_for_link(pci);
			if (!ret)
				break;

			/* Leave DBI powered on the last training failure. */
			if (attempt)
				break;
			psyche_wifi_quiet(pci, true);
			qcom_pcie_host_deinit(pp);
		}
		dev_warn(pci->dev, "wifi_l2_resume init/training error=%d try=%d\n",
			 ret, attempt + 1);
	}

	if (pci->ops == &psyche_wifi_quiet_ops) {
		/* No live DBI. Do not reopen config access to an unpowered RC. */
		dev_err(pci->dev, "wifi_l2_resume host unavailable: %d\n", ret);
		return ret;
	}

	pcie->suspended = false;
	psyche_wifi_unblock(pcie);

	/* PCI noirq restore owns BARs, MSI and paired L1SS state. */
	dev_info(pci->dev, "wifi_l2_resume link_up=%d ms=%lld ret=%d gdsc=0x%08x\n",
		 dw_pcie_link_up(pci), ktime_ms_delta(ktime_get(), start), ret, gdsc);
	return ret;
}

#ifdef CONFIG_PM_SLEEP
static bool psyche_wifi_ready(struct pci_dev *rp, struct pci_dev *ep)
{
	u16 pm, msi, link;
	u32 id;

	if (!rp || !ep || strcmp(pci_name(ep), "0000:01:00.0") ||
	    ep->vendor != PCI_VENDOR_ID_QCOM || ep->device != 0x1101 ||
	    !ep->dev.driver || strcmp(ep->dev.driver->name, "ath11k_pci") ||
	    !list_is_singular(&ep->bus->devices) ||
	    device_may_wakeup(&ep->dev) || !ep->pm_cap || !ep->msi_cap ||
	    !ep->dev.power.is_noirq_suspended || !rp->dev.power.is_noirq_suspended ||
	    !ep->state_saved || !rp->state_saved || ep->skip_bus_pm || rp->skip_bus_pm ||
	    dev_pm_skip_resume(&ep->dev) || dev_pm_skip_resume(&rp->dev))
		return false;

	return !pcie_capability_read_word(rp, PCI_EXP_LNKSTA, &link) &&
	       (link & PCI_EXP_LNKSTA_DLLLA) && !(link & PCI_EXP_LNKSTA_LT) &&
	       !pci_read_config_dword(ep, PCI_VENDOR_ID, &id) &&
	       id == ((u32)ep->device << 16 | ep->vendor) &&
	       !pci_read_config_word(ep, ep->pm_cap + PCI_PM_CTRL, &pm) &&
	       (pm & (PCI_PM_CTRL_STATE_MASK | PCI_PM_CTRL_PME_ENABLE)) == (__force u16)PCI_D3hot &&
	       !pci_read_config_word(ep, ep->msi_cap + PCI_MSI_FLAGS, &msi) &&
	       !(msi & PCI_MSI_FLAGS_ENABLE);
}

static int psyche_wifi_suspend(struct qcom_pcie *pcie)
{
	struct dw_pcie *pci = pcie->pci;
	struct dw_pcie_rp *pp = &pci->pp;
	struct pci_dev *rp, *ep;
	u32 val, status, gdsc = 0;
	int ret, err;

	if (pm_suspend_target_state != PM_SUSPEND_TO_IDLE ||
	    strcmp(dev_name(pci->dev), "1c00000.pcie") ||
	    !of_machine_is_compatible("xiaomi,psyche"))
		return 0;

	if (!pci->elbi_base || pp->ecam_enabled || !pp->has_msi_ctrl ||
	    IS_ENABLED(CONFIG_PCI_LOCKLESS_CONFIG) || pci->ops != &dw_pcie_ops) {
		dev_info(pci->dev, "wifi_l2_suspend skip: unsupported RC configuration\n");
		return 0;
	}

	rp = pci_get_slot(pp->bridge->bus, PCI_DEVFN(0, 0));
	ep = rp && rp->subordinate ? pci_get_slot(rp->subordinate, PCI_DEVFN(0, 0)) : NULL;
	if (!psyche_wifi_ready(rp, ep) ||
	    (readl(pcie->parf + PARF_PM_STTS) & PM_ENTER_L23) ||
	    (readl(pci->elbi_base + ELBI_SYS_CTRL) & ELBI_PME_TURN_OFF)) {
		dev_info(pci->dev, "wifi_l2_suspend skip: state/wake/MSI\n");
		pci_dev_put(ep);
		pci_dev_put(rp);
		return 0;
	}
	pcie->wifi_bus = ep->bus;
	pci_dev_put(ep);
	pci_dev_put(rp);

	psyche_wifi_msi(pp, false);
	pcie->wifi_child_ops = pci_bus_set_ops(pcie->wifi_bus, &psyche_offline_ops);
	pcie->wifi_root_ops = pci_bus_set_ops(pp->bridge->bus, &psyche_offline_ops);
	psyche_wifi_quiet(pci, true);

	/* Kona ELBI PME_Turn_Off and PARF PM_Enter_L23 acknowledgment. */
	val = readl(pci->elbi_base + ELBI_SYS_CTRL);
	writel(val | ELBI_PME_TURN_OFF, pci->elbi_base + ELBI_SYS_CTRL);
	ret = readl_poll_timeout(pcie->parf + PARF_PM_STTS, status,
				 status & PM_ENTER_L23, 10000, 100000);
	if (ret || status == ~0U) {
		dev_warn(pci->dev, "wifi_l2_suspend timeout status=%#x\n", status);
		writel(val, pci->elbi_base + ELBI_SYS_CTRL);
		/* A late acknowledgment can strand the link. Recover locally. */
		if (!dw_pcie_link_up(pci)) {
			qcom_pcie_host_deinit(pp);
			pcie->suspended = true;
			ret = psyche_wifi_restore(pcie, false);
			if (ret)
				return ret;
		} else {
			psyche_wifi_quiet(pci, false);
			dw_pcie_msi_init(pp);
			psyche_wifi_unblock(pcie);
		}
		if (!pcie->suspended)
			qcom_pcie_icc_opp_update(pcie);
		return -EBUSY;
	}

	qcom_pcie_host_deinit(pp);
	pcie->suspended = true;
	if (IS_BUILTIN(CONFIG_PCIE_QCOM) && IS_BUILTIN(CONFIG_SM_GCC_8250)) {
		ret = psyche_pcie0_gdsc(true, &gdsc);
		if (ret) {
			dev_err(pci->dev, "Wi-Fi GDSC collapse ret=%d gdsc=0x%08x\n",
				ret, gdsc);
			/* A failing suspend_noirq gets no matching resume_noirq. */
			err = psyche_wifi_restore(pcie, true);
			if (!pcie->suspended)
				qcom_pcie_icc_opp_update(pcie);
			return err ?: ret;
		}
	}
	dev_info(pci->dev, "wifi_l2_suspend ok status=%#x gdsc=0x%08x\n", status, gdsc);
	return 0;
}

#else
static int psyche_wifi_suspend(struct qcom_pcie *pcie)
{
	return 0;
}
#endif

#if IS_BUILTIN(CONFIG_RPMSG) && IS_BUILTIN(CONFIG_PHY_QCOM_QMP_PCIE) && defined(CONFIG_PM_SLEEP)
/* Private built-in interface. These are borrowed votes, not new consumers. */
int psyche_qmp_drv_clocks(struct phy *phy, struct clk_bulk_data *out);

#define PSYCHE_DRV_RC		2
#define PSYCHE_DRV_SUSPEND	0xc0000000
#define PSYCHE_DRV_RESUME	0xc0000001
#define PSYCHE_PARF_TIMER	0x180
#define PSYCHE_PARF_DEBUG	0x190
#define PSYCHE_PARF_DRV		0x2b0

static unsigned int psyche_drv_mode = 2;
module_param(psyche_drv_mode, uint, 0644);
MODULE_PARM_DESC(psyche_drv_mode, "PCIe2 DRV: 0 off, 1 handshake, 2 gate, 3 gate at Gen1");

struct psyche_drv_hdr {
	__le32 version;
	__le16 cmd, seq, reply, len;
	__le32 rc, reserved[2];
};

struct psyche_drv_req {
	struct psyche_drv_hdr hdr;
	__le32 op, rc, timeout_ms, reserved;
};

struct psyche_drv_ack {
	struct psyche_drv_hdr hdr;
	__le32 status;
};

static_assert(sizeof(struct psyche_drv_req) == 40);
static_assert(sizeof(struct psyche_drv_ack) == 28);

/* One fixed RC. PM serializes transactions. GLINK RX can run in hard IRQ. */
static DEFINE_MUTEX(drv_bind_lock);
static DEFINE_SPINLOCK(drv_rx_lock);
static DECLARE_COMPLETION(drv_done);
static struct {
	struct rpmsg_device *rpdev;
	unsigned int epoch, session;
	u16 next, expected;
	bool waiting, armed;
	int result;

	/* Only accessed by PCIe2 system PM, including suspend unwind. */
	bool active, gated, scaled;
	u16 speed, target;
	u32 timer, debug;
	struct clk_bulk_data clocks[10];
	struct pci_bus *bus;
	struct pci_ops *root_ops, *child_ops;
	u32 bw;
} drv2;

static int psyche_drv_rx(struct rpmsg_device *rpdev, void *data, int len,
			 void *priv, u32 src)
{
	struct psyche_drv_ack ack;
	unsigned long flags;
	bool match;
	u32 status;
	u16 reply;

	if (READ_ONCE(drv2.rpdev) != rpdev)
		return 0;

	while (len >= (int)sizeof(ack)) {
		memcpy(&ack, data, sizeof(ack));
		data += sizeof(ack);
		len -= sizeof(ack);
		reply = le16_to_cpu(ack.hdr.reply);
		status = le32_to_cpu(ack.status);
		spin_lock_irqsave(&drv_rx_lock, flags);
		match = drv2.rpdev == rpdev && drv2.waiting && reply == drv2.expected &&
			ack.hdr.version == cpu_to_le32(1) && ack.hdr.cmd == cpu_to_le16(10) &&
			ack.hdr.len == cpu_to_le16(4) && ack.hdr.rc == cpu_to_le32(PSYCHE_DRV_RC);
		if (match) {
			drv2.result = status ? -EREMOTEIO : 0;
			drv2.waiting = false;
			complete(&drv_done);
		}
		spin_unlock_irqrestore(&drv_rx_lock, flags);
		if (!match || status)
			dev_warn_ratelimited(&rpdev->dev,
					     "DRV v=%u cmd=%u seq=%u reply=%u len=%u rc=%u status=%#x\n",
					     le32_to_cpu(ack.hdr.version), le16_to_cpu(ack.hdr.cmd),
					     le16_to_cpu(ack.hdr.seq), reply,
					     le16_to_cpu(ack.hdr.len),
					     le32_to_cpu(ack.hdr.rc), status);
	}
	if (len)
		dev_warn_ratelimited(&rpdev->dev, "DRV trailing bytes=%d\n", len);
	return 0;
}

static int psyche_drv_probe(struct rpmsg_device *rpdev)
{
	const char *label;

	if (of_property_read_string(rpdev->dev.parent->of_node, "label", &label) ||
	    (strcmp(label, "lpass") && strcmp(label, "adsp")))
		return 0;

	mutex_lock(&drv_bind_lock);
	if (!drv2.rpdev) {
		spin_lock_irq(&drv_rx_lock);
		WRITE_ONCE(drv2.epoch, drv2.epoch + 1);
		WRITE_ONCE(drv2.rpdev, rpdev);
		spin_unlock_irq(&drv_rx_lock);
		dev_info(&rpdev->dev, "PCIe2 DRV bound on %s\n", label);
	}
	mutex_unlock(&drv_bind_lock);
	return 0;
}

static void psyche_drv_remove(struct rpmsg_device *rpdev)
{
	bool wake = false;

	mutex_lock(&drv_bind_lock);
	spin_lock_irq(&drv_rx_lock);
	if (drv2.rpdev == rpdev) {
		WRITE_ONCE(drv2.rpdev, NULL);
		WRITE_ONCE(drv2.epoch, drv2.epoch + 1);
		wake = drv2.armed;
		if (drv2.waiting) {
			drv2.waiting = false;
			drv2.result = -ENODEV;
			complete(&drv_done);
		}
	}
	spin_unlock_irq(&drv_rx_lock);
	mutex_unlock(&drv_bind_lock);
	if (wake)
		pm_system_wakeup();
}

static const struct rpmsg_device_id psyche_drv_ids[] = {
	{ .name = "pcie_drv" },
	{}
};

static struct rpmsg_driver psyche_drv_driver = {
	.drv.name = "psyche_pcie_drv",
	.id_table = psyche_drv_ids,
	.probe = psyche_drv_probe,
	.remove = psyche_drv_remove,
	.callback = psyche_drv_rx,
};

static int __init psyche_drv_init(void)
{
	if (!of_machine_is_compatible("xiaomi,psyche"))
		return 0;
	return register_rpmsg_driver(&psyche_drv_driver);
}
late_initcall(psyche_drv_init);

static int psyche_drv_send(struct device *dev, bool suspend)
{
	struct psyche_drv_req req = {
		.hdr.version = cpu_to_le32(1),
		.hdr.cmd = cpu_to_le16(12),
		.hdr.len = cpu_to_le16(16),
		.hdr.rc = cpu_to_le32(PSYCHE_DRV_RC),
		.op = cpu_to_le32(suspend ? PSYCHE_DRV_SUSPEND : PSYCHE_DRV_RESUME),
		.rc = cpu_to_le32(PSYCHE_DRV_RC),
		.timeout_ms = cpu_to_le32(suspend ? 100 : 0),
	};
	ktime_t start = ktime_get();
	int ret;

	/* Pin the endpoint through trysend only. Never block remove on an ACK. */
	mutex_lock(&drv_bind_lock);
	if (!drv2.rpdev || (!suspend && drv2.session != drv2.epoch)) {
		mutex_unlock(&drv_bind_lock);
		return -ENOTCONN;
	}
	spin_lock_irq(&drv_rx_lock);
	drv2.session = drv2.epoch;
	drv2.armed = true;
	drv2.expected = drv2.next++;
	if (drv2.next == U16_MAX)
		drv2.next = 0;
	req.hdr.seq = cpu_to_le16(drv2.expected);
	reinit_completion(&drv_done);
	drv2.waiting = true;
	drv2.result = -ETIMEDOUT;
	spin_unlock_irq(&drv_rx_lock);
	ret = rpmsg_trysend(drv2.rpdev->ept, &req, sizeof(req));
	mutex_unlock(&drv_bind_lock);
	if (!ret)
		wait_for_completion_timeout(&drv_done, msecs_to_jiffies(250));

	spin_lock_irq(&drv_rx_lock);
	if (!ret)
		ret = drv2.session == drv2.epoch ? drv2.result : -ENODEV;
	drv2.waiting = false;
	if ((!suspend && ret != -EBUSY && ret != -EAGAIN) ||
	    (suspend && ret && ret != -ETIMEDOUT))
		drv2.armed = false;
	spin_unlock_irq(&drv_rx_lock);
	dev_info(dev, "DRV %s seq=%u ret=%d us=%lld\n", suspend ? "suspend" : "resume",
		 le16_to_cpu(req.hdr.seq), ret, ktime_us_delta(ktime_get(), start));
	return ret;
}

static bool psyche_drv_l12(struct pci_dev *pdev)
{
	u32 ctl;

	return pdev->l1ss && !pci_read_config_dword(pdev, pdev->l1ss + PCI_L1SS_CTL1, &ctl) &&
	       ctl != U32_MAX && (ctl & PCI_L1SS_CTL1_ASPM_L1_2);
}

static bool psyche_drv_ready(struct qcom_pcie *pcie)
{
	struct pci_bus *root = pcie->pci->pp.bridge->bus;
	struct pci_dev *rp, *ep;
	struct device *mhi;
	bool ready = false;
	u16 pm, link;
	u32 speed, width;

	rp = pci_get_slot(root, PCI_DEVFN(0, 0));
	ep = rp && rp->subordinate ? pci_get_slot(rp->subordinate, PCI_DEVFN(0, 0)) : NULL;
	if (!ep || strcmp(pci_name(ep), "0002:01:00.0") ||
	    ep->vendor != PCI_VENDOR_ID_QCOM || ep->device != 0x0306 ||
	    !ep->pm_cap || !list_is_singular(&ep->bus->devices) ||
	    !rp->dev.power.is_noirq_suspended || !ep->dev.power.is_noirq_suspended ||
	    pcie_capability_read_word(rp, PCI_EXP_LNKSTA, &link) ||
	    !(link & PCI_EXP_LNKSTA_DLLLA) || (link & PCI_EXP_LNKSTA_LT) ||
	    pci_read_config_word(ep, ep->pm_cap + PCI_PM_CTRL, &pm) ||
	    (pm & PCI_PM_CTRL_STATE_MASK) || !psyche_drv_l12(rp) || !psyche_drv_l12(ep))
		goto out;

	speed = FIELD_GET(PCI_EXP_LNKSTA_CLS, link);
	width = FIELD_GET(PCI_EXP_LNKSTA_NLW, link);
	if (!speed || speed > 3 || !width || width > 2)
		goto out;
	mhi = device_find_child_by_name(&ep->dev, "mhi0");
	if (mhi && mhi->bus && !strcmp(mhi->bus->name, "mhi") &&
	    READ_ONCE(container_of(mhi, struct mhi_device, dev)->mhi_cntrl->dev_state) == MHI_STATE_M3) {
		drv2.bus = ep->bus;
		drv2.speed = speed;
		drv2.bw = width * QCOM_PCIE_LINK_SPEED_TO_BW(speed);
		ready = true;
	}
	put_device(mhi);
out:
	pci_dev_put(ep);
	pci_dev_put(rp);
	return ready;
}

static bool psyche_drv_get_clocks(struct qcom_pcie *pcie)
{
	static const char * const ids[] = {
		"aux", "cfg", "bus_master", "bus_slave", "slave_q2a", "pipe"
	};
	struct qcom_pcie_resources_2_7_0 *res = &pcie->res.v2_7_0;
	struct dw_pcie *pci = pcie->pci;
	struct qcom_pcie_port *port;
	int i, j;

	if (pcie->cfg != &cfg_1_9_0 || !list_is_singular(&pcie->ports) ||
	    pci->pp.ecam_enabled || !pci->pp.has_msi_ctrl ||
	    IS_ENABLED(CONFIG_PCI_LOCKLESS_CONFIG) || pci->ops != &dw_pcie_ops)
		return false;

	port = list_first_entry(&pcie->ports, struct qcom_pcie_port, list);
	if (psyche_qmp_drv_clocks(port->phy, drv2.clocks))
		return false;

	/* Both clients vote for CFG and PIPE. Balance both sets of references. */
	for (i = 0; i < ARRAY_SIZE(ids); i++) {
		for (j = 0; j < res->num_clks; j++)
			if (res->clks[j].id && !strcmp(res->clks[j].id, ids[i]))
				break;
		if (j == res->num_clks || !res->clks[j].clk)
			return false;
		drv2.clocks[4 + i] = res->clks[j];
	}
	/* Both PIPE votes must come up last and go away first. */
	for (i = 3; i < 8; i++)
		swap(drv2.clocks[i], drv2.clocks[i + 1]);
	return true;
}

static void psyche_drv_guard(struct dw_pcie *pci, bool block)
{
	struct dw_pcie_rp *pp = &pci->pp;
	struct pci_bus *root = pp->bridge->bus;

	/* Reuse the per-host DBI/MSI guards without entering the Wi-Fi L2 path. */
	if (block) {
		psyche_wifi_msi(pp, false);
		drv2.child_ops = pci_bus_set_ops(drv2.bus, &psyche_offline_ops);
		drv2.root_ops = pci_bus_set_ops(root, &psyche_offline_ops);
		psyche_wifi_quiet(pci, true);
	} else {
		psyche_wifi_quiet(pci, false);
		dw_pcie_msi_init(pp);
		pci_bus_set_ops(root, drv2.root_ops);
		pci_bus_set_ops(drv2.bus, drv2.child_ops);
		psyche_wifi_msi(pp, true);
	}
}

static int psyche_drv_reclaim(struct qcom_pcie *pcie)
{
	struct device *dev = pcie->pci->dev;
	void __iomem *reg = pcie->parf + PSYCHE_PARF_DRV;
	int ret, i;

	for (i = 0; i < 3; i++) {
		ret = psyche_drv_send(dev, false);
		if (ret != -EBUSY && ret != -EAGAIN)
			break;
		usleep_range(1000, 2000);
	}
	if (ret) {
		spin_lock_irq(&drv_rx_lock);
		drv2.armed = false;
		spin_unlock_irq(&drv_rx_lock);
		dev_err(dev, "DRV reclaim unconfirmed: %d, disabling handoff\n", ret);
		WRITE_ONCE(psyche_drv_mode, 0);
		return ret;
	}

	/* Kona clears these separately, flushing each posted write. */
	writel(readl(reg) & ~BIT(1), reg);
	readl(reg);
	writel(readl(reg) & ~BIT(3), reg);
	readl(reg);
	return 0;
}


/*
 * Optional Kona fast-suspend experiment. Keep the normal M3 path at
 * negotiated speed unless explicitly requested. Save the original target
 * separately from the negotiated speed, which may be lower.
 */
static int psyche_drv_speed(u16 speed)
{
	struct pci_dev *rp = drv2.bus->self;
	u16 link;
	int ret;

	if (pcie_capability_clear_and_set_word(rp, PCI_EXP_LNKCTL2, PCI_EXP_LNKCTL2_TLS,
					       speed))
		return -EIO;
	ret = pcie_retrain_link(rp, true);
	if (ret)
		return ret;
	if (pcie_capability_read_word(rp, PCI_EXP_LNKSTA, &link) ||
	    !(link & PCI_EXP_LNKSTA_DLLLA) || FIELD_GET(PCI_EXP_LNKSTA_CLS, link) != speed)
		return -EIO;
	return 0;
}

static int psyche_drv_unscale(struct qcom_pcie *pcie)
{
	void __iomem *parf = pcie->parf;
	int ret = 0;

	if (!drv2.scaled)
		return 0;
	drv2.scaled = false;
	if (drv2.speed != PCI_EXP_LNKCTL2_TLS_2_5GT) {
		ret = psyche_drv_speed(drv2.speed);
		if (pcie_capability_clear_and_set_word(drv2.bus->self, PCI_EXP_LNKCTL2,
						       PCI_EXP_LNKCTL2_TLS, drv2.target))
			ret = -EIO;
	}
	writel(drv2.timer, parf + PSYCHE_PARF_TIMER);
	writel(drv2.debug, parf + PSYCHE_PARF_DEBUG);
	readl(parf + PSYCHE_PARF_DEBUG);
	dev_info(pcie->pci->dev, "DRV restore Gen%u ret=%d\n", drv2.speed, ret);
	return ret;
}

static int psyche_drv_scale(struct qcom_pcie *pcie)
{
	void __iomem *parf = pcie->parf;
	u16 ctl;
	int ret = 0;

	if (pcie_capability_read_word(drv2.bus->self, PCI_EXP_LNKCTL2, &ctl))
		return -EIO;
	drv2.target = ctl & PCI_EXP_LNKCTL2_TLS;
	drv2.debug = readl(parf + PSYCHE_PARF_DEBUG);
	drv2.timer = readl(parf + PSYCHE_PARF_TIMER);
	if (drv2.debug == U32_MAX || drv2.timer == U32_MAX || !drv2.target)
		return -EIO;
	drv2.scaled = true;
	writel(drv2.debug & ~BIT(0), parf + PSYCHE_PARF_DEBUG);
	readl(parf + PSYCHE_PARF_DEBUG);
	writel(0, parf + PSYCHE_PARF_TIMER);
	readl(parf + PSYCHE_PARF_TIMER);
	if (drv2.speed != PCI_EXP_LNKCTL2_TLS_2_5GT)
		ret = psyche_drv_speed(PCI_EXP_LNKCTL2_TLS_2_5GT);
	dev_info(pcie->pci->dev, "DRV Gen%u to Gen1 ret=%d\n", drv2.speed, ret);
	return ret;
}

static bool psyche_drv_abort(struct qcom_pcie *pcie)
{
	return gpiod_get_raw_value(pcie->wake_gpio) != 1 || pm_wakeup_pending() ||
	       READ_ONCE(drv2.epoch) != drv2.session;
}

static int psyche_drv_suspend(struct qcom_pcie *pcie)
{
	unsigned int mode = READ_ONCE(psyche_drv_mode);
	struct device *dev = pcie->pci->dev;
	int ret;

	if (!mode || mode > 3 || pm_suspend_target_state != PM_SUSPEND_TO_IDLE ||
	    strcmp(dev_name(dev), "1c10000.pcie") || !of_machine_is_compatible("xiaomi,psyche"))
		return 0;

	if (!pcie->wake_gpio || gpiod_get_raw_value(pcie->wake_gpio) != 1 ||
	    pm_wakeup_pending() || !psyche_drv_ready(pcie) ||
	    (mode >= 2 && !psyche_drv_get_clocks(pcie))) {
		dev_info(dev, "DRV skip mode=%u check WAKE/D0/M3/L1.2/resources\n", mode);
		return 0;
	}

	if (!READ_ONCE(drv2.rpdev)) {
		dev_info(dev, "DRV unbound, retaining D0/M3\n");
		return 0;
	}
	if (mode == 3 && (psyche_drv_scale(pcie) || !dw_pcie_link_up(pcie->pci) ||
			  pm_wakeup_pending() ||
			  gpiod_get_raw_value(pcie->wake_gpio) != 1))
		goto unwind;

	ret = psyche_drv_send(dev, true);
	if (ret) {
		dev_warn(dev, "DRV fallback mode=%u ret=%d clocks on\n", mode, ret);
		/* A lost ACK does not mean the remote ignored the request. */
		if (ret == -ETIMEDOUT && psyche_drv_reclaim(pcie))
			goto unwind;
		if (psyche_drv_unscale(pcie)) {
			qcom_pcie_icc_opp_update(pcie);
			return -EBUSY;
		}
		return 0;
	}

	if (psyche_drv_abort(pcie))
		goto cancel;

	if (mode >= 2) {
		psyche_drv_guard(pcie->pci, true);
		ret = icc_set_bw(pcie->icc_mem, 0, 0);
		if (ret || psyche_drv_abort(pcie)) {
			icc_set_bw(pcie->icc_mem, 0, drv2.bw);
			psyche_drv_reclaim(pcie);
			psyche_drv_guard(pcie->pci, false);
			goto unwind;
		}
		/* Keep PHY power, resets, PERST, TBU and external reference intact. */
		clk_bulk_disable_unprepare(ARRAY_SIZE(drv2.clocks), drv2.clocks);
		drv2.gated = true;
	}
	drv2.active = true;
	dev_info(dev, "DRV handoff mode=%u gated=%d restore_bw=%u mem_path=%d cpu_path=%d\n",
		 mode, drv2.gated, drv2.bw, !!pcie->icc_mem, !!pcie->icc_cpu);
	return 0;

cancel:
	psyche_drv_reclaim(pcie);
unwind:
	psyche_drv_unscale(pcie);
	qcom_pcie_icc_opp_update(pcie);
	return -EBUSY;
}

static int psyche_drv_resume(struct qcom_pcie *pcie)
{
	struct device *dev = pcie->pci->dev;
	int i, ret, bw_ret = 0;

	if (strcmp(dev_name(dev), "1c10000.pcie") || !drv2.active)
		return 0;

	if (drv2.gated) {
		for (i = 0; i < 3; i++) {
			ret = clk_bulk_prepare_enable(ARRAY_SIZE(drv2.clocks), drv2.clocks);
			if (!ret)
				break;
			usleep_range(1000, 2000);
		}
		if (ret) {
			WRITE_ONCE(psyche_drv_mode, 0);
			dev_crit(dev, "DRV clock restore failed: %d, DBI blocked\n", ret);
			return ret;
		}
		bw_ret = icc_set_bw(pcie->icc_mem, 0, drv2.bw);
		if (bw_ret)
			dev_err(dev, "DRV bandwidth restore failed: %d\n", bw_ret);
	}
	ret = psyche_drv_reclaim(pcie);
	if (drv2.gated)
		psyche_drv_guard(pcie->pci, false);
	if (psyche_drv_unscale(pcie))
		ret = -EIO;
	drv2.gated = false;
	drv2.active = false;
	dev_info(dev, "DRV returned ret=%d link=%d\n", ret, dw_pcie_link_up(pcie->pci));
	return ret ?: bw_ret;
}
#else
static int psyche_drv_suspend(struct qcom_pcie *pcie)
{
	return 0;
}

static int psyche_drv_resume(struct qcom_pcie *pcie)
{
	return 0;
}
#endif

static int qcom_pcie_suspend_noirq(struct device *dev)
{
	struct qcom_pcie *pcie;
	int ret = 0;

	pcie = dev_get_drvdata(dev);
	if (!pcie)
		return 0;

	/* A previous failed host init must not lead to an unclocked DBI read. */
	if (pcie->wifi_bus || pcie->pci->ops == &psyche_wifi_quiet_ops)
		return -EIO;

	if (pcie->wake_gpio && gpiod_get_raw_value(pcie->wake_gpio) == 0) {
		dev_info(dev, "PCIe WAKE# asserted low during suspend_noirq, aborting\n");
		return -EBUSY;
	}

	/*
	 * Set minimum bandwidth required to keep data path functional during
	 * suspend.
	 */
	if (pcie->icc_mem) {
		ret = icc_set_bw(pcie->icc_mem, 0, kBps_to_icc(1));
		if (ret) {
			dev_err(dev,
				"Failed to set bandwidth for PCIe-MEM interconnect path: %d\n",
				ret);
			return ret;
		}
	}

	/*
	 * Turn OFF the resources only for controllers without active PCIe
	 * devices. For controllers with active devices, the resources are kept
	 * ON and the link is expected to be in L0/L1 (sub)states.
	 *
	 * Turning OFF the resources for controllers with active PCIe devices
	 * will trigger access violation during the end of the suspend cycle,
	 * as kernel tries to access the PCIe devices config space for masking
	 * MSIs.
	 *
	 * Also, it is not desirable to put the link into L2/L3 state as that
	 * implies VDD supply will be removed and the devices may go into
	 * powerdown state. This will affect the lifetime of the storage devices
	 * like NVMe.
	 */
	if (!dw_pcie_link_up(pcie->pci)) {
		qcom_pcie_host_deinit(&pcie->pci->pp);
		pcie->suspended = true;
	}
	psyche_pcie_wake_diag(pcie, false);
	if (!pcie->suspended) {
		ret = psyche_wifi_suspend(pcie);
		if (ret)
			return ret;
	}

	/*
	 * Only disable CPU-PCIe interconnect path if the suspend is non-S2RAM.
	 * Because on some platforms, DBI access can happen very late during the
	 * S2RAM and a non-active CPU-PCIe interconnect path may lead to NoC
	 * error.
	 */
	if (pm_suspend_target_state != PM_SUSPEND_MEM &&
	    pm_suspend_target_state != PM_SUSPEND_TO_IDLE) {
		ret = icc_disable(pcie->icc_cpu);
		if (ret)
			dev_err(dev, "Failed to disable CPU-PCIe interconnect path: %d\n", ret);

		if (pcie->use_pm_opp)
			dev_pm_opp_set_opp(pcie->pci->dev, NULL);
	}
	if (!ret && !pcie->suspended)
		ret = psyche_drv_suspend(pcie);
	return ret;
}

static int qcom_pcie_resume_noirq(struct device *dev)
{
	struct qcom_pcie *pcie;
	int ret;

	pcie = dev_get_drvdata(dev);
	if (!pcie)
		return 0;

	ret = psyche_drv_resume(pcie);
	if (ret) {
		if (pcie->pci->ops != &psyche_wifi_quiet_ops)
			qcom_pcie_icc_opp_update(pcie);
		return ret;
	}

	if (pm_suspend_target_state != PM_SUSPEND_MEM &&
	    pm_suspend_target_state != PM_SUSPEND_TO_IDLE) {
		ret = icc_enable(pcie->icc_cpu);
		if (ret) {
			dev_err(dev, "Failed to enable CPU-PCIe interconnect path: %d\n", ret);
			return ret;
		}
	}

	if (pcie->wifi_bus) {
		ret = psyche_wifi_restore(pcie, true);
		if (ret)
			return ret;
	} else if (pcie->suspended) {
		ret = qcom_pcie_host_init(&pcie->pci->pp);
		if (ret)
			return ret;

		pcie->suspended = false;
	}

	psyche_pcie_wake_diag(pcie, true);
	qcom_pcie_icc_opp_update(pcie);

	return 0;
}

static const struct of_device_id qcom_pcie_match[] = {
	{ .compatible = "qcom,pcie-apq8064", .data = &cfg_2_1_0 },
	{ .compatible = "qcom,pcie-apq8084", .data = &cfg_1_0_0 },
	{ .compatible = "qcom,pcie-ipq4019", .data = &cfg_2_4_0 },
	{ .compatible = "qcom,pcie-ipq5018", .data = &cfg_2_9_0 },
	{ .compatible = "qcom,pcie-ipq6018", .data = &cfg_2_9_0 },
	{ .compatible = "qcom,pcie-ipq8064", .data = &cfg_2_1_0 },
	{ .compatible = "qcom,pcie-ipq8064-v2", .data = &cfg_2_1_0 },
	{ .compatible = "qcom,pcie-ipq8074", .data = &cfg_2_3_3 },
	{ .compatible = "qcom,pcie-ipq8074-gen3", .data = &cfg_2_9_0 },
	{ .compatible = "qcom,pcie-ipq9574", .data = &cfg_2_9_0 },
	{ .compatible = "qcom,pcie-msm8996", .data = &cfg_2_3_2 },
	{ .compatible = "qcom,pcie-qcs404", .data = &cfg_2_4_0 },
	{ .compatible = "qcom,pcie-sa8255p", .data = &cfg_fw_managed },
	{ .compatible = "qcom,pcie-sa8540p", .data = &cfg_sc8280xp },
	{ .compatible = "qcom,pcie-sa8775p", .data = &cfg_1_34_0},
	{ .compatible = "qcom,pcie-sc7280", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sc8180x", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sc8280xp", .data = &cfg_sc8280xp },
	{ .compatible = "qcom,pcie-sdm845", .data = &cfg_2_7_0 },
	{ .compatible = "qcom,pcie-sdx55", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sm8150", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sm8250", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sm8350", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sm8450-pcie0", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sm8450-pcie1", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-sm8550", .data = &cfg_1_9_0 },
	{ .compatible = "qcom,pcie-x1e80100", .data = &cfg_sc8280xp },
	{ }
};

static void qcom_fixup_class(struct pci_dev *dev)
{
	dev->class = PCI_CLASS_BRIDGE_PCI_NORMAL;
}
DECLARE_PCI_FIXUP_EARLY(PCI_VENDOR_ID_QCOM, 0x0101, qcom_fixup_class);
DECLARE_PCI_FIXUP_EARLY(PCI_VENDOR_ID_QCOM, 0x0104, qcom_fixup_class);
DECLARE_PCI_FIXUP_EARLY(PCI_VENDOR_ID_QCOM, 0x0106, qcom_fixup_class);
DECLARE_PCI_FIXUP_EARLY(PCI_VENDOR_ID_QCOM, 0x0107, qcom_fixup_class);
DECLARE_PCI_FIXUP_EARLY(PCI_VENDOR_ID_QCOM, 0x0302, qcom_fixup_class);
DECLARE_PCI_FIXUP_EARLY(PCI_VENDOR_ID_QCOM, 0x1000, qcom_fixup_class);
DECLARE_PCI_FIXUP_EARLY(PCI_VENDOR_ID_QCOM, 0x1001, qcom_fixup_class);

static const struct dev_pm_ops qcom_pcie_pm_ops = {
	NOIRQ_SYSTEM_SLEEP_PM_OPS(qcom_pcie_suspend_noirq, qcom_pcie_resume_noirq)
};

static struct platform_driver qcom_pcie_driver = {
	.probe = qcom_pcie_probe,
	.driver = {
		.name = "qcom-pcie",
		.suppress_bind_attrs = true,
		.of_match_table = qcom_pcie_match,
		.pm = &qcom_pcie_pm_ops,
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
	},
};
builtin_platform_driver(qcom_pcie_driver);
