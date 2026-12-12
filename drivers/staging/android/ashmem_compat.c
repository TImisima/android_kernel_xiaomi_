// SPDX-License-Identifier: GPL-2.0 OR Apache-2.0
/*
 * memfd-backed ashmem ioctl compatibility layer (plain C).
 *
 * Port of the memfd ioctl entry point that upstream/ACK implements in
 * drivers/staging/android/ashmem.rs, so CONFIG_ASHMEM can be enabled on
 * kernels built without CONFIG_RUST.  shmem files created with
 * memfd_create() reach this through mm/shmem.c::shmem_ashmem_ioctl(), which
 * keeps userspace that assumes it holds an ashmem fd working when
 * sys.use_memfd is set.
 */

#include <linux/capability.h>
#include <linux/errno.h>
#include <linux/fcntl.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/memfd.h>
#include <linux/mman.h>
#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/shmem_fs.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/uaccess.h>

#include "ashmem.h"

#define PSYCHE_WRITE_SEALS_MASK \
	((unsigned int)(F_SEAL_WRITE | F_SEAL_FUTURE_WRITE))

static int psyche_memfd_get_seals(struct file *file, unsigned int *seals)
{
	long ret = memfd_fcntl(file, F_GET_SEALS, 0);

	if (ret < 0)
		return (int)ret;

	*seals = (unsigned int)ret;
	return 0;
}

long ashmem_memfd_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	unsigned int seals;
	unsigned int isize;
	long ret;

	if (!file)
		return -EBADF;

#ifdef CONFIG_COMPAT
	switch (cmd) {
	case COMPAT_ASHMEM_SET_SIZE:
		cmd = ASHMEM_SET_SIZE;
		break;
	case COMPAT_ASHMEM_SET_PROT_MASK:
		cmd = ASHMEM_SET_PROT_MASK;
		break;
	case COMPAT_ASHMEM_GET_FILE_ID:
		cmd = ASHMEM_GET_FILE_ID;
		break;
	}
#endif

	isize = _IOC_SIZE(cmd);

	switch (cmd) {
	case ASHMEM_GET_NAME: {
		char local_name[ASHMEM_NAME_LEN];
		const char *name;
		size_t len;

		if (!file->f_path.dentry)
			return -EINVAL;

		name = file->f_path.dentry->d_name.name;
		if (!strncmp(name, "memfd:", 6))
			name += 6;

		len = strnlen(name, ASHMEM_NAME_LEN - 1);
		memset(local_name, 0, sizeof(local_name));
		memcpy(local_name, name, len);
		len += 1;	/* copy the NUL terminator too */
		if (isize && len > isize)
			len = isize;

		if (copy_to_user((void __user *)arg, local_name, len))
			return -EFAULT;
		return 0;
	}
	case ASHMEM_GET_SIZE:
		return i_size_read(file_inode(file));
	case ASHMEM_SET_PROT_MASK: {
		unsigned long prot = arg;
		bool is_writable, should_be_writable;

		ret = psyche_memfd_get_seals(file, &seals);
		if (ret)
			return ret;

		/* The memfd compat layer cannot unset these. */
		prot |= PROT_READ | PROT_EXEC;

		is_writable = (seals & PSYCHE_WRITE_SEALS_MASK) == 0;
		should_be_writable = (prot & PROT_WRITE) != 0;

		if (!is_writable && should_be_writable)
			return -EINVAL;

		if (is_writable && !should_be_writable) {
			ret = memfd_fcntl(file, F_ADD_SEALS,
					  F_SEAL_FUTURE_WRITE);
			if (ret < 0)
				return ret;
		}
		return 0;
	}
	case ASHMEM_GET_PROT_MASK: {
		unsigned long prot = PROT_READ | PROT_EXEC;

		ret = psyche_memfd_get_seals(file, &seals);
		if (ret)
			return ret;

		if ((seals & PSYCHE_WRITE_SEALS_MASK) == 0)
			prot |= PROT_WRITE;

		return prot;
	}
	case ASHMEM_GET_FILE_ID: {
		unsigned long ino = (unsigned long)file_inode(file)->i_ino;
		void __user *dst = (void __user *)arg;

		if (isize == sizeof(int)) {
			int narrow = (int)ino;

			if (copy_to_user(dst, &narrow, sizeof(narrow)))
				return -EFAULT;
		} else if (isize == sizeof(unsigned long)) {
			if (copy_to_user(dst, &ino, sizeof(ino)))
				return -EFAULT;
		} else {
			if (copy_to_user(dst, &ino, sizeof(ino)))
				return -EFAULT;
		}
		return 0;
	}
	/* Purging is a no-op for memfd backed regions. */
	case ASHMEM_PIN:
		return ASHMEM_NOT_PURGED;
	case ASHMEM_UNPIN:
		return 0;
	case ASHMEM_GET_PIN_STATUS:
		return ASHMEM_IS_PINNED;
	case ASHMEM_PURGE_ALL_CACHES:
		if (!capable(CAP_SYS_ADMIN))
			return -EPERM;
		return 0;
	/*
	 * SET_NAME / SET_SIZE are applied in the fd constructor by libcutils,
	 * which still knows there whether ashmem or memfd is in use.
	 */
	case ASHMEM_SET_NAME:
	case ASHMEM_SET_SIZE:
		return -EINVAL;
	default:
		return -ENOTTY;
	}
}
