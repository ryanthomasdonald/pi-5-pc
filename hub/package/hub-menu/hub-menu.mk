################################################################################
#
# hub-menu
#
################################################################################

HUB_MENU_VERSION = 0.1
HUB_MENU_SITE = $(BR2_EXTERNAL_PI_HUB_PATH)/menu
HUB_MENU_SITE_METHOD = local
HUB_MENU_LICENSE = GPL-2.0+
HUB_MENU_DEPENDENCIES = libdrm host-pkgconf
HUB_MENU_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS = --exclude='/build-*'

# (the hardware layer is Raspberry Half-Life's; hub-setup and hub-settings draw with the menu's screen.c)
define HUB_MENU_COPY_SHARED
	rsync -a --delete $(BR2_EXTERNAL_RASPBERRY_HALF_LIFE_PATH)/../src/platform/ $(@D)/platform/
	rsync -a --delete $(BR2_EXTERNAL_PI_HUB_PATH)/common/ $(@D)/common/
	rsync -a --delete --exclude='/build*' $(BR2_EXTERNAL_PI_HUB_PATH)/setup/ $(@D)/setup/
endef
HUB_MENU_POST_RSYNC_HOOKS += HUB_MENU_COPY_SHARED

define HUB_MENU_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(TARGET_CONFIGURE_OPTS) \
		PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" \
		$(MAKE) -C $(@D) VIDEO=drm PLATFORM=platform COMMON=common BUILD=build
	$(TARGET_MAKE_ENV) $(TARGET_CONFIGURE_OPTS) \
		PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" \
		$(MAKE) -C $(@D)/setup VIDEO=drm PLATFORM=../platform COMMON=../common MENU=.. BUILD=build
endef

define HUB_MENU_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/build/hub-menu $(TARGET_DIR)/usr/bin/hub-menu
	$(INSTALL) -m 0755 $(@D)/setup/build/hub-setup $(@D)/setup/build/hub-settings $(@D)/setup/build/hub-copy \
		$(@D)/setup/build/hub-clone $(TARGET_DIR)/usr/bin/
	mkdir -p $(TARGET_DIR)/usr/share/hub/menu
	$(INSTALL) -m 0644 $(@D)/art/*.pgm $(TARGET_DIR)/usr/share/hub/menu/
endef

$(eval $(generic-package))
