# disks.sh - which disk is which, for the hub's scripts (". /usr/share/hub/disks.sh"). As
# hub/common/disks.c.

# The disk the hub runs from: "mmcblk0" or "nvme0n1".
root_disk() {
	d=$(readlink -f "/sys/dev/block/$(mountpoint -d /)")
	[ -e "$d/partition" ] && d=${d%/*}
	echo "${d##*/}"
}
# An SSD that it doesn't run from.
ssd_disk() {
	for d in /sys/block/nvme*n*; do
		[ -e "$d" ] && [ "${d##*/}" != "$(root_disk)" ] && echo "${d##*/}" && return
	done
	return 1
}
# The USB sticks, all of them.
stick_disks() {
	for d in /sys/block/sd*; do
		[ -e "$d" ] || continue
		case $(readlink -f "$d") in */usb*) ;; *) continue ;; esac
		[ "${d##*/}" != "$(root_disk)" ] && echo "${d##*/}"
	done
}
