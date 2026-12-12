// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2013 Red Hat
 * Author: Rob Clark <robdclark@gmail.com>
 */

#include <linux/fb.h>
#include <linux/of.h>

#include <drm/drm_drv.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_fb_helper.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_prime.h>

#include "msm_drv.h"
#include "msm_gem.h"
#include "msm_kms.h"
#include "psyche_mi_splash.h"

struct drm_framebuffer *psyche_boot_splash_fb;

static void psyche_paint_mi_splash_fb(struct drm_device *dev,
				      void *vaddr, u32 pitch,
				      u32 width, u32 height)
{
	const u8 *src = stock_mi_splash_rle;
	const u8 *end = src + sizeof(stock_mi_splash_rle);
	unsigned int total_px = PSYCHE_SPLASH_WIDTH * PSYCHE_SPLASH_HEIGHT;
	unsigned int px = 0;

	if (width < PSYCHE_SPLASH_WIDTH || height < PSYCHE_SPLASH_HEIGHT)
		return;

	while (src < end && px < total_px) {
		u8 tag = *src++;
		unsigned int cnt;
		u32 pixel = 0xff000000U;

		if (tag & 0x80) {
			cnt = tag & 0x7f;
			if (!cnt) {
				if (src + 2 > end)
					break;
				cnt = src[0] | ((unsigned int)src[1] << 8);
				src += 2;
			}
			if (src + 3 > end)
				break;
			pixel = 0xff000000U |
				((u32)src[0] << 16) |
				((u32)src[1] << 8) |
				(u32)src[2];
			src += 3;
		} else {
			cnt = tag;
			if (!cnt) {
				if (src + 2 > end)
					break;
				cnt = src[0] | ((unsigned int)src[1] << 8);
				src += 2;
			}
		}

		while (cnt && px < total_px) {
			unsigned int y = px / PSYCHE_SPLASH_WIDTH;
			unsigned int x = px % PSYCHE_SPLASH_WIDTH;
			unsigned int span = min(cnt, PSYCHE_SPLASH_WIDTH - x);
			u32 *row = (u32 *)((u8 *)vaddr + y * pitch) + x;
			unsigned int i;

			for (i = 0; i < span; i++)
				row[i] = pixel;
			px += span;
			cnt -= span;
		}
	}
	wmb();
	dev_info(dev->dev, "psyche fbdev painted stock MI splash %ux%u (%u px)\n",
		 width, height, px);
}

static bool fbdev = true;
MODULE_PARM_DESC(fbdev, "Enable fbdev compat layer");
module_param(fbdev, bool, 0600);

static bool psyche_fbdev_test_color;
module_param_named(psyche_fbdev_test_color, psyche_fbdev_test_color, bool, 0400);
MODULE_PARM_DESC(psyche_fbdev_test_color, "Fill the psyche fbdev boot framebuffer with magenta");

/*
 * fbdev funcs, to implement legacy fbdev interface on top of drm driver
 */

FB_GEN_DEFAULT_DEFERRED_SYSMEM_OPS(msm_fbdev,
				   drm_fb_helper_damage_range,
				   drm_fb_helper_damage_area)

static int msm_fbdev_mmap(struct fb_info *info, struct vm_area_struct *vma)
{
	struct drm_fb_helper *helper = (struct drm_fb_helper *)info->par;
	struct drm_gem_object *bo = msm_framebuffer_bo(helper->fb, 0);

	return drm_gem_prime_mmap(bo, vma);
}

static void msm_fbdev_fb_destroy(struct fb_info *info)
{
	struct drm_fb_helper *helper = (struct drm_fb_helper *)info->par;
	struct drm_framebuffer *fb = helper->fb;
	struct drm_gem_object *bo = msm_framebuffer_bo(fb, 0);

	DBG();
	if (READ_ONCE(psyche_boot_splash_fb) == fb)
		WRITE_ONCE(psyche_boot_splash_fb, NULL);

	drm_fb_helper_fini(helper);

	/* this will free the backing object */
	msm_gem_put_vaddr(bo);
	drm_framebuffer_remove(fb);

	drm_client_release(&helper->client);
	drm_fb_helper_unprepare(helper);
	kfree(helper);
}

static const struct fb_ops msm_fb_ops = {
	.owner = THIS_MODULE,
	__FB_DEFAULT_DEFERRED_OPS_RDWR(msm_fbdev),
	DRM_FB_HELPER_DEFAULT_OPS,
	__FB_DEFAULT_DEFERRED_OPS_DRAW(msm_fbdev),
	.fb_mmap = msm_fbdev_mmap,
	.fb_destroy = msm_fbdev_fb_destroy,
};

static int msm_fbdev_fb_dirty(struct drm_fb_helper *helper,
			      struct drm_clip_rect *clip)
{
	struct drm_device *dev = helper->dev;
	int ret;

	/* Call damage handlers only if necessary */
	if (!(clip->x1 < clip->x2 && clip->y1 < clip->y2))
		return 0;

	if (helper->fb->funcs->dirty) {
		ret = helper->fb->funcs->dirty(helper->fb, NULL, 0, 0, clip, 1);
		if (drm_WARN_ONCE(dev, ret, "Dirty helper failed: ret=%d\n", ret))
			return ret;
	}

	return 0;
}

static const struct drm_fb_helper_funcs msm_fbdev_helper_funcs = {
	.fb_dirty = msm_fbdev_fb_dirty,
};

int msm_fbdev_driver_fbdev_probe(struct drm_fb_helper *helper,
				 struct drm_fb_helper_surface_size *sizes)
{
	struct drm_device *dev = helper->dev;
	struct msm_drm_private *priv = dev->dev_private;
	struct drm_framebuffer *fb = NULL;
	struct drm_gem_object *bo;
	struct fb_info *fbi = NULL;
	uint64_t paddr;
	uint32_t format;
	int ret, pitch;

	format = drm_mode_legacy_fb_format(sizes->surface_bpp, sizes->surface_depth);

	DBG("create fbdev: %dx%d@%d (%dx%d)", sizes->surface_width,
			sizes->surface_height, sizes->surface_bpp,
			sizes->fb_width, sizes->fb_height);

	pitch = align_pitch(sizes->surface_width, sizes->surface_bpp);
	fb = msm_alloc_stolen_fb(dev, sizes->surface_width,
			sizes->surface_height, pitch, format);

	if (IS_ERR(fb)) {
		DRM_DEV_ERROR(dev->dev, "failed to allocate fb\n");
		return PTR_ERR(fb);
	}

	bo = msm_framebuffer_bo(fb, 0);

	/*
	 * NOTE: if we can be guaranteed to be able to map buffer
	 * in panic (ie. lock-safe, etc) we could avoid pinning the
	 * buffer now:
	 */
	ret = msm_gem_get_and_pin_iova(bo, priv->kms->vm, &paddr);
	if (ret) {
		DRM_DEV_ERROR(dev->dev, "failed to get buffer obj iova: %d\n", ret);
		goto fail;
	}

	fbi = drm_fb_helper_alloc_info(helper);
	if (IS_ERR(fbi)) {
		DRM_DEV_ERROR(dev->dev, "failed to allocate fb info\n");
		ret = PTR_ERR(fbi);
		goto fail;
	}

	DBG("fbi=%p, dev=%p", fbi, dev);

	helper->funcs = &msm_fbdev_helper_funcs;
	helper->fb = fb;

	fbi->fbops = &msm_fb_ops;

	drm_fb_helper_fill_info(fbi, helper, sizes);

	fbi->screen_buffer = msm_gem_get_vaddr(bo);
	if (IS_ERR(fbi->screen_buffer)) {
		ret = PTR_ERR(fbi->screen_buffer);
		goto fail;
	}
	if (of_machine_is_compatible("xiaomi,psyche")) {
		if (psyche_fbdev_test_color) {
			if (format == DRM_FORMAT_XRGB8888 || format == DRM_FORMAT_ARGB8888)
				memset32((u32 *)fbi->screen_buffer, 0xffff00ff, bo->size / sizeof(u32));
			else if (format == DRM_FORMAT_RGB565)
				memset16((u16 *)fbi->screen_buffer, 0xf81f, bo->size / sizeof(u16));
			else
				dev_warn(dev->dev, "psyche fbdev unsupported test format %p4cc\n",
					 &format);

			dev_info(dev->dev, "psyche fbdev first frame %p4cc %ux%u pitch=%d iova=%#llx\n",
				 &format, fb->width, fb->height, pitch, paddr);
		} else if (format == DRM_FORMAT_XRGB8888 || format == DRM_FORMAT_ARGB8888) {
			psyche_paint_mi_splash_fb(dev, fbi->screen_buffer, fb->pitches[0],
						  fb->width, fb->height);
			WRITE_ONCE(psyche_boot_splash_fb, fb);
		}
	}

	fbi->screen_size = bo->size;
	fbi->fix.smem_start = paddr;
	fbi->fix.smem_len = bo->size;

	DBG("par=%p, %dx%d", fbi->par, fbi->var.xres, fbi->var.yres);
	DBG("allocated %dx%d fb", fb->width, fb->height);

	return 0;

fail:
	drm_framebuffer_remove(fb);
	return ret;
}
