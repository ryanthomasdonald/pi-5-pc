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
# The data drive is mounted with "flush": what a game saves is on the disk at once. But the kernel then
# waits 0.1 s after each file, 7 minutes for Half-Life's: not while many are copied (hub-copy
# sees to it itself that they get there).
quick_drive() {	# quick_drive PARTITION FOLDER: to be written, without it
	if [ "$(awk -v m="$2" '$2 == m { t = $3 } END { print t }' /proc/mounts)" = vfat ]; then
		for try in 1 2 3; do	# (hub-panel may just be looking there)
			umount "$2" && break
			sleep 0.3
		done
		mountpoint -q "$2" || mount -t vfat -o rw,noatime,umask=022 "$1" "$2" && return
	fi
	mountpoint -q "$2" || mount -t vfat -o ro,noatime,flush,umask=022 "$1" "$2"
	mount -o remount,rw "$2"
}
usual_drive() {	# usual_drive PARTITION FOLDER: read-only, and with it, as rdoom-data mounts it
	sync
	if grep " $2 vfat " /proc/mounts | grep -qv '[, ]flush'; then
		umount "$2"
	fi
	mountpoint -q "$2" || mount -t vfat -o ro,noatime,flush,umask=022 "$1" "$2"
	mount -o remount,ro "$2"
}
# The USB sticks, all of them.
stick_disks() {
	for d in /sys/block/sd*; do
		[ -e "$d" ] || continue
		case $(readlink -f "$d") in */usb*) ;; *) continue ;; esac
		[ "${d##*/}" != "$(root_disk)" ] && echo "${d##*/}"
	done
}
