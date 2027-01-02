#!/usr/bin/env bash
# The kernel for test/emulate.py: the image's own (same source, same settings), with
# the emulator's display, card reader and bus built in. After scripts/build.sh; needs its output.
set -euo pipefail
OUT="${RM64_OUTPUT:-$(cd "$(dirname "$0")/.." && pwd)/output}"
SRC="$(ls -d "${OUT}"/build/linux-custom 2>/dev/null || ls -d "${OUT}"/build/linux-[0-9a-f]*/ | head -n 1)"
KERNEL="${OUT}/test-kernel"
mkdir -p "${KERNEL}"
exec 9> "${KERNEL}/lock"
flock 9		# (one at a time: they share the folder)
# (copied once for each kernel: a new copy means compiling nearly all of it again)
if ! cmp -s "${SRC%/}/.config" "${KERNEL}/copied.config"; then
	rsync -a --delete "${SRC%/}/" "${KERNEL}/src/"
	cp "${SRC%/}/.config" "${KERNEL}/copied.config"
fi
cd "${KERNEL}/src"
scripts/config -e PCI_HOST_GENERIC -e MMC_SDHCI_PCI -e USB_XHCI_PCI -e VIRTIO_MENU -e VIRTIO \
	-e VIRTIO_PCI -e DRM -e DRM_VIRTIO_GPU -e DRM_VIRTIO_GPU_KMS -e UHID -e INPUT_UINPUT -e USB_HID -e HID_GENERIC \
	-e GPIO_PL061 -e SOUND -e SND -e SND_USB_AUDIO --set-str LOCALVERSION "$(sed -n 's/^CONFIG_LOCALVERSION="\(.*\)"/\1/p' .config)"
make ARCH=arm64 CROSS_COMPILE="${OUT}/host/bin/aarch64-linux-" olddefconfig > /dev/null
grep -E '^CONFIG_(PCI_HOST_GENERIC|MMC_SDHCI_PCI|DRM_VIRTIO_GPU|USB_XHCI_PCI)=y' .config
make ARCH=arm64 CROSS_COMPILE="${OUT}/host/bin/aarch64-linux-" -j"$(nproc)" Image > "${KERNEL}/build.log" 2>&1 \
	|| { tail -n 20 "${KERNEL}/build.log"; exit 1; }
cp arch/arm64/boot/Image "${KERNEL}/Image"
echo "${KERNEL}/Image"
