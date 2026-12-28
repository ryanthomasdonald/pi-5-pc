include $(sort $(wildcard $(BR2_EXTERNAL_PI_HUB_PATH)/package/*/*.mk))

# The hub's changes to DOOM's own programs (patches/doom): Buildroot copies the
# sources anew before each build of a package, and then runs this.
define HUB_PATCH_DOOM_LOADER
	patch -d $(@D) -p2 -s -N --no-backup-if-mismatch -i \
		$(BR2_EXTERNAL_PI_HUB_PATH)/patches/doom/0001-menu-quit-to-the-hub.patch
endef
RDOOM_LOADER_POST_RSYNC_HOOKS += HUB_PATCH_DOOM_LOADER
