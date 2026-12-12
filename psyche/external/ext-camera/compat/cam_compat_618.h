#ifndef _CAM_COMPAT_618_H
#define _CAM_COMPAT_618_H

#include <linux/version.h>
#include <linux/module.h>
#include <linux/types.h>
#include <linux/string.h>
#include <linux/time64.h>
#include <linux/ktime.h>
#include <linux/timer.h>
#include <linux/vmalloc.h>
#include <linux/slab.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/pinctrl/consumer.h>
#include <linux/dma-buf.h>
#include <linux/dma-mapping.h>
#include <linux/iommu.h>
#include <linux/iosys-map.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/clk/qcom.h>
#include <media/v4l2-dev.h>

/* Redirect per-subdriver module_init/exit into callable entrypoints for single camera.ko */
#undef module_init
#undef module_exit
#define module_init(fn) int cam_mod_init_##fn(void); int cam_mod_init_##fn(void) { return fn(); }
#define module_exit(fn) void cam_mod_exit_##fn(void); void cam_mod_exit_##fn(void) { fn(); }

#undef MODULE_LICENSE
#undef MODULE_DESCRIPTION
#undef MODULE_AUTHOR
#undef MODULE_DEVICE_TABLE
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_AUTHOR(x)
#define MODULE_DEVICE_TABLE(type, name)

#ifndef strlcpy
#define strlcpy strscpy
#endif
#ifndef kzfree
#define kzfree kfree_sensitive
#endif
#ifndef writel_relaxed_no_log
#define writel_relaxed_no_log writel_relaxed
#endif
#ifndef readl_relaxed_no_log
#define readl_relaxed_no_log readl_relaxed
#endif
#ifndef VFL_TYPE_GRABBER
#define VFL_TYPE_GRABBER VFL_TYPE_VIDEO
#endif

/* timespec & timeval compat for 6.18 */
#ifndef _CAM_TIMEVAL_COMPAT
#define _CAM_TIMEVAL_COMPAT
#define timeval __kernel_old_timeval
#define timespec timespec64
#define get_monotonic_boottime(ts)   ktime_get_boottime_ts64(ts)
#define get_monotonic_boottime64(ts) ktime_get_boottime_ts64(ts)
#define getrawmonotonic(ts)          ktime_get_raw_ts64(ts)
#define getnstimeofday(ts)           ktime_get_real_ts64(ts)
#define getnstimeofday64(ts)         ktime_get_real_ts64(ts)
#define timespec_sub(a, b)           timespec64_sub(a, b)
#define timespec_to_ns(ts)           timespec64_to_ns(ts)
static inline void do_gettimeofday(struct __kernel_old_timeval *tv)
{
    struct timespec64 now;
    ktime_get_real_ts64(&now);
    tv->tv_sec = now.tv_sec;
    tv->tv_usec = now.tv_nsec / 1000;
}
#endif

/* Legacy struct gpio & of_gpio_count / of_get_gpio removed in 6.x */
#ifndef _CAM_GPIO_ARRAY_COMPAT
#define _CAM_GPIO_ARRAY_COMPAT
struct gpio {
    unsigned gpio;
    unsigned long flags;
    const char *label;
};
static inline int of_gpio_count(struct device_node *np)
{
    int cnt = of_count_phandle_with_args(np, "gpios", "#gpio-cells");
    return cnt < 0 ? 0 : cnt;
}
static inline int of_get_gpio(struct device_node *np, int index)
{
    return of_get_named_gpio(np, "gpios", index);
}
static inline int gpio_request_array(const struct gpio *array, size_t num)
{
    size_t i;
    for (i = 0; i < num; i++) {
        int rc = gpio_request_one(array[i].gpio, array[i].flags, array[i].label);
        if (rc) {
            while (i--)
                gpio_free(array[i].gpio);
            return rc;
        }
    }
    return 0;
}
static inline void gpio_free_array(const struct gpio *array, size_t num)
{
    while (num--)
        gpio_free(array[num].gpio);
}
#endif

/* LPDDR5 on Xiaomi 12X (psyche) */
static inline int of_fdt_get_ddrtype(void) { return 8; }

/* QTI IOMMU domain attribute & dma-iommu stubs */
#ifndef DOMAIN_ATTR_S1_BYPASS
#define DOMAIN_ATTR_S1_BYPASS 100
#define DOMAIN_ATTR_CB_STASH_DISABLE 101
#define DOMAIN_ATTR_ATOMIC 102
#define DOMAIN_ATTR_CONTEXT_BANK 103
#define DOMAIN_ATTR_DYNAMIC 104
#define DOMAIN_ATTR_TTBR0 105
#define DOMAIN_ATTR_CONTEXTIDR 106
#define DOMAIN_ATTR_PROCID 107
#define DOMAIN_ATTR_NON_FATAL_FAULTS 108
#define DOMAIN_ATTR_EARLY_MAP 109
#endif

#ifndef DMA_ATTR_SKIP_ZEROING
#define DMA_ATTR_SKIP_ZEROING 0
#endif
#ifndef DMA_ATTR_EXEC_MAPPING
#define DMA_ATTR_EXEC_MAPPING 0
#endif
#ifndef DMA_ATTR_DELAYED_UNMAP
#define DMA_ATTR_DELAYED_UNMAP 0
#endif
#ifndef IOMMU_SYS_CACHE
#define IOMMU_SYS_CACHE 0
#endif
#ifndef IOMMU_PRIV
#define IOMMU_PRIV 0
#endif

static inline void iommu_dma_enable_best_fit_algo(struct device *dev) {}
static inline int iommu_dma_reserve_iova(struct device *dev, dma_addr_t base, u64 size) { return 0; }

#ifndef del_timer_sync
#define del_timer_sync timer_delete_sync
#endif
#ifndef del_timer
#define del_timer timer_delete
#endif


/* Suppress intra-module EXPORT_SYMBOL and __init/__exit section mismatches */
#undef EXPORT_SYMBOL
#undef EXPORT_SYMBOL_GPL
#define EXPORT_SYMBOL(sym)
#define EXPORT_SYMBOL_GPL(sym)
#undef __init
#undef __exit
#define __init
#define __exit

#endif /* _CAM_COMPAT_618_H */
