#!/bin/sh
# Runs after all packages are installed into ${TARGET_DIR}, before the root filesystem
# is made.
set -eu

# The FAT drive (settings, saves) is at /boot, read-only but for the moment that something is
# written. The root filesystem is never written to.
mkdir -p "${TARGET_DIR}/boot"
sed -i '/^\/dev\/mmcblk0p1/d' "${TARGET_DIR}/etc/fstab"
echo '/dev/mmcblk0p1	/boot	vfat	ro,noatime,flush,umask=022	0	0' >> "${TARGET_DIR}/etc/fstab"
sed -i 's|^/dev/root\([[:space:]]*/[[:space:]]*ext2[[:space:]]*\)rw,|/dev/root\1ro,|' "${TARGET_DIR}/etc/fstab"

# Would write to it, and aren't needed: the random seed file (the Pi has a hardware RNG), cron.
rm -f "${TARGET_DIR}/etc/init.d/S01seedrng" "${TARGET_DIR}/etc/init.d/S50crond"
# Started by inittab, beside the game
if [ -e "${TARGET_DIR}/etc/init.d/S40network" ]; then
	mv "${TARGET_DIR}/etc/init.d/S40network" "${TARGET_DIR}/etc/init.d/network"
fi

git -C "$(dirname "$0")" describe --tags --always --dirty > "${TARGET_DIR}/etc/rm64-version" 2>/dev/null \
	|| echo unknown > "${TARGET_DIR}/etc/rm64-version"

# A release image has no login and no network (configs/release.fragment)
if ! grep -q '^BR2_TARGET_ENABLE_ROOT_LOGIN=y' "${BR2_CONFIG}"; then
	sed -i '/::respawn:\/sbin\/getty /d; /::once:\/etc\/init.d\/network/d' "${TARGET_DIR}/etc/inittab"
fi
