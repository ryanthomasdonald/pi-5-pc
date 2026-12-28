include $(sort $(wildcard $(BR2_EXTERNAL_PI_HUB_PATH)/package/*/*.mk))

# The hub's changes to DOOM's own programs (patches/doom), after Buildroot has copied the
# sources. (It leaves files that are newer than the original: on a rebuild those are the
# patched ones, so the original comes first.)
define HUB_PATCH_DOOM_LOADER
	rsync -a $(RDOOM_LOADER_SITE)/loader/ $(@D)/loader/
	patch -d $(@D) -p2 -s -N --no-backup-if-mismatch -i \
		$(BR2_EXTERNAL_PI_HUB_PATH)/patches/doom/0001-menu-quit-to-the-hub.patch
endef
RDOOM_LOADER_POST_RSYNC_HOOKS += HUB_PATCH_DOOM_LOADER
