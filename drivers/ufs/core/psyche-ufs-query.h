// SPDX-License-Identifier: GPL-2.0-only
/* Fixed-layout descriptor query from the psyche vendor's UFS ABI. */
#include <linux/uaccess.h>

#define PSYCHE_UFS_IOCTL_QUERY 0x5388

struct psyche_ufs_query {
	__u32 opcode;
	__u8 idn;
	__u8 reserved;
	__u16 size;
};

static_assert(sizeof(struct psyche_ufs_query) == 8);

static int psyche_ufs_descriptor_ioctl(struct scsi_device *sdev,
				       unsigned int cmd, void __user *arg)
{
	struct ufs_hba *hba = shost_priv(sdev->host);
	struct psyche_ufs_query query;
	u8 descriptor[QUERY_DESC_MAX_SIZE] = {};
	u8 lun = ufshcd_scsi_to_upiu_lun(sdev->lun);
	u8 index = 0;
	int length, ret;

	if (cmd != PSYCHE_UFS_IOCTL_QUERY ||
	    !of_machine_is_compatible("xiaomi,psyche") ||
	    !of_device_is_compatible(hba->dev->of_node, "qcom,sm8250-ufshc"))
		return -ENOIOCTLCMD;
	if (copy_from_user(&query, arg, sizeof(query)))
		return -EFAULT;
	if (query.opcode != UPIU_QUERY_OPCODE_READ_DESC ||
	    query.size < QUERY_DESC_MIN_SIZE)
		return -EINVAL;
	switch (query.idn) {
	case QUERY_DESC_IDN_DEVICE:
	case QUERY_DESC_IDN_GEOMETRY:
		break;
	case QUERY_DESC_IDN_UNIT:
		if (lun != UFS_UPIU_RPMB_WLUN)
			return -EINVAL;
		index = lun;
		break;
	default:
		return -EINVAL;
	}

	length = min_t(int, query.size, sizeof(descriptor));
	down(&hba->host_sem);
	if (!ufshcd_is_user_access_allowed(hba) || !hba->ufs_device_wlun) {
		ret = -EBUSY;
		goto unlock;
	}
	ret = pm_runtime_resume_and_get(&hba->ufs_device_wlun->sdev_gendev);
	if (ret < 0)
		goto unlock;
	ret = ufshcd_query_descriptor_retry(hba, UPIU_QUERY_OPCODE_READ_DESC,
					    query.idn, index, 0, descriptor, &length);
	ufshcd_rpm_put_sync(hba);
unlock:
	up(&hba->host_sem);
	dev_info_ratelimited(hba->dev, "Psyche UFS descriptor id %#x lun %#x: %d\n",
			     query.idn, lun, ret);
	if (ret)
		return ret;

	query.size = min_t(int, length, min_t(size_t, query.size, sizeof(descriptor)));
	query.reserved = 0;
	if (copy_to_user(arg, &query, sizeof(query)) ||
	    copy_to_user((u8 __user *)arg + sizeof(query), descriptor, query.size))
		return -EFAULT;
	return 0;
}
