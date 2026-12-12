#ifndef _CAM_COMPAT_SECURE_BUFFER_H
#define _CAM_COMPAT_SECURE_BUFFER_H
#include <linux/scatterlist.h>
#define VMID_HLOS           0x3
#define VMID_CP_PIXEL       0x6
#define VMID_CP_NON_PIXEL   0x7
#define VMID_CP_CAMERA      0xD
#define VMID_CP_CAMERA_PREVIEW 0x1D
#define VMID_CP_CDSP        0x1E
#define PERM_READ           0x4
#define PERM_WRITE          0x2
#define PERM_EXEC           0x1
static inline int hyp_assign_table(struct sg_table *table, u32 *src, int nsrc, int *dst, int *perms, int ndst) { return 0; }
#endif
