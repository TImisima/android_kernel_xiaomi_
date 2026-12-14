/* SPDX-License-Identifier: GPL-2.0-only */
/* Used by the temporary Android v3 boot image. */

#include <linux/libfdt.h>
#include <linux/sizes.h>

static const u8 psyche_probe_dtb[SZ_256K] __initconst __aligned(8) = {
#include "psyche-probe-dtb.inc"
};

/* Unflattened device-tree properties keep pointers into this buffer. */
static u8 psyche_probe_tree[SZ_256K] __aligned(8);

static int __init psyche_copy_fdt_properties(const void *source, int source_node,
					   void *target, int target_node)
{
	int offset;

	fdt_for_each_property_offset(offset, source, source_node) {
		const char *name;
		const void *value;
		int size, error;

		value = fdt_getprop_by_offset(source, offset, &name, &size);
		if (!value)
			return size;
		error = fdt_setprop(target, target_node, name, value, size);
		if (error)
			return error;
	}

	return offset == -FDT_ERR_NOTFOUND ? 0 : offset;
}

static phys_addr_t __init psyche_prepare_probe_fdt(const void *firmware)
{
	void *tree = psyche_probe_tree;
	int chosen, placeholder, index, memory_nodes = 0;
	const fdt32_t *msm_id, *firmware_board, *embedded_board;
	int len, board_len;

	if (!firmware || fdt_node_check_compatible(firmware, 0, "qcom,kona"))
		return 0;
	/* Same SoC does not mean same board: never give alioth the psyche DT. */
	if (fdt_check_header(psyche_probe_dtb))
		return 0;
	firmware_board = fdt_getprop(firmware, 0, "qcom,board-id", &len);
	embedded_board = fdt_getprop(psyche_probe_dtb, 0, "qcom,board-id",
				     &board_len);
	if (!firmware_board || !embedded_board || len != 2 * sizeof(fdt32_t) ||
	    board_len != len || memcmp(firmware_board, embedded_board, len)) {
		pr_warn("Embedded probe DT: board-id mismatch or missing; keeping firmware DT\n");
		return 0;
	}
	msm_id = fdt_getprop(firmware, 0, "qcom,msm-id", &len);
	if (!msm_id || len < sizeof(*msm_id) || fdt32_to_cpu(*msm_id) != 0x164)
		return 0;
	if (fdt_address_cells(firmware, 0) != 2 || fdt_size_cells(firmware, 0) != 2)
		return 0;
	if (fdt_open_into(psyche_probe_dtb, tree, sizeof(psyche_probe_tree)))
		return 0;

	placeholder = fdt_path_offset(tree, "/memory@80000000");
	if (placeholder < 0 || fdt_del_node(tree, placeholder))
		return 0;
	fdt_for_each_subnode(index, firmware, 0) {
		const char *type = fdt_getprop(firmware, index, "device_type", &len);
		const char *name;
		int node;

		if (!type || len != sizeof("memory") || memcmp(type, "memory", len))
			continue;
		if (!fdt_getprop(firmware, index, "reg", &len) || len < 16 || len % 16)
			return 0;
		name = fdt_get_name(firmware, index, &len);
		if (!name)
			return 0;
		node = fdt_add_subnode(tree, 0, name);
		if (node < 0 || psyche_copy_fdt_properties(firmware, index, tree, node))
			return 0;
		memory_nodes++;
	}
	if (!memory_nodes)
		return 0;

	chosen = fdt_path_offset(firmware, "/chosen");
	if (chosen < 0)
		return 0;
	index = fdt_path_offset(tree, "/chosen");
	if (index == -FDT_ERR_NOTFOUND)
		index = fdt_add_subnode(tree, 0, "chosen");
	if (index < 0 || psyche_copy_fdt_properties(firmware, chosen, tree, index))
		return 0;

	for (index = 0; index < fdt_num_mem_rsv(firmware); index++) {
		u64 address, size;

		if (fdt_get_mem_rsv(firmware, index, &address, &size) ||
		    fdt_add_mem_rsv(tree, address, size))
			return 0;
	}
	if (fdt_pack(tree))
		return 0;

	return __pa_symbol(psyche_probe_tree);
}
