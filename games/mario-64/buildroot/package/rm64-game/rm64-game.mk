################################################################################
#
# rm64-game
#
# Everything in one program, /usr/bin/rm64. See the repository's Makefile.
#
################################################################################

RM64_GAME_VERSION = 0.1
RM64_GAME_SITE = $(BR2_EXTERNAL_RASPBERRY_MARIO_64_PATH)/..
RM64_GAME_SITE_METHOD = local
RM64_GAME_LICENSE = GPL-2.0+ (src), CC0-1.0 (decomp), yours alone (the game's data)
RM64_GAME_REDISTRIBUTE = NO
RM64_GAME_DEPENDENCIES = libdrm alsa-lib
RM64_GAME_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS = \
	--exclude=/.buildroot --exclude='/output*' --exclude=/build --exclude='/build-*/' --exclude=/buildroot --exclude=/docs

define RM64_GAME_BUILD_CMDS
	$(MAKE) -C $(@D) B=$(@D)/build CROSS_COMPILE=$(TARGET_CROSS) CPU="-mcpu=cortex-a76" \
		HOST_CC="$(HOSTCC_NOCCACHE)" HOST_CXX="$(HOSTCXX_NOCCACHE)"
endef

define RM64_GAME_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/build/rm64 $(TARGET_DIR)/usr/bin/rm64
endef

$(eval $(generic-package))
