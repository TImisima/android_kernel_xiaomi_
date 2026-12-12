#ifndef _CAM_COMPAT_SOCINFO_H
#define _CAM_COMPAT_SOCINFO_H
#include <linux/types.h>
static inline uint32_t socinfo_get_version(void) { return 0x20001; }
static inline uint32_t socinfo_get_id(void) { return 356; /* SM8250 */ }
static inline const char *socinfo_get_id_string(void) { return "SM8250"; }
#endif
