#!/bin/sh
# Hub post-build: runs after all packages are installed into ${TARGET_DIR}, before the
# root filesystem image is made. Adds what the games' own images add around their
# packages: launchers, built-in files, versions.
set -eu

HUB="$(cd "$(dirname "$0")/.." && pwd)"
GAMES="$(cd "${HUB}/../games" && pwd)"
common() { echo "${GAMES}/$1/buildroot/board/common"; }
MARIO="${GAMES}/n64/mario-64"

# Where the data drive goes, and where the games look (hub-launch)
mkdir -p "${TARGET_DIR}/data" "${TARGET_DIR}/boot"
# The root filesystem is never made writable (see inittab).
sed -i 's|^/dev/root\([[:space:]]*/[[:space:]]*ext2[[:space:]]*\)rw,|/dev/root\1ro,|' \
	"${TARGET_DIR}/etc/fstab"
# Services that would write to it, and that a game machine doesn't need: the random seed
# file (the Pi has a hardware RNG) and cron.
rm -f "${TARGET_DIR}/etc/init.d/S01seedrng" "${TARGET_DIR}/etc/init.d/S50crond"

# The games' launchers, as they are in their repositories...
for f in doom/usr/bin/rdoom-launch doom/usr/sbin/rdoom-data doom/usr/sbin/rdoom-net \
	quake/usr/bin/rquake-launch quake/usr/sbin/rquake-net half-life/usr/bin/rhl-launch half-life/usr/bin/rhl-coldplug; do
	install -D -m 0755 "$(common "${f%%/*}")/rootfs-overlay/${f#*/}" "${TARGET_DIR}/${f#*/}"
done
for f in usr/bin/rm64-launch usr/bin/rm64-coldplug; do
	install -D -m 0755 "${MARIO}/buildroot/board/rootfs-overlay/${f}" "${TARGET_DIR}/${f}"
done
# ...but for a few lines
for p in doom quake half-life; do
	patch -d "${TARGET_DIR}" -p5 -s -N --no-backup-if-mismatch \
		-i "${HUB}/patches/${p}/0002-scripts-run-from-the-hub.patch"
done

# KEY=value lines on standard input replace those settings in a file.
set_in() {
	while IFS= read -r line; do
		grep -q "^${line%%=*}=" "$1" || { echo "post-build: no ${line%%=*} in $1" >&2; exit 1; }
		sed -i "s|^${line%%=*}=.*|${line}|" "$1"
	done
}

# DOOM's built-in files: the shareware episode, the small soundfont, its default settings
SHARE="${TARGET_DIR}/usr/share/hub"
rm -rf "${SHARE}/doom" "${SHARE}/data"
mkdir -p "${SHARE}/doom" "${SHARE}/data"
cp "${GAMES}/doom/WADs/doom1.wad" "${GAMES}/doom/SoundFonts/TimGM6mb.sf2" \
	"${GAMES}/doom/SoundFonts/COPYING.TimGM6mb" "$(common doom)/bootfs/rdoom.env" "${SHARE}/doom/"
grep '^[A-Z]' "${GAMES}/doom/buildroot/board/pi5/rdoom.env" | set_in "${SHARE}/doom/rdoom.env"

# What hub-data puts on a new data drive: a folder for each game, their settings, the hub's, a README
D="${SHARE}/data"
mkdir -p "${D}/DOOM/WADs" "${D}/DOOM/SoundFonts" "${D}/Quake/CD" "${D}/Half-Life"
cp "${HUB}/board/data/README.txt" "${HUB}/board/data/hub.env" "${D}/"
cp "$(common quake)/bootfs/rquake.env" "${D}/Quake/"
cp "$(common half-life)/bootfs/rhl.env" "${D}/Half-Life/"
echo 'RQUAKE_AUDIO_CARD=auto' | set_in "${D}/Quake/rquake.env"	# (the Pi 5 has no jack)
# (empty: half the screen each way, in its own shape, until one picks another size in the menu)
echo 'RQUAKE_VIDMODE=' | set_in "${D}/Quake/rquake.env"
grep '^[A-Z]' "${GAMES}/half-life/buildroot/board/pi5/rhl.env" | set_in "${D}/Half-Life/rhl.env"

# (Mario 64 may not be in this image: hub/build.sh)
if [ -e "${TARGET_DIR}/usr/share/rm64/rm64.parts" ]; then
	mkdir -p "${D}/Mario-64"
	cp "${MARIO}/buildroot/board/bootfs/rm64.env" "${D}/Mario-64/"
fi

# Versions: the hub's, and the games' (their launchers look for theirs)
version() {	# version FOLDER: "v1.0.0 2026", or the commit
	echo "$(git -C "$1" describe --tags --always --dirty 2>/dev/null || echo unknown)" \
		"$(git -C "$1" log -1 --format=%cd --date=format:%Y 2>/dev/null || date +%Y)"
}
version "${HUB}" > "${TARGET_DIR}/etc/hub-version"
version "${GAMES}/doom" > "${TARGET_DIR}/etc/rdoom-version"
version "${GAMES}/quake" > "${TARGET_DIR}/etc/rquake-version"
version "${GAMES}/half-life" > "${TARGET_DIR}/etc/rhl-version"
version "${GAMES}/n64" > "${TARGET_DIR}/etc/rm64-version"
# "Release" to these means no login on the TV when the game is quit: back to the menu
echo hub > "${TARGET_DIR}/etc/rquake-release"
echo hub > "${TARGET_DIR}/etc/rhl-release"

# (and so does DOOM's)
echo hub > "${TARGET_DIR}/etc/rdoom-release"
# The network is the hub's (usr/sbin/hub-net), which starts and stops SSH as well.
rm -f "${TARGET_DIR}/etc/network/interfaces"
if [ -e "${TARGET_DIR}/etc/init.d/S50dropbear" ]; then
	mv "${TARGET_DIR}/etc/init.d/S50dropbear" "${SHARE}/ssh"
fi
# Of the Wi-Fi chips' firmware, what the Pi 5's needs
find "${TARGET_DIR}/lib/firmware/brcm" "${TARGET_DIR}/lib/firmware/cypress" \
	\( -type f -o -type l \) ! -name '*43455*' -delete

# A release image has no login (configs/release.fragment)
if ! grep -q '^BR2_TARGET_ENABLE_ROOT_LOGIN=y' "${BR2_CONFIG}"; then
	sed -i '/::respawn:\/sbin\/getty /d' "${TARGET_DIR}/etc/inittab"
fi
