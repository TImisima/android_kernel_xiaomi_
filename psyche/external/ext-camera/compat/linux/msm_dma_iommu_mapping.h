#ifndef _CAM_COMPAT_MSM_DMA_IOMMU_H
#define _CAM_COMPAT_MSM_DMA_IOMMU_H
#include <linux/dma-buf.h>
static inline int msm_dma_unmap_all_for_dev(struct device *dev) { return 0; }
#endif
