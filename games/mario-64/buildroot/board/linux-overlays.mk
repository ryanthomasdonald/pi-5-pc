################################################################################
#
# Build the Raspberry Pi device-tree overlays (.dtbo) from the *kernel* source
# rather than taking prebuilt ones from the rpi-firmware package, so that the
# overlays always match the kernel we ship.
#
################################################################################

ifeq ($(BR2_PACKAGE_RPI_FIRMWARE)$(BR2_LINUX_KERNEL),yy)

define RM64_LINUX_BUILD_OVERLAYS
	$(LINUX_MAKE_ENV) $(BR2_MAKE) $(LINUX_MAKE_FLAGS) -C $(@D) dtbs
endef
LINUX_POST_BUILD_HOOKS += RM64_LINUX_BUILD_OVERLAYS

define RM64_LINUX_INSTALL_OVERLAYS
	mkdir -p $(BINARIES_DIR)/rpi-firmware/overlays
	$(INSTALL) -m 0644 $(LINUX_ARCH_PATH)/boot/dts/overlays/*.dtbo \
		$(LINUX_ARCH_PATH)/boot/dts/overlays/overlay_map.dtb \
		$(BINARIES_DIR)/rpi-firmware/overlays/
endef
LINUX_POST_INSTALL_IMAGES_HOOKS += RM64_LINUX_INSTALL_OVERLAYS

endif
