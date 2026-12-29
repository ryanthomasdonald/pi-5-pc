#!/bin/bash
# Hub post-image: assembles the boot partition and sdcard.img.
#
# Boot (FAT32, HUBBOOT): the firmware's settings, kernel, device trees, overlays.
# Root (ext4): the Buildroot root filesystem.
# (The rest of the card becomes HUBDATA on the first start: usr/sbin/hub-data. It starts at
# 1 GiB whatever is before it, so a newer image leaves it be: these two must end before.)
set -euo pipefail

GENIMAGE_CFG="${BINARIES_DIR}/genimage.cfg"
GENIMAGE_TMP="${BUILD_DIR}/genimage.tmp"
BOARD="$(cd "$(dirname "$0")" && pwd)"

# (Buildroot's rpi-firmware package copies these once, and not again when they change)
cp "${BOARD}/config.txt" "${BOARD}/cmdline.txt" "${BINARIES_DIR}/rpi-firmware/"
# The hub's own overlay, for PWM fans in the case (dtc: the kernel's)
"${HOST_DIR}/bin/dtc" -@ -I dts -O dtb -o "${BINARIES_DIR}/rpi-firmware/overlays/hub-rear-fans.dtbo" \
	"${BOARD}/hub-rear-fans-overlay.dts"

{
	printf 'image boot.vfat {\n\tvfat {\n\t\tlabel = "HUBBOOT"\n\t\tfiles = {\n'
	for f in "${BINARIES_DIR}"/*.dtb "${BINARIES_DIR}"/rpi-firmware/* "${BINARIES_DIR}/Image"; do
		printf '\t\t\t"%s",\n' "${f#"${BINARIES_DIR}/"}"
	done
	cat <<'EOF'
		}
	}
	size = 256M
}

image sdcard.img {
	hdimage {
		# (its id: cmdline.txt says to start from the disk with this one, whether that is
		# an SD card or an SSD. hub-clone gives a copy another one.)
		disk-signature = 0x48554231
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
} > "${GENIMAGE_CFG}"

trap 'rm -rf "${ROOTPATH_TMP}"' EXIT
ROOTPATH_TMP="$(mktemp -d)"
rm -rf "${GENIMAGE_TMP}"
genimage --rootpath "${ROOTPATH_TMP}" --tmppath "${GENIMAGE_TMP}" --inputpath "${BINARIES_DIR}" \
	--outputpath "${BINARIES_DIR}" --config "${GENIMAGE_CFG}"

size=$(stat -c %s "${BINARIES_DIR}/sdcard.img")
if [ "${size}" -gt $((1024 * 1024 * 1024)) ]; then
	echo "post-image: sdcard.img is over 1 GiB: HUBDATA would move, and cards lose theirs" >&2
	exit 1
fi
