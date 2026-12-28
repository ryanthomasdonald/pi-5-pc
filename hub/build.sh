#!/usr/bin/env bash
# Build the game hub's SD card image, for the Raspberry Pi 5.
#
#   hub/build.sh                  configure (first run) and build
#   HUB_RELEASE=1 hub/build.sh    the release image: no login, SSH or debug tools
#   hub/build.sh menuconfig       any Buildroot make target
#   hub/build.sh hub-menu-rebuild all
#                                 rebuild after changing hub/menu (Buildroot copies
#                                 local sources once); rdoom-doom, rdoom-loader,
#                                 rquake-quake, rhl-engine for the games
#
# The games are in games/, as git submodules (fetched here if they aren't there yet).
# Buildroot is downloaded into .buildroot/ (or HUB_BUILDROOT=its folder) and builds into
# output-hub/. The result is output-hub/images/sdcard.img.
set -euo pipefail

BR_VERSION=2026.08.2
BR_SHA256=bc9497c8e3a734c277e541e2f7fcf9a6275dc92f75bd2f753b05981c54be8705

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BR_DIR="${HUB_BUILDROOT:-${ROOT}/.buildroot/buildroot-${BR_VERSION}}"
CONFIG="${ROOT}/hub/configs/pi_hub_pi5_defconfig"
FRAGMENT=/dev/null
OUT="${HUB_OUTPUT:-${ROOT}/output-hub}"
if [ "${HUB_RELEASE:-0}" = 1 ]; then
	FRAGMENT="${ROOT}/hub/configs/release.fragment"
	OUT="${HUB_OUTPUT:-${ROOT}/output-hub-release}"
fi

for g in doom quake half-life; do
	if [ ! -e "${ROOT}/games/${g}/buildroot/external.desc" ]; then
		git -C "${ROOT}" submodule update --init --depth 1 "games/${g}"
	fi
done

if [ ! -d "${BR_DIR}" ]; then
	mkdir -p "${ROOT}/.buildroot"
	tarball="${ROOT}/.buildroot/buildroot-${BR_VERSION}.tar.xz"
	echo ">>> Downloading Buildroot ${BR_VERSION}"
	curl -fL -o "${tarball}" "https://buildroot.org/downloads/buildroot-${BR_VERSION}.tar.xz"
	echo "${BR_SHA256}  ${tarball}" | sha256sum -c -
	tar -C "${ROOT}/.buildroot" -xf "${tarball}"
	rm -f "${tarball}"
fi

export BR2_DL_DIR="${BR2_DL_DIR:-${ROOT}/.buildroot/dl}"
EXTERNAL="${ROOT}/games/doom/buildroot:${ROOT}/games/quake/buildroot"
EXTERNAL="${EXTERNAL}:${ROOT}/games/half-life/buildroot:${ROOT}/hub"
make_br() { make -C "${BR_DIR}" O="${OUT}" BR2_EXTERNAL="${EXTERNAL}" "$@"; }

# (Re)apply the configuration on the first run and whenever it changes. (This discards
# local 'menuconfig' edits.)
mkdir -p "${OUT}"
cat "${CONFIG}" "${FRAGMENT}" > "${OUT}/hub_defconfig.new"
if [ -f "${OUT}/.config" ] && cmp -s "${OUT}/hub_defconfig.new" "${OUT}/hub_defconfig"; then
	rm -f "${OUT}/hub_defconfig.new"
else
	mv -f "${OUT}/hub_defconfig.new" "${OUT}/hub_defconfig"
	make_br defconfig BR2_DEFCONFIG="${OUT}/hub_defconfig"
fi

make_br "$@"
[ $# -gt 0 ] || printf '\n>>> Done: %s\n' "${OUT}/images/sdcard.img"
