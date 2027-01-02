include $(sort $(wildcard $(BR2_EXTERNAL_PI_HUB_PATH)/package/*/*.mk))

################################################################################
#
# The hub's changes to the games (patches/), after Buildroot has copied their sources:
# DOOM's menu gets a way out, and all three tell the front of the case how the game goes
# (common/hub_status.h; Mario 64 does so by itself). Half-Life's and Mario 64's statistics get the
# hub's font (DOOM and Quake have it).
# All else that was changed here once is in the games themselves now. Their launchers'
# few lines: board/post-build.sh.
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

define HUB_PATCH_DOOM_LOADER
	$(call hub-patch,RDOOM_LOADER,2,doom/0001-menu-quit-to-the-hub.patch,loader/loader.c)
endef
RDOOM_LOADER_POST_RSYNC_HOOKS += HUB_PATCH_DOOM_LOADER

define HUB_PATCH_DOOM
	$(call hub-patch,RDOOM_DOOM,3,doom/0003-tell-the-hub.patch,i_video_rdoom.c)
	cp $(HUB_STATUS_H) $(@D)/
endef
RDOOM_DOOM_POST_RSYNC_HOOKS += HUB_PATCH_DOOM

define HUB_PATCH_QUAKE
	$(call hub-patch,RQUAKE_QUAKE,2,quake/0001-tell-the-hub.patch,cd_rquake.c vid_rquake.c)
	cp $(HUB_STATUS_H) $(@D)/
endef
RQUAKE_QUAKE_POST_RSYNC_HOOKS += HUB_PATCH_QUAKE

define HUB_PATCH_HALF_LIFE
	cp $(BR2_EXTERNAL_PI_HUB_PATH)/common/font.h $(@D)/engine/platform/rpi/hw/hub_font.h
	patch -d $(@D)/engine/platform/rpi/hw -p1 -s -N --no-backup-if-mismatch \
		-i $(BR2_EXTERNAL_PI_HUB_PATH)/patches/half-life/0003-the-hubs-font.patch
	rm -f $(@D)/engine/platform/rpi/hub_rpi.c
	$(call hub-patch,RHL_ENGINE,2,half-life/0001-tell-the-hub.patch,\
		engine/client/parse/cl_parse.c engine/platform/rpi/rpi.h engine/platform/rpi/vid_rpi.c)
	cp $(HUB_STATUS_H) $(@D)/engine/platform/rpi/
endef
RHL_ENGINE_POST_RSYNC_HOOKS += HUB_PATCH_HALF_LIFE

define HUB_PATCH_MARIO_64
	cp $(BR2_EXTERNAL_PI_HUB_PATH)/common/font.h $(@D)/src/platform/hub_font.h
	cp $(RM64_GAME_SITE)/src/platform/stats.c $(@D)/src/platform/stats.c
	patch -d $(@D)/src/platform -p1 -s -N --no-backup-if-mismatch \
		-i $(BR2_EXTERNAL_PI_HUB_PATH)/patches/half-life/0003-the-hubs-font.patch
endef
RM64_GAME_POST_RSYNC_HOOKS += HUB_PATCH_MARIO_64
