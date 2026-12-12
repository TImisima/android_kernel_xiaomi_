// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>

extern int cam_mod_init_cam_smmu_init_module(void);
extern void cam_mod_exit_cam_smmu_exit_module(void);
extern int cam_mod_init_cam_cpas_dev_init_module(void);
extern void cam_mod_exit_cam_cpas_dev_exit_module(void);
extern int cam_mod_init_cam_cdm_intf_init_module(void);
extern void cam_mod_exit_cam_cdm_intf_exit_module(void);
extern int cam_mod_init_cam_hw_cdm_init_module(void);
extern void cam_mod_exit_cam_hw_cdm_exit_module(void);
extern int cam_mod_init_cam_sync_init(void);
extern void cam_mod_exit_cam_sync_exit(void);
extern int cam_mod_init_cam_req_mgr_init(void);
extern void cam_mod_exit_cam_req_mgr_exit(void);
extern int cam_mod_init_cam_res_mgr_init(void);
extern void cam_mod_exit_cam_res_mgr_exit(void);
extern int cam_mod_init_cam_cci_init_module(void);
extern void cam_mod_exit_cam_cci_exit_module(void);
extern int cam_mod_init_cam_csiphy_init_module(void);
extern void cam_mod_exit_cam_csiphy_exit_module(void);
extern int cam_mod_init_cam_actuator_driver_init(void);
extern void cam_mod_exit_cam_actuator_driver_exit(void);
extern int cam_mod_init_cam_eeprom_driver_init(void);
extern void cam_mod_exit_cam_eeprom_driver_exit(void);
extern int cam_mod_init_cam_ois_driver_init(void);
extern void cam_mod_exit_cam_ois_driver_exit(void);
extern int cam_mod_init_cam_flash_init_module(void);
extern void cam_mod_exit_cam_flash_exit_module(void);
extern int cam_mod_init_cam_sensor_driver_init(void);
extern void cam_mod_exit_cam_sensor_driver_exit(void);
extern int cam_mod_init_cam_ife_csid17x_init_module(void);
extern void cam_mod_exit_cam_ife_csid17x_exit_module(void);
extern int cam_mod_init_cam_ife_csid_lite_init_module(void);
extern void cam_mod_exit_cam_ife_csid_lite_exit_module(void);
extern int cam_mod_init_cam_vfe_init_module(void);
extern void cam_mod_exit_cam_vfe_exit_module(void);
extern int cam_mod_init_cam_isp_dev_init_module(void);
extern void cam_mod_exit_cam_isp_dev_exit_module(void);
extern int cam_mod_init_cam_a5_init_module(void);
extern void cam_mod_exit_cam_a5_exit_module(void);
extern int cam_mod_init_cam_ipe_init_module(void);
extern void cam_mod_exit_cam_ipe_exit_module(void);
extern int cam_mod_init_cam_bps_init_module(void);
extern void cam_mod_exit_cam_bps_exit_module(void);
extern int cam_mod_init_cam_icp_init_module(void);
extern void cam_mod_exit_cam_icp_exit_module(void);
extern int cam_mod_init_cam_jpeg_enc_init_module(void);
extern void cam_mod_exit_cam_jpeg_enc_exit_module(void);
extern int cam_mod_init_cam_jpeg_dma_init_module(void);
extern void cam_mod_exit_cam_jpeg_dma_exit_module(void);
extern int cam_mod_init_cam_jpeg_dev_init_module(void);
extern void cam_mod_exit_cam_jpeg_dev_exit_module(void);
extern int cam_mod_init_cam_fd_hw_init_module(void);
extern void cam_mod_exit_cam_fd_hw_exit_module(void);
extern int cam_mod_init_cam_fd_dev_init_module(void);
extern void cam_mod_exit_cam_fd_dev_exit_module(void);
extern int cam_mod_init_cam_lrme_hw_init_module(void);
extern void cam_mod_exit_cam_lrme_hw_exit_module(void);
extern int cam_mod_init_cam_lrme_dev_init_module(void);
extern void cam_mod_exit_cam_lrme_dev_exit_module(void);
extern int cam_mod_init_cam_custom_csid_driver_init(void);
extern void cam_mod_exit_cam_custom_csid_driver_exit(void);
extern int cam_mod_init_cam_custom_dev_init_module(void);
extern void cam_mod_exit_cam_custom_dev_exit_module(void);
extern int cam_mod_init_cam_custom_hw_sub_module_init(void);
extern void cam_mod_exit_cam_custom_hw_sub_module_exit(void);

extern int cam_gdsc_bridge_init(void);
extern void cam_gdsc_bridge_exit(void);

struct cam_submod_entry {
    const char *name;
    int (*init_fn)(void);
    void (*exit_fn)(void);
    bool inited;
};

extern int cam_mod_init_cam_req_mgr_late_init(void);
extern int cam_mod_init_cam_cci_late_init(void);

static struct cam_submod_entry cam_submods[] = {
    { "cam_gdsc_bridge_init", cam_gdsc_bridge_init, cam_gdsc_bridge_exit, false },
    { "cam_req_mgr_init", cam_mod_init_cam_req_mgr_init, cam_mod_exit_cam_req_mgr_exit, false },
    { "cam_sync_init", cam_mod_init_cam_sync_init, cam_mod_exit_cam_sync_exit, false },
    { "cam_smmu_init_module", cam_mod_init_cam_smmu_init_module, cam_mod_exit_cam_smmu_exit_module, false },
    { "cam_cpas_dev_init_module", cam_mod_init_cam_cpas_dev_init_module, cam_mod_exit_cam_cpas_dev_exit_module, false },
    { "cam_cdm_intf_init_module", cam_mod_init_cam_cdm_intf_init_module, cam_mod_exit_cam_cdm_intf_exit_module, false },
    { "cam_hw_cdm_init_module", cam_mod_init_cam_hw_cdm_init_module, cam_mod_exit_cam_hw_cdm_exit_module, false },
    { "cam_ife_csid17x_init_module", cam_mod_init_cam_ife_csid17x_init_module, cam_mod_exit_cam_ife_csid17x_exit_module, false },
    { "cam_ife_csid_lite_init_module", cam_mod_init_cam_ife_csid_lite_init_module, cam_mod_exit_cam_ife_csid_lite_exit_module, false },
    { "cam_vfe_init_module", cam_mod_init_cam_vfe_init_module, cam_mod_exit_cam_vfe_exit_module, false },
    { "cam_isp_dev_init_module", cam_mod_init_cam_isp_dev_init_module, cam_mod_exit_cam_isp_dev_exit_module, false },
    { "cam_res_mgr_init", cam_mod_init_cam_res_mgr_init, cam_mod_exit_cam_res_mgr_exit, false },
    { "cam_cci_init_module", cam_mod_init_cam_cci_init_module, cam_mod_exit_cam_cci_exit_module, false },
    { "cam_csiphy_init_module", cam_mod_init_cam_csiphy_init_module, cam_mod_exit_cam_csiphy_exit_module, false },
    { "cam_actuator_driver_init", cam_mod_init_cam_actuator_driver_init, cam_mod_exit_cam_actuator_driver_exit, false },
    { "cam_sensor_driver_init", cam_mod_init_cam_sensor_driver_init, cam_mod_exit_cam_sensor_driver_exit, false },
    { "cam_eeprom_driver_init", cam_mod_init_cam_eeprom_driver_init, cam_mod_exit_cam_eeprom_driver_exit, false },
    { "cam_ois_driver_init", cam_mod_init_cam_ois_driver_init, cam_mod_exit_cam_ois_driver_exit, false },
    { "cam_flash_init_module", cam_mod_init_cam_flash_init_module, cam_mod_exit_cam_flash_exit_module, false },
    { "cam_a5_init_module", cam_mod_init_cam_a5_init_module, cam_mod_exit_cam_a5_exit_module, false },
    { "cam_ipe_init_module", cam_mod_init_cam_ipe_init_module, cam_mod_exit_cam_ipe_exit_module, false },
    { "cam_bps_init_module", cam_mod_init_cam_bps_init_module, cam_mod_exit_cam_bps_exit_module, false },
    { "cam_icp_init_module", cam_mod_init_cam_icp_init_module, cam_mod_exit_cam_icp_exit_module, false },
    { "cam_jpeg_enc_init_module", cam_mod_init_cam_jpeg_enc_init_module, cam_mod_exit_cam_jpeg_enc_exit_module, false },
    { "cam_jpeg_dma_init_module", cam_mod_init_cam_jpeg_dma_init_module, cam_mod_exit_cam_jpeg_dma_exit_module, false },
    { "cam_jpeg_dev_init_module", cam_mod_init_cam_jpeg_dev_init_module, cam_mod_exit_cam_jpeg_dev_exit_module, false },
    { "cam_fd_hw_init_module", cam_mod_init_cam_fd_hw_init_module, cam_mod_exit_cam_fd_hw_exit_module, false },
    { "cam_fd_dev_init_module", cam_mod_init_cam_fd_dev_init_module, cam_mod_exit_cam_fd_dev_exit_module, false },
    { "cam_lrme_hw_init_module", cam_mod_init_cam_lrme_hw_init_module, cam_mod_exit_cam_lrme_hw_exit_module, false },
    { "cam_lrme_dev_init_module", cam_mod_init_cam_lrme_dev_init_module, cam_mod_exit_cam_lrme_dev_exit_module, false },
    { "cam_custom_csid_driver_init", cam_mod_init_cam_custom_csid_driver_init, cam_mod_exit_cam_custom_csid_driver_exit, false },
    { "cam_custom_dev_init_module", cam_mod_init_cam_custom_dev_init_module, cam_mod_exit_cam_custom_dev_exit_module, false },
    { "cam_custom_hw_sub_module_init", cam_mod_init_cam_custom_hw_sub_module_init, cam_mod_exit_cam_custom_hw_sub_module_exit, false },
    { "cam_req_mgr_late_init", cam_mod_init_cam_req_mgr_late_init, NULL, false },
    { "cam_cci_late_init", cam_mod_init_cam_cci_late_init, NULL, false },
};

static int max_submod = 64;
module_param(max_submod, int, 0644);

static int next_submod_idx;

static int psyche_camera_run_to(int target)
{
    int i, rc;
    int limit = (target < (int)ARRAY_SIZE(cam_submods)) ? target : (int)ARRAY_SIZE(cam_submods);
    for (i = next_submod_idx; i < limit; i++) {
        pr_info("psyche-camera-618: [%d] -> %s\n", i, cam_submods[i].name);
        rc = cam_submods[i].init_fn();
        if (rc) {
            pr_warn("psyche-camera-618: [%d] %s returned %d (continuing)\n", i, cam_submods[i].name, rc);
        } else {
            cam_submods[i].inited = true;
            pr_info("psyche-camera-618: [%d] <- %s OK\n", i, cam_submods[i].name);
        }
        next_submod_idx = i + 1;
    }
    return 0;
}

static int advance_to_set(const char *val, const struct kernel_param *kp)
{
    int target = 0, rc;
    rc = kstrtoint(val, 0, &target);
    if (rc)
        return rc;
    return psyche_camera_run_to(target);
}

static int advance_to_get(char *buf, const struct kernel_param *kp)
{
    return sysfs_emit(buf, "%d\n", next_submod_idx);
}

static const struct kernel_param_ops advance_to_ops = {
    .set = advance_to_set,
    .get = advance_to_get,
};
module_param_cb(advance_to, &advance_to_ops, NULL, 0644);

static int __init psyche_camera_init(void)
{
    pr_info("psyche-camera-618: init up to %d/%zu Spectra camera sub-drivers\n",
            max_submod, ARRAY_SIZE(cam_submods));
    psyche_camera_run_to(max_submod);
    pr_info("psyche-camera-618: init phase complete (at %d/%zu)\n",
            next_submod_idx, ARRAY_SIZE(cam_submods));
    return 0;
}

static void __exit psyche_camera_exit(void)
{
    int i;
    for (i = (int)ARRAY_SIZE(cam_submods) - 1; i >= 0; i--) {
        if (cam_submods[i].inited && cam_submods[i].exit_fn)
            cam_submods[i].exit_fn();
    }
}

module_init(psyche_camera_init);
module_exit(psyche_camera_exit);
MODULE_DESCRIPTION("Xiaomi 12X (psyche) Qualcomm Spectra 480 Camera Driver for Linux 6.18");
MODULE_LICENSE("GPL v2");
MODULE_IMPORT_NS("DMA_BUF");
