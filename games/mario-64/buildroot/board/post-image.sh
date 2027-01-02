#!/bin/bash
# Assembles sdcard.img: the boot partition (FAT32, "MARIO64": what the Pi starts from,
# rm64.env and the Saves folder) and the root filesystem (ext4).
set -euo pipefail

BOARD="$(cd "$(dirname "$0")" && pwd)"
CFG="${BINARIES_DIR}/genimage.cfg"
TMP="${BUILD_DIR}/genimage.tmp"

# (Buildroot copies these once, and not again when they change)
cp "${BOARD}/config.txt" "${BOARD}/cmdline.txt" "${BINARIES_DIR}/rpi-firmware/"
rm -rf "${BINARIES_DIR}/Saves"
cp -r "${BOARD}/bootfs/Saves" "${BOARD}/bootfs/rm64.env" "${BINARIES_DIR}/"

{
	printf 'image boot.vfat {\n\tvfat {\n\t\tlabel = "MARIO64"\n\t\tfiles = {\n'
	for f in "${BINARIES_DIR}"/*.dtb "${BINARIES_DIR}"/rpi-firmware/* "${BINARIES_DIR}"/{Image,rm64.env,Saves}; do
		printf '\t\t\t"%s",\n' "${f#"${BINARIES_DIR}/"}"
	done
	cat <<'EOF'
		}
	}
	size = 256M
}

image sdcard.img {
	hdimage {
	}
	partition boot {
		partition-type = 0xC
		bootable = "true"
		image = "boot.vfat"
	}
	partition rootfs {
		partition-type = 0x83
		image = "rootfs.ext4"
	}
}
EOF
} > "${CFG}"

ROOTPATH_TMP="$(mktemp -d)"
trap 'rm -rf "${ROOTPATH_TMP}"' EXIT
rm -rf "${TMP}"
genimage --rootpath "${ROOTPATH_TMP}" --tmppath "${TMP}" --inputpath "${BINARIES_DIR}" \
	--outputpath "${BINARIES_DIR}" --config "${CFG}"
echo "post-image: your cartridge's data is in this image: keep it to yourself"
