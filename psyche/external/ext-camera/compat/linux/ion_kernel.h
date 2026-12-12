#ifndef _CAM_COMPAT_ION_H
#define _CAM_COMPAT_ION_H
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#define ION_FLAG_CACHED             1
#define ION_FLAG_SECURE             (1 << 31)
#define ION_HEAP(bit)               (1 << (bit))
#define ION_SYSTEM_HEAP_ID          25
#define ION_CP_MM_HEAP_ID           8
#define ION_SECURE_CARVEOUT_HEAP_ID 15
#define ION_SECURE_DISPLAY_HEAP_ID  16
#define ION_CAMERA_HEAP_ID          20
#define ION_FLAG_CP_CAMERA          (1 << 20)
#define ION_FLAG_CP_CAMERA_PREVIEW  (1 << 21)
#define ION_FLAG_CP_CDSP            (1 << 22)
static inline struct dma_buf *ion_alloc(size_t len, unsigned int heap_id_mask, unsigned int flags)
{
    const char *heap_name = (flags & ION_FLAG_CACHED) ? "system" : "system-uncached";
    struct dma_heap *heap = dma_heap_find(heap_name);
    if (!heap)
        heap = dma_heap_find("system");
    struct dma_buf *dmabuf;
    if (!heap)
        return ERR_PTR(-ENODEV);
    dmabuf = dma_heap_buffer_alloc(heap, len, O_RDWR | O_CLOEXEC, 0);
    dma_heap_put(heap);
    return dmabuf;
}
#endif
