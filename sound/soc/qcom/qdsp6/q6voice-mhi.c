// SPDX-License-Identifier: GPL-2.0-only
#include <linux/dma-mapping.h>
#include <linux/io.h>
#include <linux/mhi.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/pm_wakeup.h>
#include <linux/sizes.h>
#include "q6voice-common.h"

#define MAILBOX_SIZE SZ_128K

/* voice_lock spans mapping, APR acknowledgements and vote transitions. */
static struct {
	struct device *adsp;
	struct mhi_device *mhi;
	struct wakeup_source *wake;
	phys_addr_t phys;
	dma_addr_t adsp_iova, modem_iova;
	u32 sid, votes;
	bool initialized, mapped, configured;
} mb;

static int configure(void)
{
	struct device *dev;
	int ret;

	if (!mb.adsp || !mb.mhi || !voice_dev[MVM])
		return -ENODEV;
	if (mb.configured)
		return 0;
	dev = mb.mhi->mhi_cntrl->cntrl_dev;
	if (!device_iommu_mapped(dev))
		return -ENODEV;
	if (!mb.mapped) {
		mb.modem_iova = dma_map_resource(dev, mb.phys, MAILBOX_SIZE,
						 DMA_BIDIRECTIONAL, 0);
		if (dma_mapping_error(dev, mb.modem_iova))
			return -EIO;
		if (mb.modem_iova < mb.mhi->mhi_cntrl->iova_start ||
		    mb.modem_iova + MAILBOX_SIZE - 1 > mb.mhi->mhi_cntrl->iova_stop) {
			dma_unmap_resource(dev, mb.modem_iova, MAILBOX_SIZE,
					   DMA_BIDIRECTIONAL, 0);
			return -ERANGE;
		}
		mb.mapped = true;
	}
	ret = q6mvm_mailbox_locked(((u64)mb.sid << 32) | mb.adsp_iova,
				  mb.modem_iova, MAILBOX_SIZE);
	if (!ret) {
		mb.configured = true;
		dev_info(dev, "MVM voice mailbox configured\n");
	}
	return ret;
}

static void configure_work(struct work_struct *work)
{
	guard(mutex)(&voice_lock);
	configure();
}
static DECLARE_WORK(mailbox_work, configure_work);

void voice_cancel_work(void)
{
	cancel_work_sync(&mailbox_work);
}

void q6voice_mhi_notify_adsp_state(bool online)
{
	mb.configured = false;
	if (online)
		schedule_work(&mailbox_work);
}

int voice_vote_get(void)
{
	int ret;

	lockdep_assert_held(&voice_lock);
	ret = configure();
	if (ret)
		return ret;
	if (!mb.votes) {
		ret = mhi_device_get_sync(mb.mhi);
		if (ret)
			return ret;
		__pm_stay_awake(mb.wake);
	}
	mb.votes++;
	return 0;
}

void voice_vote_put(void)
{
	lockdep_assert_held(&voice_lock);
	if (mb.votes && !--mb.votes) {
		mhi_device_put(mb.mhi);
		__pm_relax(mb.wake);
	}
}

int q6voice_mhi_start(void)
{
	guard(mutex)(&voice_lock);
	return voice_vote_get();
}
EXPORT_SYMBOL_GPL(q6voice_mhi_start);

void q6voice_mhi_end(void)
{
	guard(mutex)(&voice_lock);
	voice_vote_put();
}
EXPORT_SYMBOL_GPL(q6voice_mhi_end);

static void disconnect(void)
{
	voice_stop_all(false);
	if (mb.votes) {
		mb.votes = 1;
		voice_vote_put();
	}
	if (mb.mapped)
		dma_unmap_resource(mb.mhi->mhi_cntrl->cntrl_dev, mb.modem_iova,
				   MAILBOX_SIZE, DMA_BIDIRECTIONAL, 0);
	mb.mapped = false;
	mb.configured = false;
}

static int mailbox_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct platform_device *asm_dev;
	struct of_phandle_args iommu;
	struct device_node *np;
	struct reserved_mem *mem;
	void *addr;
	int ret;

	np = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!np)
		return -EINVAL;
	/* Sparsemem PFNs can be valid even for a no-map carveout. */
	mem = of_property_read_bool(np, "no-map") ? of_reserved_mem_lookup(np) : NULL;
	of_node_put(np);
	if (!mem || mem->size != MAILBOX_SIZE)
		return -EINVAL;

	np = of_parse_phandle(dev->of_node, "qcom,adsp-iommu-dev", 0);
	if (!np)
		return -EINVAL;
	ret = of_parse_phandle_with_args(np, "iommus", "#iommu-cells", 0, &iommu);
	if (ret) {
		of_node_put(np);
		return ret;
	}
	of_node_put(iommu.np);
	if (!iommu.args_count) {
		of_node_put(np);
		return -EINVAL;
	}

	/* The ASM child disappears on audio PD restart. A managed link
	 * unbinds this consumer before the supplier loses its DMA domain.
	 */
	asm_dev = of_find_device_by_node(np);
	of_node_put(np);
	if (!asm_dev)
		return -EPROBE_DEFER;
	if (!device_link_add(dev, &asm_dev->dev, DL_FLAG_AUTOPROBE_CONSUMER) ||
	    !device_is_bound(&asm_dev->dev) || !device_iommu_mapped(&asm_dev->dev)) {
		put_device(&asm_dev->dev);
		return -EPROBE_DEFER;
	}

	guard(mutex)(&voice_lock);
	ret = -EBUSY;
	if (mb.adsp)
		goto put;
	ret = -ENOMEM;
	if (!mb.initialized) {
		addr = memremap(mem->base, MAILBOX_SIZE, MEMREMAP_WC);
		if (!addr)
			goto put;
		memset(addr, 0, MAILBOX_SIZE);
		wmb();
		memunmap(addr);
		mb.initialized = true;
	}
	mb.wake = wakeup_source_register(dev, "q6voice");
	if (!mb.wake)
		goto put;
	mb.adsp_iova = dma_map_resource(&asm_dev->dev, mem->base, MAILBOX_SIZE,
					 DMA_BIDIRECTIONAL, 0);
	if (dma_mapping_error(&asm_dev->dev, mb.adsp_iova))
		goto unregister;
	if (upper_32_bits(mb.adsp_iova + MAILBOX_SIZE - 1)) {
		dma_unmap_resource(&asm_dev->dev, mb.adsp_iova, MAILBOX_SIZE,
				   DMA_BIDIRECTIONAL, 0);
		ret = -ERANGE;
		goto unregister;
	}
	mb.adsp = &asm_dev->dev;
	mb.phys = mem->base;
	mb.sid = iommu.args[0] & 0xf;
	schedule_work(&mailbox_work);
	return 0;
unregister:
	wakeup_source_unregister(mb.wake);
put:
	put_device(&asm_dev->dev);
	return ret;
}

static void mailbox_remove(struct platform_device *pdev)
{
	guard(mutex)(&voice_lock);
	disconnect();
	dma_unmap_resource(mb.adsp, mb.adsp_iova, MAILBOX_SIZE, DMA_BIDIRECTIONAL, 0);
	put_device(mb.adsp);
	mb.adsp = NULL;
	wakeup_source_unregister(mb.wake);
}

static const struct of_device_id mailbox_ids[] = {
	{ .compatible = "qcom,voice-mhi-audio" },
	{}
};
MODULE_DEVICE_TABLE(of, mailbox_ids);

struct platform_driver voice_mailbox_driver = {
	.driver = { .name = "q6voice-mailbox", .of_match_table = mailbox_ids },
	.probe = mailbox_probe,
	.remove = mailbox_remove,
};

static int voice_mhi_probe(struct mhi_device *dev, const struct mhi_device_id *id)
{
	guard(mutex)(&voice_lock);
	if (mb.mhi)
		return -EBUSY;
	mb.mhi = dev;
	schedule_work(&mailbox_work);
	return 0;
}

static void voice_mhi_remove(struct mhi_device *dev)
{
	guard(mutex)(&voice_lock);
	disconnect();
	mb.mhi = NULL;
}

static void voice_mhi_status(struct mhi_device *dev, enum mhi_callback reason)
{
	if (reason == MHI_CB_FATAL_ERROR)
		dev_warn(&dev->dev, "voice modem unavailable\n");
}

static const struct mhi_device_id voice_ids[] = {
	{ .chan = "AUDIO_VOICE_0" },
	{}
};
MODULE_DEVICE_TABLE(mhi, voice_ids);

struct mhi_driver voice_mhi_driver = {
	.driver.name = "q6voice-mhi",
	.id_table = voice_ids,
	.probe = voice_mhi_probe,
	.remove = voice_mhi_remove,
	.status_cb = voice_mhi_status,
};
