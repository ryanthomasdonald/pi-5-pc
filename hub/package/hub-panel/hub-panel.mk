################################################################################
#
# hub-panel
#
################################################################################

HUB_PANEL_VERSION = 0.1
HUB_PANEL_SITE = $(BR2_EXTERNAL_PI_HUB_PATH)/panel
HUB_PANEL_SITE_METHOD = local
HUB_PANEL_LICENSE = GPL-2.0+
HUB_PANEL_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS = --exclude='/build'

define HUB_PANEL_COPY_SHARED
	rsync -a --delete $(BR2_EXTERNAL_PI_HUB_PATH)/common/ $(@D)/common/
endef
HUB_PANEL_POST_RSYNC_HOOKS += HUB_PANEL_COPY_SHARED

define HUB_PANEL_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(TARGET_CONFIGURE_OPTS) \
		$(MAKE) -C $(@D) COMMON=common BUILD=build
endef

define HUB_PANEL_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/build/hub-panel $(TARGET_DIR)/usr/bin/hub-panel
endef

$(eval $(generic-package))
