#ifndef _CAM_COMPAT_CX_IPEAK_H
#define _CAM_COMPAT_CX_IPEAK_H
#include <linux/of.h>
struct cx_ipeak_client;
static inline struct cx_ipeak_client *cx_ipeak_register(struct device_node *np, const char *name) { return NULL; }
static inline void cx_ipeak_unregister(struct cx_ipeak_client *c) {}
static inline int cx_ipeak_update(struct cx_ipeak_client *c, bool vote) { return 0; }
#endif
