# Xiaomi 12X (psyche) stock L3A command replay + vendor-composer DRM caps link.
# Proven in the 6.18 desktop baseline (loaded by color17-display-hold there); Round 2a
# loads it from first-stage modules.load with options from modules.options.
obj-m := psyche_panel_link.o
ccflags-y += -I$(srctree)/drivers/gpu/drm/msm
ccflags-y += -I$(objtree)/drivers/gpu/drm/msm/generated
