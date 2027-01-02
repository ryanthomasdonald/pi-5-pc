#!/usr/bin/env bash
# Build the Raspberry Mario 64 SD card image, for the Raspberry Pi 5.
#
#   scripts/build.sh                 configure (first run) and build
#   RM64_RELEASE=1 scripts/build.sh  the release image: no login, network or debug tools
#   scripts/build.sh menuconfig      any Buildroot make target
#   scripts/build.sh rm64-game-rebuild all
#                                    rebuild after changing src/ or patches/ (Buildroot
#                                    copies local sources once)
#
# Your own game first: Super Mario 64, North America, as baserom.us.z64 in this folder.
# Its data is in the image then: for yourself, never to share.
#
# Buildroot is downloaded into .buildroot/ (or RM64_BUILDROOT=its folder; downloads: BR2_DL_DIR)
# and builds into output/. The result is output/images/sdcard.img.
set -euo pipefail

BR_VERSION=2026.08.2
BR_SHA256=bc9497c8e3a734c277e541e2f7fcf9a6275dc92f75bd2f753b05981c54be8705

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BR_DIR="${RM64_BUILDROOT:-${ROOT}/.buildroot/buildroot-${BR_VERSION}}"
OUT="${RM64_OUTPUT:-${ROOT}/output}"
FRAGMENT=/dev/null
if [ "${RM64_RELEASE:-0}" = 1 ]; then
	FRAGMENT="${ROOT}/buildroot/configs/release.fragment"
	OUT="${RM64_OUTPUT:-${ROOT}/output-release}"
fi

if [ ! -f "${ROOT}/baserom.us.z64" ]; then
	echo "Put your Super Mario 64 (North America, .z64) here first: ${ROOT}/baserom.us.z64" >&2
	exit 1
fi
if [ ! -e "${ROOT}/decomp/Makefile" ]; then
	(cd "${ROOT}" && git submodule update --init --depth 1 decomp)
fi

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
make_br() { make -C "${BR_DIR}" O="${OUT}" BR2_EXTERNAL="${ROOT}/buildroot" "$@"; }

# (Re)apply the configuration on the first run and whenever it changes. (This discards
# local 'menuconfig' edits.)
mkdir -p "${OUT}"
cat "${ROOT}/buildroot/configs/raspberry_mario_64_pi5_defconfig" "${FRAGMENT}" > "${OUT}/rm64_defconfig.new"
if [ -f "${OUT}/.config" ] && cmp -s "${OUT}/rm64_defconfig.new" "${OUT}/rm64_defconfig"; then
	rm -f "${OUT}/rm64_defconfig.new"
else
	mv -f "${OUT}/rm64_defconfig.new" "${OUT}/rm64_defconfig"
	make_br defconfig BR2_DEFCONFIG="${OUT}/rm64_defconfig"
fi

make_br "$@"
[ $# -gt 0 ] || printf '\n>>> Done: %s\n' "${OUT}/images/sdcard.img"
