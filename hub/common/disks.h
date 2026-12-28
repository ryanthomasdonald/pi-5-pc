/* disks.h - which disk the hub runs from, and which others there are. */
#ifndef HUB_DISKS_H
#define HUB_DISKS_H

typedef enum { DISK_ROOT, DISK_SSD, DISK_STICK } disk_kind;

/* The name ("nvme0n1", "sda", "mmcblk0") of the disk the system runs from; of an SSD that it
 * doesn't run from; or of a USB stick, the same. 0 on success, -1 if there is none. */
int disk_find(disk_kind kind, char name[32]);

#endif
