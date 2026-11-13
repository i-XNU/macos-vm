#!/usr/bin/env bash

set -Eeuo pipefail

# Our QEMU board loads the restore image into guest memory and records its
# address and size in the device tree under /chosen/memory-map/RAMDisk.
# XNU exposes that memory disk as md0.

[[ $# -ne 2 ]] && { echo "Usage: $ ramdisk.sh <ramdisk> <extracted-dir> " >&2; exit 1; }

RAMDISK=$1
OUTPUT_DIR=$2

#unzip -jo $IPSW $RAMDISK -d $OUTPUT_DIR

#ipsw --no-color img4 im4p extract "$OUTPUT_DIR/$RAMDISK" --output $OUTPUT_DIR/usercode_ramdisk.img

# NOTE: Use hidutil instead on macOS.

IMG=$OUTPUT_DIR/usercode_ramdisk.img
SIZE=$(stat -c %s $OUTPUT_DIR/usercode41)

# Edit the restore image on disk (HFS+ only)
#LIBGUESTFS_BACKEND=direct guestfish --rw --format=raw -a $OUTPUT_DIR/usercode_ramdisk.img \
#  run : mount-vfs rw hfsplus /dev/sda / \
#  : upload $OUTPUT_DIR/usercode41 /bin/usercode41 \
#  : chmod 0755 /bin/usercode41 \
#  : umount-all

ipsw --no-color img4 im4p extract "$OUTPUT_DIR/$RAMDISK" --output $IMG

# Edit the restore image on disk (HFS+ and APFS)
truncate -s "%$SIZE" "$IMG"
SKIP=$(( $(stat -c %s "$IMG") / SIZE ))
cat $OUTPUT_DIR/usercode41 >> "$IMG"
truncate -s %16384 "$IMG"

echo "SIZE=$SIZE SKIP=$SKIP"

echo "Successfully build a RAM disk for macOS at $OUTPUT_DIR/usercode-ramdisk.img"

echo "Run these lines on the guest to execute the user code:
/sbin/mount_tmpfs -s 16m /private/var/tmp
cd /private/var/tmp
dd if=/dev/rmd0 of=usercode41 bs=$SIZE skip=$SKIP count=1
chmod 0755 usercode41
./usercode41"
