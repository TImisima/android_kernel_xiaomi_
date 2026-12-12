#ifndef _CAM_COMPAT_MSM_BUS_H
#define _CAM_COMPAT_MSM_BUS_H

#include <linux/platform_device.h>
#include <linux/of.h>

struct msm_bus_vectors {
	int src;
	int dst;
	uint64_t ab;
	uint64_t ib;
};

struct msm_bus_paths {
	int num_paths;
	struct msm_bus_vectors *vectors;
};

struct icc_path;

struct msm_bus_scale_pdata {
	struct msm_bus_paths *usecase;
	int num_usecases;
	const char *name;
	unsigned int active_only;
	bool is_dyn;
	struct icc_path *icc_path;
};

struct msm_bus_scale_pdata *msm_bus_pdata_from_node(
	struct platform_device *pdev, struct device_node *np);
uint32_t msm_bus_scale_register_client(struct msm_bus_scale_pdata *pdata);
void msm_bus_scale_unregister_client(uint32_t client);
int msm_bus_scale_client_update_request(uint32_t client, unsigned int idx);
int msm_bus_scale_update_bw(uint32_t client, u64 ab, u64 ib);

#endif
