// SPDX-License-Identifier: GPL-2.0-only
#ifndef PSYCHE_QSEECOM_ACK_H
#define PSYCHE_QSEECOM_ACK_H

#include <linux/dma-buf.h>
#include <linux/dma-map-ops.h>
#include <linux/firmware/qcom/qcom_tzmem.h>
#include <linux/iosys-map.h>
#include <linux/scatterlist.h>
#include <asm/cacheflush.h>
#include "../qcom_scm.h"

bool psyche_qseecom_ion_is_ready(void);

#define SCM_SVC_INFO 0x06
#define SCM_SVC_ES 0x10
#define SCM_SVC_MDTP 0x12
#define SCM_SVC_TZSCHEDULER 0xfc
#define SCM_SIP_FNID(svc, cmd) (0x02000000 | SCM_SMC_FNID(svc, cmd))
#define SCM_ARGS QCOM_SCM_ARGS
#define SCM_VAL QCOM_SCM_VAL
#define SCM_RO QCOM_SCM_RO
#define SCM_RW QCOM_SCM_RW
#define SCM_BUFVAL QCOM_SCM_BUFVAL

struct scm_desc {
	u32 arginfo;
	u64 args[MAX_QCOM_SCM_ARGS];
	u64 ret[MAX_QCOM_SCM_RETS];
};

struct qtee_shm {
	phys_addr_t paddr;
	void *vaddr;
	size_t size;
};

static inline int scm_call2(u32 id, struct scm_desc *desc)
{
	return psyche_qseecom_scm_call(id, desc->arginfo, desc->args, desc->ret, true);
}

static inline int scm_call2_noretry(u32 id, struct scm_desc *desc)
{
	return psyche_qseecom_scm_call(id, desc->arginfo, desc->args, desc->ret, false);
}

static inline int qtee_shmbridge_allocate_shm(size_t size, struct qtee_shm *shm)
{
	struct qcom_tzmem_pool *pool = qcom_scm_get_tzmem_pool();

	if (!pool)
		return -EPROBE_DEFER;
	shm->vaddr = qcom_tzmem_alloc(pool, size, GFP_KERNEL);
	if (!shm->vaddr)
		return -ENOMEM;
	shm->paddr = qcom_tzmem_to_phys(shm->vaddr);
	shm->size = size;
	return 0;
}

static inline void qtee_shmbridge_free_shm(struct qtee_shm *shm)
{
	if (!shm->vaddr)
		return;
	memzero_explicit(shm->vaddr, shm->size);
	qcom_tzmem_free(shm->vaddr);
	*shm = (struct qtee_shm){};
}

static inline int psyche_qseecom_unsupported_bus_vote(u32 client, unsigned int mode)
{
	return -EOPNOTSUPP;
}

static inline void psyche_qseecom_flush(const void *start, const void *end)
{
	dcache_clean_inval_poc((unsigned long)start, (unsigned long)end);
}

static inline int psyche_qseecom_check_pool(struct dma_buf *buffer, struct sg_table *sgt)
{
	if (strcmp(buffer->exp_name, "qseecom_region") &&
	    strcmp(buffer->exp_name, "qseecom_ta_region"))
		return -EOPNOTSUPP;
	if (!sgt->sgl || sgt->orig_nents != 1 || sgt->nents != 1 ||
	    sgt->sgl->length != buffer->size)
		return -EINVAL;
	return 0;
}

static inline void *psyche_qseecom_vmap(struct dma_buf *buffer)
{
	struct iosys_map map;
	int ret;

	ret = dma_buf_vmap_unlocked(buffer, &map);
	if (ret)
		return ERR_PTR(ret);
	if (map.is_iomem) {
		dma_buf_vunmap_unlocked(buffer, &map);
		return ERR_PTR(-EOPNOTSUPP);
	}
	return map.vaddr;
}

static inline void psyche_qseecom_vunmap(struct dma_buf *buffer, void *vaddr)
{
	struct iosys_map map = IOSYS_MAP_INIT_VADDR(vaddr);

	dma_buf_vunmap_unlocked(buffer, &map);
}

#endif
