// SPDX-License-Identifier: GPL-2.0-only
#include <linux/atomic.h>
#include <linux/backlight.h>
#include <linux/device.h>
#include <linux/delay.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/workqueue.h>
#include <drm/display/drm_dsc_helper.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_uapi.h>
#include <drm/drm_client.h>
#include <drm/drm_crtc.h>
#include <drm/drm_drv.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_managed.h>
#include <drm/drm_property.h>
#include <video/mipi_display.h>
#include "msm_drv.h"
#include "disp/dpu1/dpu_kms.h"
#include "stock-l3a-60.h"
#include "stock-mi-splash.h"

static bool replay_wake;
module_param(replay_wake, bool, 0400);
MODULE_PARM_DESC(replay_wake, "Repeat the stock sleep-out and display-on commands after the first frame");
static bool replay_frame;
module_param(replay_frame, bool, 0400);
MODULE_PARM_DESC(replay_frame, "Send DSC parameters and submit the existing test frame again");
static bool replay_stock;
module_param(replay_stock, bool, 0400);
MODULE_PARM_DESC(replay_stock, "Replay the stock L3A command table before submitting the test frame");
static bool hwc_blend_stages;
module_param(hwc_blend_stages, bool, 0400);
MODULE_PARM_DESC(hwc_blend_stages, "Advertise the SM8250 blend-stage count to the vendor composer");
static bool hwc_resources;
module_param(hwc_resources, bool, 0400);
MODULE_PARM_DESC(hwc_resources, "Advertise DRM formats and SM8250 bandwidth to the vendor composer");
static bool release_boot_plane;
module_param(release_boot_plane, bool, 0400);
MODULE_PARM_DESC(release_boot_plane, "Release the kernel test plane before Android starts");
static bool immediate_handoff;
module_param(immediate_handoff, bool, 0400);
static bool boot_splash = true;
module_param(boot_splash, bool, 0400);
MODULE_PARM_DESC(boot_splash, "Render stock Xiaomi MI splash on fb0 during early boot");
static unsigned int boot_splash_hold_ms = 6200;
module_param(boot_splash_hold_ms, uint, 0400);
MODULE_PARM_DESC(boot_splash_hold_ms, "Async hold duration (ms) before releasing boot plane for HWC");
static bool test_pattern;
module_param(test_pattern, bool, 0400);
MODULE_PARM_DESC(test_pattern, "Draw four reference colors in the linear framebuffer");
static unsigned int test_pattern_plane;
module_param(test_pattern_plane, uint, 0400);
MODULE_PARM_DESC(test_pattern_plane, "Scan out the linear reference on a specific DRM plane");
static bool compare_test_planes;
module_param(compare_test_planes, bool, 0400);
MODULE_PARM_DESC(compare_test_planes, "Compare the primary and alternate plane before Android starts");
static bool compare_buffer_import;
module_param(compare_buffer_import, bool, 0400);
MODULE_PARM_DESC(compare_buffer_import, "Compare native and imported linear buffers on the same plane");
static unsigned int compare_detail;
module_param(compare_detail, uint, 0400);
static bool compat_backlight;
module_param(compat_backlight, bool, 0400);
MODULE_PARM_DESC(compat_backlight, "Use the native Android brightness device name");
static bool keep_stock_decoder;
module_param(keep_stock_decoder, bool, 0400);
MODULE_PARM_DESC(keep_stock_decoder, "Keep the panel decoder state established by the stock command table");
static unsigned int start_delay_ms = 0;
module_param(start_delay_ms, uint, 0400);
MODULE_PARM_DESC(start_delay_ms, "Delay before touching the panel (0 ms; DSI is probed at ~0.8s before first-stage init)");
static unsigned int probe_wait_ms = 5000;
module_param(probe_wait_ms, uint, 0400);
MODULE_PARM_DESC(probe_wait_ms, "Maximum wait for the L3A DSI device to register");

static void psyche_read_panel(struct mipi_dsi_device *dsi, const char *name,
			     u8 opcode, size_t len)
{
	u8 data[16] = {};
	ssize_t ret;

	ret = mipi_dsi_dcs_read(dsi, opcode, data, len);
	if (ret < 0) {
		dev_info(&dsi->dev, "psyche panel link %s (%#x): error %zd\n",
			 name, opcode, ret);
		return;
	}
	dev_info(&dsi->dev, "psyche panel link %s (%#x): %zd/%zu [%*phN]\n",
		 name, opcode, ret, len, (int)min_t(size_t, ret, len), data);
}

static int psyche_move_test_plane(struct drm_atomic_state *state,
				  struct drm_crtc *crtc,
				  struct drm_plane_state *primary,
				  unsigned int plane_id,
				  struct drm_framebuffer *replacement)
{
	struct drm_plane_state *target;
	struct drm_plane *plane;
	int ret;

	drm_for_each_plane(plane, state->dev) {
		if (plane->base.id != plane_id || plane == crtc->primary)
			continue;
		target = drm_atomic_get_plane_state(state, plane);
		if (IS_ERR(target))
			return PTR_ERR(target);
		if (target->crtc || target->fb) {
			if (target->crtc != crtc || !target->fb || !replacement || primary->fb)
				return -EBUSY;
			drm_atomic_set_fb_for_plane(target, replacement);
			return 0;
		}
		if (primary->crtc != crtc || !primary->fb)
			return -ENOENT;
		ret = drm_atomic_set_crtc_for_plane(target, crtc);
		if (ret)
			return ret;
		drm_atomic_set_fb_for_plane(target, replacement ? replacement : primary->fb);
		target->crtc_x = primary->crtc_x;
		target->crtc_y = primary->crtc_y;
		target->crtc_w = primary->crtc_w;
		target->crtc_h = primary->crtc_h;
		target->src_x = primary->src_x;
		target->src_y = primary->src_y;
		target->src_w = primary->src_w;
		target->src_h = primary->src_h;
		return 0;
	}
	return -ENOENT;
}

static int psyche_commit_test_plane(struct drm_device *drm, bool release, unsigned int plane_id,
				    struct drm_framebuffer *replacement)
{
	struct drm_modeset_acquire_ctx locks;
	struct drm_atomic_state *state;
	struct drm_crtc_state *crtc_state;
	struct drm_crtc *crtc;
	int ret = -ENODEV;

	state = drm_atomic_state_alloc(drm);
	if (!state)
		return -ENOMEM;
	drm_modeset_acquire_init(&locks, 0);
	state->acquire_ctx = &locks;
retry:
	drm_for_each_crtc(crtc, drm) {
		if (!crtc->state->active)
			continue;
		crtc_state = drm_atomic_get_crtc_state(state, crtc);
		if (IS_ERR(crtc_state)) {
			ret = PTR_ERR(crtc_state);
			break;
		}
		ret = drm_atomic_add_affected_planes(state, crtc);
		if (ret)
			break;
		if (release || plane_id) {
			struct drm_plane_state *plane_state;

			plane_state = drm_atomic_get_plane_state(state, crtc->primary);
			if (IS_ERR(plane_state)) {
				ret = PTR_ERR(plane_state);
				break;
			}
			if (release && (plane_state->crtc != crtc || !plane_state->fb)) {
				ret = -ENOENT;
				break;
			}
			if (!release) {
				ret = psyche_move_test_plane(state, crtc, plane_state, plane_id, replacement);
				if (ret)
					break;
			}
			if (plane_state->crtc == crtc && plane_state->fb) {
				ret = drm_atomic_set_crtc_for_plane(plane_state, NULL);
				if (ret)
					break;
				drm_atomic_set_fb_for_plane(plane_state, NULL);
			}
		}
		crtc_state->planes_changed = true;
		ret = drm_atomic_commit(state);
		break;
	}
	if (ret == -EDEADLK) {
		drm_atomic_state_clear(state);
		ret = drm_modeset_backoff(&locks);
		if (!ret) {
			ret = -ENODEV;
			goto retry;
		}
	}
	drm_atomic_state_put(state);
	drm_modeset_drop_locks(&locks);
	drm_modeset_acquire_fini(&locks);
	return ret;
}

static int psyche_replay_stock_commands(struct mipi_dsi_device *dsi)
{
	const u8 *entry = stock_l3a_on_commands;
	const u8 *end = entry + sizeof(stock_l3a_on_commands);
	unsigned int count = 0;

	while (entry < end) {
		struct mipi_dsi_msg msg = {
			.channel = entry[2],
			.type = entry[0],
			.flags = MIPI_DSI_MSG_USE_LPM | entry[3],
			.tx_buf = entry + 7,
			.tx_len = (entry[5] << 8) | entry[6],
		};
		ssize_t ret = dsi->host->ops->transfer(dsi->host, &msg);

		if (ret < 0) {
			dev_warn(&dsi->dev, "psyche panel link stock packet %u DCS %#x failed: %zd\n",
				 count, entry[7], ret);
			return ret;
		}
		if (entry[4])
			msleep(entry[4]);
		entry += 7 + msg.tx_len;
		count++;
	}
	dev_info(&dsi->dev, "psyche panel link stock init sent %u packets\n", count);
	return 0;
}

static void psyche_read_stock_health(struct mipi_dsi_device *dsi)
{
	static const u8 page[] = { 0xff, 0xaa, 0x55, 0xa5, 0x81 };
	static const u8 offset[] = { 0x6f, 0x0f };
	static const u8 page_default[] = { 0xff, 0xaa, 0x55, 0xa5, 0x80 };
	static const u8 offset_default[] = { 0x6f, 0x00 };
	u8 status[18] = {};
	ssize_t ret;

	ret = mipi_dsi_dcs_write_buffer(dsi, page, sizeof(page));
	if (ret >= 0)
		ret = mipi_dsi_dcs_write_buffer(dsi, offset, sizeof(offset));
	if (ret >= 0)
		ret = mipi_dsi_dcs_read(dsi, 0x91, status, sizeof(status));
	if (ret == sizeof(status))
		dev_info(&dsi->dev, "psyche panel link stock status 0x91 [%*phN]\n",
			 (int)sizeof(status), status);
	else
		dev_info(&dsi->dev, "psyche panel link stock status 0x91 incomplete: %zd\n", ret);
	mipi_dsi_dcs_write_buffer(dsi, page_default, sizeof(page_default));
	mipi_dsi_dcs_write_buffer(dsi, offset_default, sizeof(offset_default));
}

static void psyche_release_crtc_blob(struct drm_device *drm, void *data)
{
	drm_property_blob_put(data);
}

static struct drm_property_blob *psyche_find_caps(struct drm_device *drm,
						struct drm_mode_object *obj,
						struct drm_property **property)
{
	struct drm_object_properties *props = obj->properties;
	unsigned int i;

	for (i = 0; i < props->count; i++) {
		struct drm_property *prop = props->properties[i];

		if (!strcmp(prop->name, "capabilities") && (prop->flags & DRM_MODE_PROP_BLOB)) {
			*property = prop;
			return drm_property_lookup_blob(drm, props->values[i]);
		}
	}
	return NULL;
}

static int psyche_replace_caps(struct drm_device *drm, struct drm_mode_object *obj,
			       struct drm_property *prop, const char *text)
{
	struct drm_property_blob *blob;
	int ret;

	if (!text)
		return -ENOMEM;
	blob = drm_property_create_blob(drm, strlen(text) + 1, text);
	if (IS_ERR(blob))
		return PTR_ERR(blob);
	ret = drmm_add_action_or_reset(drm, psyche_release_crtc_blob, blob);
	if (ret)
		return ret;
	return drm_object_property_set_value(obj, prop, blob->base.id);
}

static void psyche_advertise_blend_stages(struct msm_drm_private *priv)
{
	struct dpu_kms *kms = to_dpu_kms(priv->kms);
	struct drm_device *drm = priv->dev;
	struct drm_crtc *crtc;
	unsigned int stages = kms->catalog->caps->max_mixer_blendstages;
	unsigned int count = 0;

	drm_for_each_crtc(crtc, drm) {
		struct drm_property *prop;
		struct drm_property_blob *old_blob;
		char *text;

		old_blob = psyche_find_caps(drm, &crtc->base, &prop);
		if (!old_blob)
			continue;
		if (hwc_resources)
			text = kasprintf(GFP_KERNEL,
				"%.*smax_blendstages=%u\nmax_bandwidth_low=%llu\nmax_bandwidth_high=%llu\n",
				(int)old_blob->length, (char *)old_blob->data, stages,
				kms->catalog->perf->max_bw_low * 1000ULL,
				kms->catalog->perf->max_bw_high * 1000ULL);
		else
			text = kasprintf(GFP_KERNEL, "%.*smax_blendstages=%u\n",
					 (int)old_blob->length, (char *)old_blob->data, stages);
		drm_property_blob_put(old_blob);
		if (!psyche_replace_caps(drm, &crtc->base, prop, text))
			count++;
		kfree(text);
	}
	dev_info(drm->dev, "psyche panel link HWC max_blendstages=%u on %u CRTCs\n", stages, count);
}

static void psyche_advertise_pipe_resources(struct drm_device *drm)
{
	struct drm_plane *plane;
	unsigned int updated = 0;

	drm_for_each_plane(plane, drm) {
		struct drm_property_blob *old_blob;
		struct drm_property *prop;
		const char *settings;
		unsigned int i, j;
		size_t length, used;
		char *text;

		old_blob = psyche_find_caps(drm, &plane->base, &prop);
		if (!old_blob)
			continue;
		settings = memchr(old_blob->data, '\n', old_blob->length);
		if (!settings)
			goto put_blob;
		length = old_blob->length + 128 + plane->format_count * (plane->modifier_count + 1) * 24;
		text = kmalloc(length, GFP_KERNEL);
		if (!text)
			goto put_blob;
		used = scnprintf(text, length, "pixel_formats=");
		for (i = 0; i < plane->format_count; i++) {
			__le32 format = cpu_to_le32(plane->format_types[i]);

			used += scnprintf(text + used, length - used, "%s%.4s",
					  i ? " " : "", (char *)&format);
			for (j = 0; j < plane->modifier_count; j++) {
				u64 modifier = plane->modifiers[j];

				if (modifier >> 56 != DRM_FORMAT_MOD_VENDOR_QCOM ||
				    (plane->funcs->format_mod_supported &&
				     !plane->funcs->format_mod_supported(plane, plane->format_types[i], modifier)))
					continue;
				used += scnprintf(text + used, length - used, " %.4s/%llX/%llX",
						  (char *)&format, modifier >> 56,
						  modifier & GENMASK_ULL(55, 0));
			}
		}
		/* Stock psyche DT has 4400000/5300000 kB/s for all eight pipes. */
		scnprintf(text + used, length - used,
			  "%.*smax_per_pipe_bw=4400000000\nmax_per_pipe_bw_high=5300000000\n",
			  (int)(old_blob->length - (settings - (char *)old_blob->data)), settings);
		if (!psyche_replace_caps(drm, &plane->base, prop, text))
			updated++;
		kfree(text);
put_blob:
		drm_property_blob_put(old_blob);
	}
	dev_info(drm->dev, "psyche panel link HWC formats and bandwidth on %u planes\n", updated);
}

static void psyche_draw_boot_splash(struct drm_device *drm)
{
	struct iosys_map map[DRM_FORMAT_MAX_PLANES] = {};
	struct iosys_map data[DRM_FORMAT_MAX_PLANES] = {};
	struct drm_framebuffer *fb = NULL;
	struct drm_crtc *crtc;
	const u8 *src = stock_mi_splash_rle;
	const u8 *end = src + sizeof(stock_mi_splash_rle);
	unsigned int total_px = PSYCHE_SPLASH_WIDTH * PSYCHE_SPLASH_HEIGHT;
	unsigned int px = 0;
	int ret;

	drm_for_each_crtc(crtc, drm) {
		if (crtc->state->active && crtc->primary->state->fb) {
			fb = crtc->primary->state->fb;
			break;
		}
	}
	if (!fb || fb->format->format != DRM_FORMAT_XRGB8888 ||
	    fb->modifier != DRM_FORMAT_MOD_LINEAR ||
	    fb->width < PSYCHE_SPLASH_WIDTH || fb->height < PSYCHE_SPLASH_HEIGHT)
		return;

	ret = drm_gem_fb_vmap(fb, map, data);
	if (ret) {
		dev_warn(drm->dev, "psyche panel link boot splash map: %d\n", ret);
		return;
	}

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

			if (!data[0].is_iomem) {
				u32 *row = data[0].vaddr + y * fb->pitches[0] + x * sizeof(u32);
				unsigned int i;

				if (pixel == 0xff000000U && span >= 4) {
					for (i = 0; i < span; i++)
						row[i] = 0xff000000U;
				} else {
					for (i = 0; i < span; i++)
						row[i] = pixel;
				}
			} else {
				unsigned int i;

				for (i = 0; i < span; i++)
					iosys_map_wr(&data[0],
						     y * fb->pitches[0] + (x + i) * sizeof(u32),
						     u32, pixel);
			}
			px += span;
			cnt -= span;
		}
	}

	wmb();
	drm_gem_fb_vunmap(fb, map);
	dev_info(drm->dev, "psyche panel link drew stock MI splash %ux%u (%u px)\n",
		 fb->width, fb->height, px);
}

static struct drm_device *psyche_release_drm;
static atomic_t psyche_release_done = ATOMIC_INIT(1);
static void psyche_release_work_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(psyche_release_work, psyche_release_work_fn);

static void psyche_do_release_boot_plane(void)
{
	struct drm_device *drm;
	int ret;

	if (atomic_xchg(&psyche_release_done, 1))
		return;
	drm = psyche_release_drm;
	psyche_release_drm = NULL;
	if (!drm)
		return;
	ret = psyche_commit_test_plane(drm, true, 0, NULL);
	dev_info(drm->dev, "psyche panel link async release boot plane: %d\n", ret);
	drm_dev_put(drm);
}

static void psyche_release_work_fn(struct work_struct *work)
{
	psyche_do_release_boot_plane();
}

static int psyche_release_now_set(const char *val, const struct kernel_param *kp)
{
	cancel_delayed_work_sync(&psyche_release_work);
	psyche_do_release_boot_plane();
	return 0;
}

static const struct kernel_param_ops psyche_release_now_ops = {
	.set = psyche_release_now_set,
};
module_param_cb(release_now, &psyche_release_now_ops, NULL, 0200);
MODULE_PARM_DESC(release_now, "Write 1 to release the boot splash plane immediately");

static void psyche_draw_test_pattern(struct drm_device *drm, bool alternate)
{
	const u32 colors[4] = { alternate ? 0xffffff00 : 0xffff0000,
				0xff00ff00, 0xff0000ff, 0xffffffff };
	struct iosys_map map[DRM_FORMAT_MAX_PLANES] = {};
	struct iosys_map data[DRM_FORMAT_MAX_PLANES] = {};
	struct drm_framebuffer *fb = NULL;
	struct drm_crtc *crtc;
	unsigned int x, y;
	int ret;

	drm_for_each_crtc(crtc, drm) {
		if (crtc->state->active && crtc->primary->state->fb) {
			fb = crtc->primary->state->fb;
			break;
		}
	}
	if (!fb || fb->format->format != DRM_FORMAT_XRGB8888 ||
	    fb->modifier != DRM_FORMAT_MOD_LINEAR)
		return;
	ret = drm_gem_fb_vmap(fb, map, data);
	if (ret) {
		dev_warn(drm->dev, "psyche panel link test pattern map: %d\n", ret);
		return;
	}
	if (!data[0].is_iomem) {
		for (y = 0; y < fb->height; y++) {
			u32 *row = data[0].vaddr + y * fb->pitches[0];
			unsigned int bottom = (y >= fb->height / 2) * 2;

			for (x = 0; x < fb->width; x++) {
				if (y < 32 || y >= fb->height - 32)
					row[x] = (x & 32) ? 0xffffffff : 0xff000000;
				else
					row[x] = colors[bottom + (x >= fb->width / 2)];
			}
		}
		dev_info(drm->dev, "psyche panel link drew XR24 linear pattern %ux%u pitch=%u\n",
			 fb->width, fb->height, fb->pitches[0]);
	}
	drm_gem_fb_vunmap(fb, map);
}

static int psyche_fill_comparison(struct drm_framebuffer *fb, struct dma_buf *dmabuf, bool alternate)
{
	const u32 colors[] = { alternate || compare_detail ? 0xff00ffff : 0xff0000ff,
			       0xff00ff00, 0xffff0000, 0xffffffff };
	struct iosys_map map[DRM_FORMAT_MAX_PLANES] = {};
	struct iosys_map data[DRM_FORMAT_MAX_PLANES] = {};
	unsigned int x, y;
	int ret;

	if (dmabuf) {
		ret = dma_buf_begin_cpu_access(dmabuf, DMA_TO_DEVICE);
		if (ret)
			return ret;
		ret = dma_buf_vmap_unlocked(dmabuf, &map[0]);
		data[0] = map[0];
	} else {
		ret = drm_gem_fb_vmap(fb, map, data);
	}
	if (ret)
		goto end_access;

	for (y = 0; y < fb->height; y++) {
		for (x = 0; x < fb->width; x++) {
			u32 pixel = colors[2 * (y >= fb->height / 2) + (x >= 540)];
			if (compare_detail == 2 && alternate) {
				u32 shade;

				if (y < 800)
					shade = (y / 80 & 1) ? 224 : 32;
				else if (y < 1600)
					shade = (x / 90 & 1) ? 224 : 32;
				else
					shade = min(x, 1079U) * 255 / 1079;
				if ((y >= 792 && y < 800) || (y >= 1592 && y < 1600))
					shade = 255;
				pixel = 0xff000000 | (shade * 0x010101u);
			} else if (compare_detail == 1 && alternate) {
				u32 shade = 64 + (x + y) % 192;
				u32 noise = (x * 0x125ac9u) ^ (y * 0x105d21u) ^ (x * y * 257u);

				pixel = 0xff000000 | (pixel & (shade * 0x010101u));
				if (x % 540 >= 110 && x % 540 < 430 && y % 1200 >= 220 && y % 1200 < 980)
					pixel = 0xff000000 | (noise & 0xffffff);
				if (x % 180 < 8 || y % 240 < 8)
					pixel = 0xffffffff;
			}

			if (y < 32 || y >= fb->height - 32)
				pixel = (x & 32) ? 0xffffffff : 0xff000000;
			iosys_map_wr(&data[0], y * fb->pitches[0] + x * sizeof(pixel), u32, pixel);
		}
	}
	wmb();
	if (dmabuf)
		dma_buf_vunmap_unlocked(dmabuf, &map[0]);
	else
		drm_gem_fb_vunmap(fb, map);

end_access:
	if (dmabuf) {
		int end_ret = dma_buf_end_cpu_access(dmabuf, DMA_TO_DEVICE);

		if (!ret)
			ret = end_ret;
	}
	return ret;
}

static struct drm_framebuffer *psyche_comparison_fb(struct drm_device *drm, bool alternate)
{
	struct drm_mode_fb_cmd2 mode = {
		.width = 1088, .height = 2400, .pixel_format = DRM_FORMAT_ABGR8888,
		.pitches = { 4352 },
	};
	struct drm_client_dev client = {};
	struct drm_framebuffer *fb;
	struct dma_buf *dmabuf = NULL;
	int ret;

	ret = drm_client_init(drm, &client, "psyche-pattern", NULL);
	if (ret)
		return ERR_PTR(ret);
	if (alternate && !compare_detail) {
		struct drm_gem_object *obj;
		struct dma_heap *heap = dma_heap_find("system");

		if (!heap) {
			ret = -ENODEV;
			goto release_client;
		}
		dmabuf = dma_heap_buffer_alloc(heap, PAGE_ALIGN(mode.height * mode.pitches[0]),
					     O_RDWR | O_CLOEXEC, 0);
		dma_heap_put(heap);
		if (IS_ERR(dmabuf)) {
			ret = PTR_ERR(dmabuf);
			goto release_client;
		}
		obj = drm->driver->gem_prime_import(drm, dmabuf);
		if (IS_ERR(obj)) {
			ret = PTR_ERR(obj);
			goto release_buffer;
		}
		ret = drm_gem_handle_create(client.file, obj, &mode.handles[0]);
		drm_gem_object_put(obj);
	} else {
		struct drm_mode_create_dumb dumb = { .width = 1088, .height = 2400, .bpp = 32 };

		ret = drm->driver->dumb_create(client.file, drm, &dumb);
		if (!ret && dumb.pitch != mode.pitches[0])
			ret = -EINVAL;
		mode.handles[0] = dumb.handle;
	}
	if (ret)
		goto release_buffer;
	fb = drm->mode_config.funcs->fb_create(drm, client.file,
					      drm_format_info(mode.pixel_format), &mode);
	if (IS_ERR(fb)) {
		ret = PTR_ERR(fb);
		goto release_buffer;
	}
	ret = psyche_fill_comparison(fb, dmabuf, alternate);
	if (ret)
		drm_framebuffer_put(fb);
	if (dmabuf)
		dma_buf_put(dmabuf);
	drm_client_release(&client);
	return ret ? ERR_PTR(ret) : fb;

release_buffer:
	if (dmabuf)
		dma_buf_put(dmabuf);
release_client:
	drm_client_release(&client);
	return ERR_PTR(ret);
}

static int psyche_commit_comparison(struct drm_device *drm, bool imported)
{
	struct drm_framebuffer *fb = psyche_comparison_fb(drm, imported);
	int ret;

	if (IS_ERR(fb))
		return PTR_ERR(fb);
	ret = psyche_commit_test_plane(drm, false, test_pattern_plane, fb);
	drm_framebuffer_put(fb);
	return ret;
}

static void psyche_panel_resend_frame(struct mipi_dsi_device *dsi)
{
	struct drm_dsc_picture_parameter_set pps;
	struct msm_drm_private *priv;
	struct platform_device *pdev;
	struct device_node *node;
	unsigned long flags;
	int ret;

	if (!dsi->dsc)
		return;
	if (replay_stock && keep_stock_decoder) {
		dev_info(&dsi->dev, "psyche panel link kept stock decoder state after command replay\n");
	} else {
		drm_dsc_pps_payload_pack(&pps, dsi->dsc);
		ret = mipi_dsi_picture_parameter_set(dsi, &pps);
		dev_info(&dsi->dev, "psyche panel link replay PPS: %d\n", ret);
		if (ret)
			return;
	}
	if (!replay_stock) {
		ret = mipi_dsi_compression_mode(dsi, true);
		dev_info(&dsi->dev, "psyche panel link replay compression enable: %d\n", ret);
		if (ret)
			return;
	}
	psyche_read_panel(dsi, "compression after enable", MIPI_DCS_GET_COMPRESSION_MODE, 1);
	flags = dsi->mode_flags;
	if (replay_stock)
		dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;
	ret = mipi_dsi_dcs_set_display_brightness_large(dsi, boot_splash ? 0x600 : 0x133);
	dsi->mode_flags = flags;
	dev_info(&dsi->dev, "psyche panel link replay stock brightness: %d\n", ret);
	psyche_read_panel(dsi, "brightness after wake", MIPI_DCS_GET_DISPLAY_BRIGHTNESS, 2);

	node = of_find_compatible_node(NULL, NULL, "qcom,sm8250-dpu");
	if (!node)
		return;
	pdev = of_find_device_by_node(node);
	of_node_put(node);
	if (!pdev)
		return;
	priv = platform_get_drvdata(pdev);
	if (priv && priv->dev) {
		if (hwc_blend_stages)
			psyche_advertise_blend_stages(priv);
		if (hwc_resources)
			psyche_advertise_pipe_resources(priv->dev);
		if (test_pattern)
			psyche_draw_test_pattern(priv->dev, false);
		else if (boot_splash && !compare_buffer_import && !compare_test_planes)
			psyche_draw_boot_splash(priv->dev);
		if (compare_buffer_import)
			ret = psyche_commit_comparison(priv->dev, false);
		else
			ret = psyche_commit_test_plane(priv->dev, false,
						       compare_test_planes ? 0 : test_pattern_plane, NULL);
		dev_info(&dsi->dev, "psyche panel link replay frame commit: %d\n", ret);
		if (!ret) {
			msleep(85);
			/* Stock L3A uses delay_until_first_frame: re-apply HS brightness post PP_DONE */
			if (boot_splash) {
				flags = dsi->mode_flags;
				dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;
				mipi_dsi_dcs_set_display_brightness_large(dsi, 0x600);
				dsi->mode_flags = flags;
			}
			psyche_read_panel(dsi, "checksum after replay", MIPI_DCS_GET_IMAGE_CHECKSUM_RGB, 3);
			if (replay_stock)
				psyche_read_stock_health(dsi);
			if (compare_buffer_import) {
				msleep(compare_detail ? 16000 : 10000);
				ret = psyche_commit_comparison(priv->dev, true);
				dev_info(&dsi->dev, "psyche panel link %s AB24 plane %u commit: %d\n",
					 compare_detail ? "detail" : "imported", test_pattern_plane, ret);
			} else if (compare_test_planes) {
				msleep(8000);
				psyche_draw_test_pattern(priv->dev, true);
				ret = psyche_commit_test_plane(priv->dev, false, test_pattern_plane, NULL);
				dev_info(&dsi->dev, "psyche panel link alternate plane %u commit: %d\n",
					 test_pattern_plane, ret);
			} else if (release_boot_plane) {
				if (boot_splash && boot_splash_hold_ms) {
					drm_dev_get(priv->dev);
					psyche_release_drm = priv->dev;
					atomic_set(&psyche_release_done, 0);
					schedule_delayed_work(&psyche_release_work,
							      msecs_to_jiffies(boot_splash_hold_ms));
					dev_info(&dsi->dev, "psyche panel link holding MI splash for %u ms\n",
						 boot_splash_hold_ms);
				} else {
					if (!immediate_handoff)
						msleep(3000);
					ret = psyche_commit_test_plane(priv->dev, true, 0, NULL);
					dev_info(&dsi->dev, "psyche panel link release boot test plane: %d\n", ret);
				}
			}
		}
	}
	put_device(&pdev->dev);
}

static int __init psyche_panel_link_init(void)
{
	struct device_node *node;
	struct mipi_dsi_device *dsi = NULL;
	unsigned int waited = 0;

	/*
	 * Round 2a: loaded from Android first-stage modules.load instead of the
	 * color17-display-hold wrapper. A failing module_init would make first-stage
	 * init LOG(FATAL) and reboot, so never fail: warn and stay inert instead.
	 */
	if (!of_machine_is_compatible("xiaomi,psyche")) {
		pr_info("psyche panel link: not a psyche board, inert\n");
		return 0;
	}
	/* display-hold slept 2 s before loading this module; keep the proven timing */
	if (start_delay_ms)
		msleep(start_delay_ms);
	node = of_find_compatible_node(NULL, NULL, "xiaomi,psyche-l3a-42-02-0a");
	if (!node) {
		pr_warn("psyche panel link: no L3A panel node, inert\n");
		return 0;
	}
	while (!(dsi = of_find_mipi_dsi_device_by_node(node)) && waited < probe_wait_ms) {
		msleep(100);
		waited += 100;
	}
	of_node_put(node);
	if (!dsi) {
		pr_warn("psyche panel link: L3A DSI device absent after %u ms, inert\n", waited);
		return 0;
	}
	if (waited)
		dev_info(&dsi->dev, "psyche panel link: DSI device appeared after %u ms\n", waited);

	/* Invoked before Android starts, after the built-in panel probe. */
	if (compat_backlight) {
		struct backlight_device *backlight;

		backlight = backlight_device_get_by_name(dev_name(&dsi->dev));
		if (backlight) {
			int ret = device_rename(&backlight->dev, "panel0-backlight");

			dev_info(&dsi->dev, "psyche panel link rename backlight: %d\n", ret);
			put_device(&backlight->dev);
		} else {
			dev_warn(&dsi->dev, "psyche panel link could not find backlight to rename\n");
		}
	}
	psyche_read_panel(dsi, "power", MIPI_DCS_GET_POWER_MODE, 1);
	psyche_read_panel(dsi, "compression", MIPI_DCS_GET_COMPRESSION_MODE, 1);
	psyche_read_panel(dsi, "brightness", MIPI_DCS_GET_DISPLAY_BRIGHTNESS, 2);
	psyche_read_panel(dsi, "DSI error count", MIPI_DCS_GET_ERROR_COUNT_ON_DSI, 1);
	psyche_read_panel(dsi, "image checksum RGB", MIPI_DCS_GET_IMAGE_CHECKSUM_RGB, 3);
	psyche_read_panel(dsi, "PPS prefix", MIPI_DCS_READ_PPS_START, 16);
	if (replay_stock) {
		u8 power_mode = 0;
		ssize_t pm_ret = mipi_dsi_dcs_read(dsi, MIPI_DCS_GET_POWER_MODE,
						   &power_mode, 1);

		if (pm_ret == 1 && power_mode == 0x9c && boot_splash &&
		    !test_pattern && !compare_buffer_import && !compare_test_planes &&
		    !release_boot_plane) {
			struct device_node *dpu_node =
				of_find_compatible_node(NULL, NULL, "qcom,sm8250-dpu");
			unsigned long flags = dsi->mode_flags;

			u8 bl[2] = {};
			ssize_t bl_ret = mipi_dsi_dcs_read(dsi, MIPI_DCS_GET_DISPLAY_BRIGHTNESS,
							   bl, sizeof(bl));
			u16 cur_bl = (bl_ret == sizeof(bl)) ? (((u16)bl[0] << 8) | bl[1]) : 0;

			dev_info(&dsi->dev,
				 "psyche panel link: panel already awake (0x9c, bl=%u), skipping redundant stock replay\n",
				 cur_bl);
			if (!cur_bl) {
				dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;
				mipi_dsi_dcs_set_display_brightness_large(dsi, 0x600);
				dsi->mode_flags = flags;
			}
			if (dpu_node) {
				struct platform_device *dpu_pdev = of_find_device_by_node(dpu_node);

				of_node_put(dpu_node);
				if (dpu_pdev) {
					struct msm_drm_private *priv = platform_get_drvdata(dpu_pdev);

					if (priv && priv->dev) {
						if (hwc_blend_stages)
							psyche_advertise_blend_stages(priv);
						if (hwc_resources)
							psyche_advertise_pipe_resources(priv->dev);
					}
					put_device(&dpu_pdev->dev);
				}
			}
		} else {
			int ret = psyche_replay_stock_commands(dsi);

			psyche_read_panel(dsi, "power after stock init", MIPI_DCS_GET_POWER_MODE, 1);
			if (!ret) {
				psyche_panel_resend_frame(dsi);
			} else {
				struct device_node *dpu_node =
					of_find_compatible_node(NULL, NULL, "qcom,sm8250-dpu");

				if (dpu_node) {
					struct platform_device *dpu_pdev = of_find_device_by_node(dpu_node);

					of_node_put(dpu_node);
					if (dpu_pdev) {
						struct msm_drm_private *priv = platform_get_drvdata(dpu_pdev);

						if (priv && priv->dev) {
							if (hwc_blend_stages)
								psyche_advertise_blend_stages(priv);
							if (hwc_resources)
								psyche_advertise_pipe_resources(priv->dev);
						}
						put_device(&dpu_pdev->dev);
					}
				}
			}
		}
	} else if (replay_wake) {
		int ret;

		ret = mipi_dsi_dcs_exit_sleep_mode(dsi);
		dev_info(&dsi->dev, "psyche panel link replay sleep-out: %d\n", ret);
		msleep(85);
		psyche_read_panel(dsi, "power after sleep-out", MIPI_DCS_GET_POWER_MODE, 1);
		ret = mipi_dsi_dcs_set_display_on(dsi);
		dev_info(&dsi->dev, "psyche panel link replay display-on: %d\n", ret);
		msleep(25);
		psyche_read_panel(dsi, "power after display-on", MIPI_DCS_GET_POWER_MODE, 1);
		psyche_read_panel(dsi, "compression after wake", MIPI_DCS_GET_COMPRESSION_MODE, 1);
		if (replay_frame)
			psyche_panel_resend_frame(dsi);
	}
	put_device(&dsi->dev);
	return 0;
}
module_init(psyche_panel_link_init);
MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("DMA_BUF");
MODULE_DESCRIPTION("Xiaomi 12X panel link diagnostic");
