include $(sort $(wildcard $(BR2_EXTERNAL_PI_HUB_PATH)/package/*/*.mk))

################################################################################
#
# The hub's changes to the games (patches/), after Buildroot has copied their
# sources: DOOM's menu gets a way out, all three tell the front of the case how the
# game goes (common/hub_status.h), Quake and Half-Life have HD sizes, and the Pi's
# display chip shows Quake's and DOOM's pictures as well (common/hub_chip.h). Quake
# is drawn on all cores (patches/quake/r_jobs.c), in 32-bit colour. Half-Life doesn't stop for bullet
# marks any more, its menus only draw what changed, their letters are smooth, and what
# glows or fades is drawn strip by strip, in the cores' own caches.
#
# (Buildroot leaves files that are newer than the original: on a rebuild those are the
# patched ones, so the originals come first.)
#
################################################################################

# $(call hub-patch,PACKAGE,STRIP,PATCH,FILES IT CHANGES)
define hub-patch
	$(foreach f,$(4),cp $($(1)_SITE)/$(f) $(@D)/$(f)$(sep))
	patch -d $(@D) -p$(2) -s -N --no-backup-if-mismatch \
		-i $(BR2_EXTERNAL_PI_HUB_PATH)/patches/$(3)
endef
HUB_STATUS_H = $(BR2_EXTERNAL_PI_HUB_PATH)/common/hub_status.h
HUB_CHIP_H = $(BR2_EXTERNAL_PI_HUB_PATH)/common/hub_chip.h

# The system font (common/font.txt) for their statistics as well: $(call hub-font,THE HARDWARE LAYER'S FOLDER)
define hub-font
	cp $(BR2_EXTERNAL_PI_HUB_PATH)/common/font.h $(@D)/$(1)/hub_font.h
	patch -d $(@D)/$(1) -p1 -s -N --no-backup-if-mismatch \
		-i $(BR2_EXTERNAL_PI_HUB_PATH)/patches/all/0001-the-hubs-font.patch
endef

define HUB_PATCH_DOOM_LOADER
	$(call hub-patch,RDOOM_LOADER,2,doom/0001-menu-quit-to-the-hub.patch,loader/loader.c)
	$(call hub-patch,RDOOM_LOADER,2,doom/0005-play-with-the-standalone-image.patch,loader/lan.h loader/lobby.c)
endef
RDOOM_LOADER_POST_RSYNC_HOOKS += HUB_PATCH_DOOM_LOADER

define HUB_PATCH_DOOM
	$(call hub-font,platform)
	$(call hub-patch,RDOOM_DOOM,3,doom/0003-tell-the-hub.patch,i_video_rdoom.c)
	$(call hub-patch,RDOOM_DOOM,1,doom/0004-the-display-chip.patch,)
	cp $(HUB_STATUS_H) $(@D)/
	cp $(HUB_CHIP_H) $(@D)/platform/
endef
RDOOM_DOOM_POST_RSYNC_HOOKS += HUB_PATCH_DOOM

define HUB_PATCH_QUAKE
	$(call hub-font,platform)
	$(call hub-patch,RQUAKE_QUAKE,2,quake/0001-tell-the-hub.patch,cd_rquake.c vid_rquake.c)
	$(call hub-patch,RQUAKE_QUAKE,1,quake/0003-hd.patch,\
		d_iface.h d_scan.c d_sky.c draw.c r_main.c r_shared.h screen.c)
	$(call hub-patch,RQUAKE_QUAKE,1,quake/0004-all-cores.patch,\
		Makefile.rquake d_edge.c d_local.h d_part.c d_polyse.c d_sprite.c d_surf.c \
		d_vars.c model.c quakedef.h r_aclip.c r_alias.c r_edge.c r_local.h r_surf.c)
	$(call hub-patch,RQUAKE_QUAKE,1,quake/0005-particles.patch,d_modech.c)
	$(call hub-patch,RQUAKE_QUAKE,1,quake/0006-colors.patch,\
		cl_parse.c cl_tent.c client.h d_fill.c d_init.c d_zpoint.c r_misc.c render.h \
		sys_rquake.c vid.h view.c)
	$(call hub-patch,RQUAKE_QUAKE,1,quake/0007-save-in-the-background.patch,host_cmd.c menu.c sys.h)
	cp $(foreach f,r_jobs.c r_jobs.h slow_rquake.c slow_rquake.h,$(BR2_EXTERNAL_PI_HUB_PATH)/patches/quake/$(f)) $(@D)/
	cp $(HUB_STATUS_H) $(@D)/
	cp $(HUB_CHIP_H) $(@D)/platform/
endef
RQUAKE_QUAKE_POST_RSYNC_HOOKS += HUB_PATCH_QUAKE

define HUB_PATCH_HALF_LIFE
	$(call hub-font,engine/platform/rpi/hw)
	rm -f $(@D)/engine/platform/rpi/hub_rpi.c
	$(call hub-patch,RHL_ENGINE,2,half-life/0001-tell-the-hub.patch,\
		engine/client/parse/cl_parse.c engine/platform/rpi/rpi.h engine/platform/rpi/vid_rpi.c)
	$(call hub-patch,RHL_ENGINE,1,half-life/0003-hd.patch,)
	$(call hub-patch,RHL_ENGINE,1,half-life/0004-marks-and-menus.patch,\
		engine/client/cl_tent.c filesystem/dir.c ref/soft/r_draw.c ref/soft/r_glblit.c \
		ref/soft/r_image.c ref/soft/r_local.h ref/soft/r_spans.c)
	$(call hub-patch,RHL_ENGINE,1,half-life/0005-strips.patch,\
		engine/platform/rpi/slow_rpi.c ref/soft/r_main.c ref/soft/r_misc.c)
	$(call hub-patch,RHL_ENGINE,1,half-life/0006-sharp-hud.patch,\
		engine/client/client.h engine/client/dll_int/cl_game.c)
	$(call hub-patch,RHL_ENGINE,1,half-life/0007-digits-and-cursor.patch,engine/platform/rpi/in_rpi.c)
	$(call hub-patch,RHL_ENGINE,1,half-life/0008-shorter-level-changes.patch,\
		engine/common/mod_bmodel.c engine/server/sv_init.c)
	cp $(HUB_STATUS_H) $(@D)/engine/platform/rpi/
endef
RHL_ENGINE_POST_RSYNC_HOOKS += HUB_PATCH_HALF_LIFE
