// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/interconnect.h>
#include <linux/delay.h>
#include "compat/linux/msm-bus.h"

#define MAX_CAM_BUS_CLIENTS 16

static DEFINE_MUTEX(cam_bus_lock);
static struct msm_bus_scale_pdata *cam_bus_clients[MAX_CAM_BUS_CLIENTS];

struct msm_bus_scale_pdata *msm_bus_pdata_from_node(
	struct platform_device *pdev, struct device_node *np)
{
	struct msm_bus_scale_pdata *pdata;
	const char *name = NULL;
	u32 num_cases = 0, num_paths = 0;
	u32 *vec = NULL;
	int nvals = 0, i, j, idx = 0;

	if (!pdev || !np)
		return NULL;

	of_property_read_string(np, "qcom,msm-bus,name", &name);
	of_property_read_u32(np, "qcom,msm-bus,num-cases", &num_cases);
	of_property_read_u32(np, "qcom,msm-bus,num-paths", &num_paths);

	if (!num_cases || !num_paths) {
		dev_warn(&pdev->dev, "cam_bus_compat: %pOF missing num-cases/num-paths\n", np);
		return NULL;
	}

	pdata = devm_kzalloc(&pdev->dev, sizeof(*pdata), GFP_KERNEL);
	if (!pdata)
		return NULL;

	pdata->name = name ? name : np->name;
	pdata->num_usecases = num_cases;
	pdata->is_dyn = of_property_read_bool(np, "qcom,msm-bus-vector-dyn-vote");
	pdata->usecase = devm_kcalloc(&pdev->dev, num_cases,
				      sizeof(*pdata->usecase), GFP_KERNEL);
	if (!pdata->usecase)
		return NULL;

	nvals = of_property_count_u32_elems(np, "qcom,msm-bus,vectors-KBps");
	if (nvals > 0) {
		vec = kcalloc(nvals, sizeof(u32), GFP_KERNEL);
		if (vec && of_property_read_u32_array(np, "qcom,msm-bus,vectors-KBps", vec, nvals)) {
			kfree(vec);
			vec = NULL;
		}
	}

	for (i = 0; i < (int)num_cases; i++) {
		pdata->usecase[i].num_paths = num_paths;
		pdata->usecase[i].vectors = devm_kcalloc(&pdev->dev, num_paths,
							 sizeof(struct msm_bus_vectors),
							 GFP_KERNEL);
		if (!pdata->usecase[i].vectors) {
			kfree(vec);
			return NULL;
		}
		for (j = 0; j < (int)num_paths; j++) {
			if (vec && idx + 3 < nvals) {
				pdata->usecase[i].vectors[j].src = vec[idx++];
				pdata->usecase[i].vectors[j].dst = vec[idx++];
				pdata->usecase[i].vectors[j].ab = vec[idx++];
				pdata->usecase[i].vectors[j].ib = vec[idx++];
			}
		}
	}
	kfree(vec);

	/* Bind real Linux 6.18 interconnect path from parent cam_cpas DT node */
	pdata->icc_path = of_icc_get(&pdev->dev, pdata->name);
	if (IS_ERR(pdata->icc_path)) {
		dev_warn(&pdev->dev, "cam_bus_compat: no ICC path '%s' (%ld), running soft\n",
			 pdata->name, PTR_ERR(pdata->icc_path));
		pdata->icc_path = NULL;
	} else if (pdata->icc_path) {
		dev_info(&pdev->dev, "cam_bus_compat: bound ICC path '%s' (dyn=%d cases=%u)\n",
			 pdata->name, pdata->is_dyn, num_cases);
	}

	return pdata;
}

uint32_t msm_bus_scale_register_client(struct msm_bus_scale_pdata *pdata)
{
	int i;

	if (!pdata)
		return 0;

	mutex_lock(&cam_bus_lock);
	for (i = 0; i < MAX_CAM_BUS_CLIENTS; i++) {
		if (!cam_bus_clients[i]) {
			cam_bus_clients[i] = pdata;
			mutex_unlock(&cam_bus_lock);
			return (uint32_t)(i + 1);
		}
	}
	mutex_unlock(&cam_bus_lock);
	return 0;
}

void msm_bus_scale_unregister_client(uint32_t client)
{
	struct msm_bus_scale_pdata *pdata;

	if (!client || client > MAX_CAM_BUS_CLIENTS)
		return;

	mutex_lock(&cam_bus_lock);
	pdata = cam_bus_clients[client - 1];
	cam_bus_clients[client - 1] = NULL;
	mutex_unlock(&cam_bus_lock);

	if (pdata && pdata->icc_path) {
		icc_set_bw(pdata->icc_path, 0, 0);
		icc_put(pdata->icc_path);
		pdata->icc_path = NULL;
	}
}

static u32 cam_bw_to_kbps(u64 val, bool is_bytes)
{
	u64 kbps = is_bytes ? div_u64(val + 999, 1000) : val;
	if (kbps > U32_MAX)
		kbps = U32_MAX;
	return (u32)kbps;
}

int msm_bus_scale_client_update_request(uint32_t client, unsigned int idx)
{
	struct msm_bus_scale_pdata *pdata;
	u32 ab_kbps, ib_kbps;

	if (!client || client > MAX_CAM_BUS_CLIENTS)
		return -EINVAL;

	pdata = cam_bus_clients[client - 1];
	if (!pdata || idx >= (unsigned int)pdata->num_usecases)
		return -EINVAL;

	if (!pdata->icc_path || !pdata->usecase[idx].num_paths)
		return 0;

	ab_kbps = cam_bw_to_kbps(pdata->usecase[idx].vectors[0].ab, pdata->is_dyn);
	ib_kbps = cam_bw_to_kbps(pdata->usecase[idx].vectors[0].ib, pdata->is_dyn);

	return icc_set_bw(pdata->icc_path, ab_kbps, ib_kbps);
}

int msm_bus_scale_update_bw(uint32_t client, u64 ab, u64 ib)
{
	struct msm_bus_scale_pdata *pdata;

	if (!client || client > MAX_CAM_BUS_CLIENTS)
		return -EINVAL;

	pdata = cam_bus_clients[client - 1];
	if (!pdata || !pdata->icc_path)
		return 0;

	return icc_set_bw(pdata->icc_path, cam_bw_to_kbps(ab, true),
			  cam_bw_to_kbps(ib, true));
}
