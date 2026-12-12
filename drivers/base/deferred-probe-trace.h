#define COLOR17_DEFERRED_IDENTITY
/* SPDX-License-Identifier: GPL-2.0-only */
/* Temporary startup diagnostics for the psyche deferred device workqueue. */
#include <linux/delay.h>
#include <linux/reboot.h>

#ifdef COLOR17_DEFERRED_IDENTITY
#include <linux/arm-smccc.h>
#include <clocksource/arm_arch_timer.h>

static unsigned int color17_identify_probe;
static unsigned int color17_identity_digit;
static u32 color17_deferred_skip_hash;
static bool color17_deferred_skip_hash_set;

static int __init color17_identify_setup(char *arg)
{
	unsigned int digit;
	int sequence;

	if (!arg || get_option(&arg, &sequence) != 2 || sequence <= 0 ||
	    kstrtouint(arg, 10, &digit) || digit > 7)
		return -EINVAL;
	color17_identify_probe = sequence;
	color17_identity_digit = digit;
	return 0;
}
early_param("color17.identify_deferred", color17_identify_setup);

static int __init color17_skip_hash_setup(char *arg)
{
	if (!arg || kstrtou32(arg, 16, &color17_deferred_skip_hash))
		return -EINVAL;
	color17_deferred_skip_hash_set = true;
	return 0;
}
early_param("color17.skip_deferred_hash", color17_skip_hash_setup);

static u32 color17_identity_component(u32 hash, const char *name)
{
	for (; *name; name++)
		hash = (hash ^ (u8)*name) * 16777619U;
	return (hash ^ '/') * 16777619U;
}

static u32 color17_device_hash(const struct device *dev)
{
	const struct device_node *node;
	u32 hash = 2166136261U;

	/* Hash leaf first to avoid allocating the full OF path at boot. */
	for (node = dev->of_node; node && node->parent; node = node->parent)
		hash = color17_identity_component(hash, kbasename(node->full_name));
	if (!dev->of_node)
		hash = color17_identity_component(hash, dev_name(dev));
	return hash;
}

static void __noreturn color17_report_identity(const struct device *dev)
{
	struct arm_smccc_res result;
	u32 hash = color17_device_hash(dev);
	u64 deadline;
	u32 seconds;

	/* The host reads one hexadecimal digit from each measured restart. */
	seconds = 2 + ((hash >> (4 * color17_identity_digit)) & 0xf);
	deadline = __arch_counter_get_cntpct() + (u64)arch_timer_get_cntfrq() * seconds;
	while (__arch_counter_get_cntpct() < deadline)
		cpu_relax();
	arm_smccc_smc(0x84000009, 0, 0, 0, 0, 0, 0, 0, &result);
	for (;;)
		cpu_relax();
}
#endif

static unsigned int color17_deferred_sequence;
static unsigned int color17_stop_before_probe;
static unsigned int color17_skip_probe;

static int __init color17_probe_checkpoint_setup(char *arg)
{
	return arg ? kstrtouint(arg, 10, &color17_stop_before_probe) : -EINVAL;
}
early_param("color17.deferred_checkpoint", color17_probe_checkpoint_setup);

static int __init color17_skip_probe_setup(char *arg)
{
	return arg ? kstrtouint(arg, 10, &color17_skip_probe) : -EINVAL;
}
early_param("color17.skip_deferred_probe", color17_skip_probe_setup);

static bool color17_trace_deferred_probe(struct device *dev)
{
	unsigned int sequence = ++color17_deferred_sequence;

	pr_info("Color17: deferred probe %u: %s (%pOF)\n",
		sequence, dev_name(dev), dev->of_node);
#ifdef COLOR17_DEFERRED_IDENTITY
	if (sequence == color17_identify_probe)
		color17_report_identity(dev);
	if (color17_deferred_skip_hash_set && color17_device_hash(dev) == color17_deferred_skip_hash)
		return true;
#endif
	if (sequence == color17_stop_before_probe) {
		mdelay(2000);
		emergency_restart();
	}
	return sequence == color17_skip_probe;
}
