#ifndef _CAM_COMPAT_CLK_QCOM_H
#define _CAM_COMPAT_CLK_QCOM_H
#include <linux/clk.h>
#define CLKFLAG_NORETAIN_PERIPH   0x1
#define CLKFLAG_RETAIN_PERIPH     0x2
#define CLKFLAG_NORETAIN_MEM      0x4
#define CLKFLAG_RETAIN_MEM        0x8
#define CLKFLAG_PERIPH_OFF_SET    0x10
#define CLKFLAG_PERIPH_OFF_CLEAR  0x20
static inline int clk_set_flags(struct clk *clk, unsigned long flags) { return 0; }
#endif
