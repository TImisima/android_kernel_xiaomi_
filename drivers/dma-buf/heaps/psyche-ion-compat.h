#define COLOR17_PSYCHE_QSEECOM
// SPDX-License-Identifier: GPL-2.0-only
/* Psyche vendor ION allocation ABI backed by DMA-BUF heaps. */
#include <linux/file.h>
#include <linux/firmware/qcom/qcom_tzmem.h>
#include <linux/miscdevice.h>
#include <linux/sizes.h>
#include <linux/uaccess.h>

#if IS_ENABLED(CONFIG_QCOM_TZMEM_MODE_SHMBRIDGE)
#include "../../firmware/qcom/qcom_scm.h"
#endif

/* Original 20-byte request used by the first psyche shim. */
struct psyche_ion_allocation {
	__u64 len;
	__u32 heap_id_mask;
	__u32 flags;
	__u32 fd;
	__u32 unused;
};

/* 24-byte request emitted by /vendor/lib64/libion.so ion_alloc_fd() legacy path. */
struct psyche_ion_allocation_v24 {
	__u64 len;
	__u32 heap_id_mask;
	__u32 flags;
	__u64 fd;
};

#define PSYCHE_ION_ALLOC	_IOWR('I', 0, struct psyche_ion_allocation)
#define PSYCHE_ION_ALLOC_V24	_IOWR('I', 0, struct psyche_ion_allocation_v24)

/* msm ION heap ids: ION_HEAP(id) == BIT(id). */
#define PSYCHE_ION_TA		BIT(19)
#define PSYCHE_ION_SYSTEM	BIT(25)
#define PSYCHE_ION_SHARED	BIT(27)

#define PSYCHE_ION_MAX_LEN	SZ_1G

static const char * const psyche_system_heap = "system";
static const char * const psyche_ta_heap = "qseecom_ta_region";
static const char * const psyche_shared_heap = "qseecom_region";

static const char *psyche_ion_pick_heap(__u32 mask)
{
	if (!mask || (mask & PSYCHE_ION_SYSTEM))
		return psyche_system_heap;
	if (mask & PSYCHE_ION_TA)
		return psyche_ta_heap;
	if (mask & PSYCHE_ION_SHARED)
		return psyche_shared_heap;
	return NULL;
}

static struct dma_buf *psyche_ion_alloc_buffer(const char *name, __u64 len)
{
	struct dma_heap *heap;
	struct dma_buf *buffer;

	if (!len || len > PSYCHE_ION_MAX_LEN)
		return ERR_PTR(-EINVAL);

	heap = dma_heap_find(name);
	if (!heap)
		return ERR_PTR(-ENODEV);

	buffer = dma_heap_buffer_alloc(heap, len, O_RDWR | O_CLOEXEC, 0);
	dma_heap_put(heap);
	return buffer;
}

static long psyche_ion_ioctl(struct file *file, unsigned int cmd,
			    unsigned long arg)
{
	void __user *user = (void __user *)arg;
	struct dma_buf *buffer;
	const char *name;
	int fd;

	if (cmd == PSYCHE_ION_ALLOC_V24) {
		struct psyche_ion_allocation_v24 request;

		if (copy_from_user(&request, user, sizeof(request)))
			return -EFAULT;
		name = psyche_ion_pick_heap(request.heap_id_mask);
		if (!name)
			return -EINVAL;
		buffer = psyche_ion_alloc_buffer(name, request.len);
		if (IS_ERR(buffer))
			return PTR_ERR(buffer);
		fd = get_unused_fd_flags(O_CLOEXEC);
		if (fd < 0) {
			dma_buf_put(buffer);
			return fd;
		}
		request.fd = fd;
		if (copy_to_user(user, &request, sizeof(request))) {
			put_unused_fd(fd);
			dma_buf_put(buffer);
			return -EFAULT;
		}
		fd_install(fd, buffer->file);
		return 0;
	}

	if (cmd == PSYCHE_ION_ALLOC) {
		struct psyche_ion_allocation request;

		if (copy_from_user(&request, user, sizeof(request)))
			return -EFAULT;
		name = psyche_ion_pick_heap(request.heap_id_mask);
		if (!name)
			return -EINVAL;
		buffer = psyche_ion_alloc_buffer(name, request.len);
		if (IS_ERR(buffer))
			return PTR_ERR(buffer);
		fd = get_unused_fd_flags(O_CLOEXEC);
		if (fd < 0) {
			dma_buf_put(buffer);
			return fd;
		}
		request.fd = fd;
		if (copy_to_user(user, &request, sizeof(request))) {
			put_unused_fd(fd);
			dma_buf_put(buffer);
			return -EFAULT;
		}
		fd_install(fd, buffer->file);
		return 0;
	}

	/*
	 * Everything else, including the 0xC0044901 capability probe issued by
	 * libion.so, has to answer -ENOTTY so that ion_alloc_fd() settles on the
	 * legacy single-ioctl path instead of the modular-heap path.
	 */
	return -ENOTTY;
}

static const struct file_operations psyche_ion_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = psyche_ion_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static struct miscdevice psyche_ion_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ion",
	.fops = &psyche_ion_fops,
};

struct psyche_ion_pool {
	const char *name;
	struct cma *cma;
	u64 bridge;
};

static int __init psyche_ion_find_pool(struct cma *cma, void *data)
{
	struct psyche_ion_pool *pools = data;
	const char *name = cma_get_name(cma);
	int i;

	for (i = 0; i < 2; i++) {
		if (strcmp(pools[i].name, name))
			continue;
		if (pools[i].cma || !cma_get_size(cma) ||
		    cma_get_base(cma) + cma_get_size(cma) > BIT_ULL(32))
			return -EINVAL;
		pools[i].cma = cma;
		break;
	}
	return 0;
}

#if IS_ENABLED(CONFIG_QCOM_TZMEM_MODE_SHMBRIDGE)
static int __init psyche_ion_register_bridges(struct psyche_ion_pool *pools)
{
	const u64 feature = 10;
	u64 response[MAX_QCOM_SCM_RETS];
	int i, ret;

	/* Vendor QSEECOM control init queries QSEE feature 10. */
	ret = psyche_qseecom_scm_call(0x02000603, QCOM_SCM_ARGS(1),
				     &feature, response, false);
	if (ret)
		return ret;
	pr_info("psyche QSEE firmware version %#llx\n", response[0]);

	for (i = 0; i < 2; i++) {
		struct cma *cma = pools[i].cma;

		pools[i].bridge = U64_MAX;
		ret = qcom_tzmem_shm_bridge_create(cma_get_base(cma),
						 cma_get_size(cma), &pools[i].bridge);
		if (!ret && pools[i].bridge == U64_MAX)
			ret = -EOPNOTSUPP;
		if (ret)
			goto remove_bridges;
	}
	pr_info("psyche QSEE shared and TA CMA pools registered with SHM Bridge\n");
	return 0;

remove_bridges:
	while (i-- > 0)
		qcom_tzmem_shm_bridge_delete(pools[i].bridge);
	return ret;
}
#endif

#ifdef COLOR17_PSYCHE_QSEECOM
static bool psyche_ion_ready;

bool psyche_qseecom_ion_is_ready(void);
bool psyche_qseecom_ion_is_ready(void)
{
	return READ_ONCE(psyche_ion_ready);
}
#endif

static int __init psyche_ion_init(void)
{
	struct psyche_ion_pool pools[] = {
		{ .name = psyche_ta_heap },
		{ .name = psyche_shared_heap },
	};
	int i, ret;

	ret = cma_for_each_area(psyche_ion_find_pool, pools);
	if (ret)
		pr_warn("psyche ion: CMA pool scan failed: %d\n", ret);

#if IS_ENABLED(CONFIG_QCOM_TZMEM_MODE_SHMBRIDGE)
	if (pools[0].cma && pools[1].cma) {
		ret = psyche_ion_register_bridges(pools);
		if (ret)
			pr_err("psyche QSEE SHM Bridge setup failed: %d\n", ret);
	}
#endif

	for (i = 0; i < ARRAY_SIZE(pools); i++) {
		if (!pools[i].cma) {
			pr_warn("psyche ion: CMA pool %s not present\n",
				pools[i].name);
			continue;
		}
		ret = __add_cma_heap(pools[i].cma, pools[i].name);
		if (ret)
			pr_err("psyche ion: cannot export %s: %d\n",
			       pools[i].name, ret);
	}

	ret = misc_register(&psyche_ion_device);
	if (ret) {
		pr_err("psyche ion: cannot register /dev/ion: %d\n", ret);
		return ret;
	}
#ifdef COLOR17_PSYCHE_QSEECOM
	WRITE_ONCE(psyche_ion_ready, true);
#endif
	pr_info("psyche /dev/ion registered (system heap + QSEE pools)\n");
	return 0;
}
