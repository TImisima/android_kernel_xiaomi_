// SPDX-License-Identifier: GPL-2.0-only
/*
 * ColorOS / Android Wi-Fi HAL state & fwpath compatibility shim for mainline ath11k.
 *
 * Disassembly of stock /vendor/lib64/libwifi-hal.so on ColorOS 17 (psyche):
 *  - wifi_change_driver_state("ON" | "OFF"):
 *      access("/dev/wlan", W_OK) + open("/dev/wlan", O_WRONLY) + write("ON\0" | "OFF\0")
 *      (/dev/wlan is labeled u:object_r:vendor_wlan_device:s0 by stock vendor_file_contexts,
 *       with chr_file read/write/open allowed to hal_wifi & system_server in Enforcing.)
 *  - wifi_change_fw_path("STA" | "AP" | "P2P"):
 *      open("/sys/module/wlan/parameters/fwpath", O_WRONLY) + write(fwpath, strlen + 1)
 *      (/sys/module/wlan/parameters/fwpath is labeled u:object_r:sysfs_wlan_fwpath:s0 by
 *       AOSP genfscon when this module is built as wlan.ko.)
 */

#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/uaccess.h>

static DEFINE_MUTEX(wlan_state_lock);
static char wlan_state[16] = "OFF";
static char fwpath[64] = "STA";

module_param_string(fwpath, fwpath, sizeof(fwpath), 0664);
MODULE_PARM_DESC(fwpath, "Android Wi-Fi HAL firmware mode path selector (STA/AP/P2P)");

static ssize_t wlan_dev_read(struct file *file, char __user *ubuf,
			     size_t count, loff_t *ppos)
{
	char tmp[20];
	int len;

	mutex_lock(&wlan_state_lock);
	len = scnprintf(tmp, sizeof(tmp), "%s\n", wlan_state);
	mutex_unlock(&wlan_state_lock);

	return simple_read_from_buffer(ubuf, count, ppos, tmp, len);
}

static ssize_t wlan_dev_write(struct file *file, const char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	char kbuf[16];
	size_t copy_len;

	if (!count)
		return 0;

	copy_len = min(count, sizeof(kbuf) - 1);
	if (copy_from_user(kbuf, ubuf, copy_len))
		return -EFAULT;
	kbuf[copy_len] = '\0';

	mutex_lock(&wlan_state_lock);
	strscpy(wlan_state, strim(kbuf), sizeof(wlan_state));
	pr_info("wlan_hal_shim: driver state -> '%s' (fwpath='%s')\n",
		wlan_state, fwpath);
	mutex_unlock(&wlan_state_lock);

	/*
	 * libwifi-hal.so checks exact byte count returned by write():
	 *  - write(fd, "ON\0", 3) expects ret == 3
	 *  - __write_chk(fd, s, strlen(s) + 1, -1) expects ret == strlen(s) + 1
	 */
	return count;
}

static const struct file_operations wlan_dev_fops = {
	.owner = THIS_MODULE,
	.read = wlan_dev_read,
	.write = wlan_dev_write,
	.llseek = noop_llseek,
};

static struct miscdevice wlan_miscdev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "wlan",
	.fops = &wlan_dev_fops,
	.mode = 0666,
};

static int __init wlan_hal_shim_init(void)
{
	int ret = misc_register(&wlan_miscdev);

	if (ret) {
		pr_err("wlan_hal_shim: failed to register /dev/wlan: %d\n", ret);
		return ret;
	}
	pr_info("wlan_hal_shim: registered /dev/wlan and /sys/module/wlan/parameters/fwpath\n");
	return 0;
}

static void __exit wlan_hal_shim_exit(void)
{
	misc_deregister(&wlan_miscdev);
}

module_init(wlan_hal_shim_init);
module_exit(wlan_hal_shim_exit);

MODULE_DESCRIPTION("ColorOS/Android Wi-Fi HAL /dev/wlan & fwpath compatibility shim for ath11k");
MODULE_LICENSE("GPL");
