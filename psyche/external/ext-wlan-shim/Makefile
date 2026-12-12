# SPDX-License-Identifier: GPL-2.0-only
# Must build as wlan.ko so sysfs exposes /sys/module/wlan/parameters/fwpath
# matching AOSP genfscon sysfs_wlan_fwpath.
obj-m += wlan.o
wlan-y := wlan_hal_shim.o
