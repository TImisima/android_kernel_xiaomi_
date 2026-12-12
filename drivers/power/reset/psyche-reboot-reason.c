// SPDX-License-Identifier: GPL-2.0-only
/* Pass the downstream bootloader restart reason to Xiaomi psyche firmware. */

#include <linux/init.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/reboot.h>
#include <linux/string.h>

/* psyche 4.19 DT: msm-imem@146bf000, restart_reason@65c. */
#define PSYCHE_IMEM_RESTART_REASON 0x146bf65c
#define PSYCHE_REASON_BOOTLOADER 0x77665500

static void __iomem *psyche_restart_reason;

static int psyche_reboot_reason(struct sys_off_data *data)
{
	if (!data->cmd || strcmp(data->cmd, "bootloader"))
		return NOTIFY_DONE;

	writel(PSYCHE_REASON_BOOTLOADER, psyche_restart_reason);
	readl(psyche_restart_reason);
	pr_emerg("psyche-reboot: IMEM bootloader reason written\n");
	return NOTIFY_DONE;
}

static int __init psyche_reboot_reason_init(void)
{
	struct sys_off_handler *handler;
	struct device_node *node;
	struct resource res;
	phys_addr_t addr = PSYCHE_IMEM_RESTART_REASON;
	int ret;

	if (!of_machine_is_compatible("xiaomi,psyche"))
		return 0;

	node = of_find_compatible_node(NULL, NULL, "qcom,msm-imem-restart_reason");
	if (node) {
		ret = of_address_to_resource(node, 0, &res);
		of_node_put(node);
		if (ret || resource_size(&res) < sizeof(u32))
			return -EINVAL;
		addr = res.start;
	}

	psyche_restart_reason = ioremap(addr, sizeof(u32));
	if (!psyche_restart_reason)
		return -ENOMEM;

	handler = register_sys_off_handler(SYS_OFF_MODE_RESTART,
					   SYS_OFF_PRIO_HIGH,
					   psyche_reboot_reason, NULL);
	if (IS_ERR(handler)) {
		iounmap(psyche_restart_reason);
		return PTR_ERR(handler);
	}

	pr_info("psyche-reboot: IMEM bootloader hook armed at %pa\n", &addr);
	return 0;
}
late_initcall(psyche_reboot_reason_init);

MODULE_DESCRIPTION("IMEM bootloader restart reason for Xiaomi psyche");
MODULE_LICENSE("GPL");
