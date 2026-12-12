#ifndef _CAM_COMPAT_SCM_H
#define _CAM_COMPAT_SCM_H
#include <linux/firmware/qcom/qcom_scm.h>
#define SCM_VAL    0
#define SCM_RO     1
#define SCM_RW     2
#define SCM_BUFVAL 3
#define SCM_SIP_FNID(s, c) ((((s) & 0xFF) << 8) | ((c) & 0xFF))
#define SCM_ARGS(num, ...) (num)
struct scm_desc {
    u32 arginfo;
    u64 args[10];
    u64 ret[3];
};
static inline int scm_call2(u32 fn_id, struct scm_desc *desc) { return 0; }
static inline u32 scm_io_read(phys_addr_t addr)
{
    u32 val = 0;
    (void)qcom_scm_io_readl(addr, &val);
    return val;
}
static inline int scm_io_write(phys_addr_t addr, u32 val)
{
    return qcom_scm_io_writel(addr, val);
}
#endif
