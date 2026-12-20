#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 4 ]] && { echo "Usage: $ ipsw.sh <Mac-ID> <macOS> <.ipsw> <output-dir>" >&2; exit 1; }

EMSG="error:"

MAC_ID=$1
MACOS_VERSION=$2
IPSW=$3
OUTPUT_DIR=${4%/}
SYSTEM='' SPTM_ID=''

if [[ ! -f "$IPSW" || "${IPSW,,}" != *.ipsw ]]; then
  echo "$EMSG Unrecognized IPSW: $IPSW" >&2; exit 1;
fi

case "$MAC_ID","$MACOS_VERSION" in
  Macmini9,1,11.0.1)
    BOARD_CONFIG=J274AP  BOARD_ID=0x22
    KERNELCACHE=mac13g TYPE=t8103
  ;;
  MacBookPro18,3,12.0.1)
    BOARD_CONFIG=J314sAP BOARD_ID=0x08
    KERNELCACHE=mac13j TYPE=t6000
  ;;
  MacBookPro18,1,12.0.1)
    BOARD_CONFIG=J316sAP BOARD_ID=0x0A
    KERNELCACHE=mac13j TYPE=t6000
  ;;
  MacBookPro18,4,12.0.1)
    BOARD_CONFIG=J314cAP BOARD_ID=0x08
    KERNELCACHE=mac13j TYPE=t6001
  ;;
  MacBookPro18,2,12.0.1)
    BOARD_CONFIG=J316cAP BOARD_ID=0x0A
    KERNELCACHE=mac13j TYPE=t6001
  ;;
  Mac13,1,12.3)
    BOARD_CONFIG=J375cAP BOARD_ID=0x04
    KERNELCACHE=mac13j TYPE=t6001
  ;;
  Mac13,2,12.3)
    BOARD_CONFIG=J375dAP BOARD_ID=0x0C
    KERNELCACHE=mac13j TYPE=t6002
  ;;
  Mac14,2,12.4)
    BOARD_CONFIG=J413AP  BOARD_ID=0x28
    KERNELCACHE=mac14g TYPE=t8112
  ;;
  Mac14,7,12.4)
    BOARD_CONFIG=J493AP  BOARD_ID=0x2A
    KERNELCACHE=mac14g TYPE=t8112
  ;;
  Mac14,3,13.2)
    BOARD_CONFIG=J473AP  BOARD_ID=0x24
    KERNELCACHE=mac14g
  ;;
  Mac14,9,13.2)
    BOARD_CONFIG=J414sAP BOARD_ID=0x04
    KERNELCACHE=mac14j
  ;;
  Mac14,10,13.2)
    BOARD_CONFIG=J416sAP BOARD_ID=0x06
    KERNELCACHE=mac14j
  ;;
  Mac14,12,13.2)
    BOARD_CONFIG=J474sAP BOARD_ID=0x02
    KERNELCACHE=mac14j
  ;;
  Mac14,5,13.2)
    BOARD_CONFIG=J414cAP BOARD_ID=0x04
    KERNELCACHE=mac14j
  ;;
  Mac14,6,13.2)
    BOARD_CONFIG=J416cAP BOARD_ID=0x06
    KERNELCACHE=mac14j
  ;;
  Mac14,13,13.4)
    BOARD_CONFIG=J475cAP BOARD_ID=0x0A
    KERNELCACHE=mac14j
  ;;
  Mac14,14,13.4)
    BOARD_CONFIG=J475dAP BOARD_ID=0x0A
    KERNELCACHE=mac14j
  ;;
  Mac15,3,14.1)
    BOARD_CONFIG=J504AP  BOARD_ID=0x22
    KERNELCACHE=mac15g
  ;;
  Mac15,12,14.4)
    BOARD_CONFIG=J613AP  BOARD_ID=0x30
    KERNELCACHE=mac15g
  ;;
  Mac15,13,14.4)
    BOARD_CONFIG=J615AP  BOARD_ID=0x32
    KERNELCACHE=mac15g
  ;;
  Mac15,6,14.1)
    BOARD_CONFIG=J514sAP BOARD_ID=0x04
    KERNELCACHE=mac15s
  ;;
  Mac15,7,14.1)
    BOARD_CONFIG=J516sAP BOARD_ID=0x06
    KERNELCACHE=mac15s
  ;;
  Mac15,8,14.1)
    BOARD_CONFIG=J514cAP BOARD_ID=0x44
    KERNELCACHE=mac15j
  ;;
  Mac15,9,14.1)
    BOARD_CONFIG=J516cAP BOARD_ID=0x46
    KERNELCACHE=mac15j
  ;;
  Mac15,10,14.1)
    BOARD_CONFIG=J514mAP BOARD_ID=0x44
    KERNELCACHE=mac15j
  ;;
  Mac15,11,14.1)
    BOARD_CONFIG=J516mAP BOARD_ID=0x46
    KERNELCACHE=mac15j
  ;;
  Mac15,14,15.3.2)
    BOARD_CONFIG=J575dAP BOARD_ID=0x44
    KERNELCACHE=mac15j
  ;;
  Mac16,10,15.1)
    BOARD_CONFIG=J773gAP BOARD_ID=0x2A
    KERNELCACHE=mac16g SPTM_ID=t8132
  ;;
  Mac16,1,15.1)
    BOARD_CONFIG=J604AP  BOARD_ID=0x22
    KERNELCACHE=mac16g SPTM_ID=t8132
  ;;
  Mac16,12,15.3.2)
    BOARD_CONFIG=J713AP  BOARD_ID=0x2C
    KERNELCACHE=mac16g SPTM_ID=t8132
  ;;
  Mac16,13,15.3.2)
    BOARD_CONFIG=J715AP  BOARD_ID=0x2E
    KERNELCACHE=mac16g SPTM_ID=t8132
  ;;
  Mac16,11,15.1)
    BOARD_CONFIG=J773sAP BOARD_ID=0x02
    KERNELCACHE=mac16j SPTM_ID=t6041
  ;;
  Mac16,8,15.1)
    BOARD_CONFIG=J614sAP BOARD_ID=0x04
    KERNELCACHE=mac16j SPTM_ID=t6041
  ;;
  Mac16,7,15.1)
    BOARD_CONFIG=J616sAP BOARD_ID=0x06
    KERNELCACHE=mac16j SPTM_ID=t6041
  ;;
  Mac16,6,15.1)
    BOARD_CONFIG=J614cAP BOARD_ID=0x04
    KERNELCACHE=mac16j SPTM_ID=t6041
  ;;
  Mac16,5,15.1)
    BOARD_CONFIG=J616cAP BOARD_ID=0x06
    KERNELCACHE=mac16j SPTM_ID=t6041
  ;;
  Mac16,9,15.3.2)
    BOARD_CONFIG=J575cAP BOARD_ID=0x02
    KERNELCACHE=mac16j SPTM_ID=t6041
  ;;
  Mac17,2,26.0.1)
    BOARD_CONFIG=J704AP  BOARD_ID=0x22
    KERNELCACHE=mac17g SPTM_ID=t8142
  ;;
  Mac17,3,26.3.1)
    BOARD_CONFIG=J813AP  BOARD_ID=0x24
    KERNELCACHE=mac17g SPTM_ID=t8142
  ;;
  Mac17,4,26.3.1)
    BOARD_CONFIG=J815AP  BOARD_ID=0x26
    KERNELCACHE=mac17g SPTM_ID=t8142
  ;;
  Mac17,16,27.0)
    BOARD_CONFIG=J873sAP BOARD_ID=0x02
    KERNELCACHE=mac17j SPTM_ID=t6050
  ;;
  Mac17,9,26.3.1)
    BOARD_CONFIG=J714sAP BOARD_ID=0x08
    KERNELCACHE=mac17j SPTM_ID=t6050
  ;;
  Mac17,8,26.3.1)
    BOARD_CONFIG=J716sAP BOARD_ID=0x0C
    KERNELCACHE=mac17j SPTM_ID=t6050
  ;;
  Mac17,14,27.0)
    BOARD_CONFIG=J775cAP BOARD_ID=0x10
    KERNELCACHE=mac17j SPTM_ID=t6050
  ;;
  Mac17,7,26.3.1)
    BOARD_CONFIG=J714cAP BOARD_ID=0x0A
    KERNELCACHE=mac17j SPTM_ID=t6050
  ;;
  Mac17,6,26.3.1)
    BOARD_CONFIG=J716cAP BOARD_ID=0x0E
    KERNELCACHE=mac17j SPTM_ID=t6050
  ;;
  Mac17,15,27.0)
    BOARD_CONFIG=J775dAP BOARD_ID=0x12
    KERNELCACHE=mac17j SPTM_ID=t6050
  ;;
  *)
    echo "$EMSG Unsupported Mac with version: $MAC_ID $MACOS_VERSION" >&2; exit 1
  ;;
esac

# Each macOS version here refers to one specific IPSW build.
# If SYSTEM is set, prepare a macOS disk from that image. Otherwise,
# stop after extracting the firmware and restore ramdisk.
# BLOCKS and META_BLOCKS count 4 KiB sectors for APFS and the metadata.
# SIZES lists the byte sizes of mtree.txt, digest.db and root_hash.
# HEADERS counts the bytes to skip before digest.db and mtree.txt.
case "$MACOS_VERSION" in
  11.0.1)
    BUILD=20B29    RAMDISK=038-90442-035.dmg SYSTEM=038-90474-033.dmg
    BLOCKS=3878470 META_BLOCKS=67008
    SIZES=(103665821 170672128 229) HEADERS=(232 95)
    MTREE_SHA256=b80e55ec48ae9e0128550270137cf0ca872a6c0fcd4776f6aab91b57cfa6b5b9
  ;;
  12.0.1)
    BUILD=21A559   RAMDISK=018-66261-082.dmg SYSTEM=018-66258-074.dmg
    BLOCKS=4049241 META_BLOCKS=66112
    SIZES=(87018989  183681024 229) HEADERS=(157 87)
    MTREE_SHA256=950193c187f1a2c0923a0f9d106f5c938faf80b913697bf3d7b61f9c0940ed49
  ;;
  12.3)
    BUILD=21E230   RAMDISK=078-03057-085.dmg SYSTEM=018-25400-286.dmg
    BLOCKS=3852800 META_BLOCKS=63728
    SIZES=(88296137  172621824 229) HEADERS=(157 87)
    MTREE_SHA256=d7ae98d589a6c385d7b8b797eb9f7a271913ca360833bda00dc00c6d8df9aec6
  ;;
  12.4)
    BUILD=21F2081  RAMDISK=078-31399-038.dmg SYSTEM=078-31375-036.dmg
    BLOCKS=3910144 META_BLOCKS=64064
    SIZES=(88406510  173899776 229) HEADERS=(157 87)
    MTREE_SHA256=aa624bbb53df667f76d484045ac74a534b3a876d703ca9b120b9558020622d7b
  ;;
  13.2)
    BUILD=22D49    RAMDISK=098-26741-060.dmg
  ;;
  13.4)
    BUILD=22F2073  RAMDISK=096-51156-038.dmg
  ;;
  14.1)
    BUILD=23B2077  RAMDISK=097-82045-038.dmg
  ;;
  14.4)
    BUILD=23E214   RAMDISK=096-17234-333.dmg
  ;;
  15.1)
    BUILD=24B2083  RAMDISK=044-34564-048.dmg
  ;;
  15.3.2)
    BUILD=24D2082  RAMDISK=044-76974-044.dmg
  ;;
  26.0.1)
    BUILD=25A8364  RAMDISK=043-57176-056.dmg
  ;;
  26.3.1)
    BUILD=25D2128  RAMDISK=094-33864-053.dmg
  ;;
  27.0)
    BUILD=26A428   RAMDISK=043-70833-682.dmg
  ;;
esac

BOARD_CONFIG="${BOARD_CONFIG,,}"
TREE_IM4P="DeviceTree.$BOARD_CONFIG.im4p"
EXTRACT_DIR="$OUTPUT_DIR"/"$BUILD"__"$MAC_ID"

echo 'IPSW:'         "$IPSW"
echo 'Board Config:' "$BOARD_CONFIG"
echo 'Board ID:'     "$BOARD_ID"
echo 'Version:'      "$MACOS_VERSION"
echo 'RAM Disk:'     "$RAMDISK"
echo 'Device Tree:'  "$TREE_IM4P"
echo 'Destination:'  "$EXTRACT_DIR"

mkdir -p "$EXTRACT_DIR"

### TODO: Clean this up.

# Only extract files whose contents have changed. ZIP timestamps can be
# older than the decoded device tree, even when the tree has changed.
extract_firmware() (
  local FILE DEST UPDATE TREE='' ADT="$BOARD_CONFIG.adt"
  local MISSING=()
  for FILE in "$@" "Firmware/all_flash/$TREE_IM4P"; do
    DEST="$EXTRACT_DIR/${FILE##*/}"
    if [[ -s "$DEST" ]] && unzip -p "$IPSW" "$FILE" | cmp -s - "$DEST"; then
      [[ $FILE == "Firmware/all_flash/$TREE_IM4P" ]] || continue
      # Check the decoded copy without writing a temporary file.
      [[ -s "$EXTRACT_DIR/$ADT" ]] &&
        ipsw --no-color img4 im4p extract "$DEST" --output /dev/stdout 2>/dev/null |
        cmp -s - "$EXTRACT_DIR/$ADT" && continue
      TREE=$DEST
    else
      MISSING+=("$FILE")
    fi
  done
  (( ${#MISSING[@]} )) || [[ -n $TREE ]] || return 0

  # Finish decoding before replacing any of the working firmware.
  UPDATE=$(mktemp -d "$EXTRACT_DIR/update.XXXXXXXX")
  trap 'rm -rf -- "$UPDATE"' EXIT
  if (( ${#MISSING[@]} )); then
    unzip -jo "$IPSW" "${MISSING[@]}" -d "$UPDATE"
    [[ ! -e "$UPDATE/$TREE_IM4P" ]] || TREE="$UPDATE/$TREE_IM4P"
  fi
  if [[ -n $TREE ]]; then
    ipsw --no-color img4 im4p extract "$TREE" --output "$UPDATE/$ADT"
    [[ -s "$UPDATE/$ADT" ]] || { echo "$EMSG Empty device tree." >&2; exit 1; }
  fi
  mv -f -- "$UPDATE"/* "$EXTRACT_DIR/"
)

# Reuse a decoded file if it is at least as new as its source.
decode() {
  [[ -s "$2" && ! "$1" -nt "$2" ]] && return 0
  case "$1" in
    *.im4p) ipsw --no-color img4 im4p extract "$1" --output "$2" ;;
    *)      ipsw --no-color kernel dec --output "${2%/*}" "$1" ;;
  esac
}

KERNEL="kernelcache.release.$KERNELCACHE"
# With no System image, extract the ramdisk and its firmware, then stop.
if [[ -z $SYSTEM ]]; then
  unzip -juo "$IPSW" BuildManifest.plist "$KERNEL" "$RAMDISK" -d "$EXTRACT_DIR"
  extract_firmware "Firmware/$RAMDISK.trustcache"

  # These Macs also need decoded copies of the kernel, SPTM and TXM.
  if [[ -n $SPTM_ID ]]; then
    DECODED="$EXTRACT_DIR/decoded"
    SPTM="sptm.$SPTM_ID.release"
    TXM=txm.macosx.release
    mkdir -p "$DECODED"
    unzip -juo "$IPSW" "Firmware/$SPTM.im4p" "Firmware/$TXM.im4p" -d "$EXTRACT_DIR"
    decode "$EXTRACT_DIR/$KERNEL" "$DECODED/$KERNEL.decompressed"
    decode "$EXTRACT_DIR/$SPTM.im4p" "$DECODED/$SPTM"
    decode "$EXTRACT_DIR/$TXM.im4p" "$DECODED/$TXM"
  fi
  echo "Extracted the files to: $EXTRACT_DIR"
  exit 0
fi

# Leave 1 MiB before APFS and five sectors for the backup GPT.
METADATA=$((256 + BLOCKS))
LAST=$((METADATA + META_BLOCKS - 1))
DISK_SIZE=$(((LAST + 6) * 4096))

# Lock the shared disk while preparing this build.
DISK="$OUTPUT_DIR/disks/$BUILD"
mkdir -p "$DISK"
exec 9>>"$DISK/.lock"
flock -n 9

# Read the 229-byte root hash file before changing any firmware. As in
# boot.sh, the snapshot name uses 32 bytes starting at byte offset 37.
ROOT_HASH="$EXTRACT_DIR/$SYSTEM.root_hash"
HASH=$(unzip -p "$IPSW" "Firmware/$SYSTEM.root_hash" | od -An -v -tx1)
HASH=${HASH//[[:space:]]/}
(( ${#HASH} == 229 * 2 )) || { echo "$EMSG Invalid root hash." >&2; exit 1; }
HASH=${HASH^^}
SNAPSHOT="com.apple.os.update-${HASH:74:64}"

# The volume UUID changes during sealing. Only accept the UUID from the
# mount of the requested sealed snapshot. Older logs lack __M1_SEAL.
sealed_uuid() {
  awk -v OLD="${1:-0}" -v MOUNT="$SNAPSHOT@/dev/disk1s1 on /mnt1 (apfs, sealed," '
    { sub(/\r+$/, "") }
    $0 == "__M1_SEAL" || (OLD && /^\*\* Sealing volume disk1s1: .*done 100%/) {
      sealing = 1
      uuid = ""
    }
    sealing && /^handle_mount:[0-9]+: (disk1s1 )?vol-uuid: / {
      uuid = ($2 == "disk1s1" ? $4 : $3)
    }
    sealing && index($0, MOUNT) == 1 { print uuid; exit }
  ' "$DISK/seal.log"
}

valid_uuid() {
  [[ $1 =~ ^[A-Fa-f0-9]{8}(-[A-Fa-f0-9]{4}){3}-[A-Fa-f0-9]{12}$ &&
     $1 != 00000000-0000-0000-0000-000000000000 ]]
}

# Tie the volume UUID and IPSW root hash to this disk. Read only the
# GPT and APFS headers instead of hashing the entire System image.
disk_checksum() {
  {
    dd if="$1" bs=4096 skip=1   count=1 status=none
    dd if="$1" bs=4096 skip=256 count=1 status=none
    printf '%s\n' "${UUID^^}" "$HASH"
  } | sha256sum
}

# Check the disk size and the APFS signature 32 bytes into the partition.
check_apfs() {
  [[ $(stat -c %s "$1") == "$2" && $(dd if="$1" bs=4 skip="$((1048576 + 32))B" count=1 status=none) == NXSB ]] ||
    { echo "$EMSG Unexpected System image: $1" >&2; exit 1; }
}

# Validate the cached disk before replacing any of its firmware.
IMAGE="$DISK/macos.raw"
if [[ -e "$IMAGE" ]]; then
  # Older disks have an extra 1200 MiB workspace. Reuse them as they are.
  SIZE=$(stat -c %s "$IMAGE")
  (( SIZE == DISK_SIZE + 1200 * 1024 * 1024 )) && DISK_SIZE=$SIZE
  check_apfs "$IMAGE" "$DISK_SIZE"
  [[ -s "$DISK/macos.uuid" && $(dd if="$IMAGE" bs=8 skip=4096B count=1 status=none) == 'EFI PART' ]] ||
    { echo "$EMSG Incomplete System disk in $DISK." >&2; exit 1; }
  UUID=$(<"$DISK/macos.uuid")
  valid_uuid "$UUID" || { echo "$EMSG Invalid UUID in $DISK/macos.uuid." >&2; exit 1; }

  CHECKSUM=$(disk_checksum "$IMAGE")
  if [[ -e "$DISK/macos.seal" ]]; then
    [[ $(<"$DISK/macos.seal") == "$CHECKSUM" ]] ||
      { echo "$EMSG Disk, UUID or IPSW root hash mismatch for $BUILD." >&2; exit 1; }
  else
    # For older disks, verify the mounted snapshot and UUID in the log.
    # Very early versions kept just a UUID marker and the firmware.
    SAVED=
    if [[ -s "$DISK/seal.log" ]]; then
      SAVED=$(sealed_uuid 1)
    elif [[ -s "$DISK/sealed" && -s "$ROOT_HASH" ]]; then
      SAVED=$(<"$DISK/sealed")
    fi
    [[ ${SAVED^^} == "${UUID^^}" ]] ||
      { echo "$EMSG Cannot verify the saved seal for $BUILD." >&2; exit 1; }
    if [[ -e "$ROOT_HASH" ]]; then
      unzip -p "$IPSW" "Firmware/$SYSTEM.root_hash" | cmp -s - "$ROOT_HASH" ||
        { echo "$EMSG IPSW root hash mismatch for $BUILD." >&2; exit 1; }
    fi
  fi
fi

extract_firmware "$KERNEL" "Firmware/$SYSTEM.root_hash" "Firmware/$SYSTEM.trustcache"
if [[ -e "$IMAGE" ]]; then
  # Save the checksum once, only after the firmware update succeeded.
  if [[ ! -e "$DISK/macos.seal" ]]; then
    TEMP=$(mktemp "$DISK/seal.XXXXXXXX")
    trap 'rm -f -- "$TEMP"' EXIT
    printf '%s\n' "$CHECKSUM" > "$TEMP"
    mv -- "$TEMP" "$DISK/macos.seal"
    trap - EXIT
  fi
  echo "Reusing $IMAGE"
  exit 0
fi

# Let sfdisk generate the partition IDs. The Mac boots by APFS volume UUID.
prepare_disk() {
  local STARTS

  # Check for 4 KiB sector support before extracting the System volume.
  sfdisk --sector-size 4096 --version > /dev/null
  echo "Extracting the System volume from $SYSTEM..."
  # Stream APFS into the first partition, skipping empty blocks.
  7zz x -tdmg -so "$MOUNT_DIR/$SYSTEM" '*.apfs' |
    dd of="$IMAGE" ibs=1M obs=4K seek=256 iflag=fullblock conv=sparse status=progress
  check_apfs "$IMAGE" "$((METADATA * 4096))"

  # Extend the disk and add the partition table without wiping APFS.
  truncate -s "$DISK_SIZE" "$IMAGE"
  sfdisk --quiet --sector-size 4096 --wipe never --wipe-partitions never "$IMAGE" <<EOF
label: gpt
first-lba: 6
last-lba: $LAST
grain: 4096

start=256,       size=$BLOCKS,      type=7C3457EF-0000-11AA-AA11-00306543ECAC, name="Apple APFS"
start=$METADATA, size=$META_BLOCKS, type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="Apple metadata"
EOF

  # Confirm the sector offsets before the guest writes to the disk.
  STARTS=$(sfdisk --sector-size 4096 -l -o Start "$IMAGE" | awk '/^[ ]*[0-9]+$/ {print $1}')
  [[ $STARTS == "$(printf '%s\n' 256 "$METADATA")" ]] ||
    { echo "$EMSG Unexpected partition layout." >&2; exit 1; }
}

# The restore shell can unpack a cpio archive with pax. Each header
# gives the file number, name and size. cpio uses octal numbers.
cpio_header() {
  printf '070707%06o%06o%06o%06o%06o%06o%06o%011o%06o%011o%s\0' \
         0 "$3" 0100600 0 0 1 0 0 "$((${#1} + 1))" "$2" "$1"
}

# Stream the three files to the guest without saving temporary copies.
pack_metadata() {
  local STORED

  # Skip the 39-byte IM4P and pbze headers. Each chunk starts with
  # two 8-byte sizes. The second tells us how many bytes to decode.
  tail -c +40 "$MTREE" |
    while read -r _ STORED < <(od -An -N16 -tu8 --endian=big); do
      head -c "$STORED" | lzfse -decode
    done | {
      # Replace Apple's file headers with ones that pax understands.
      head -c "${HEADERS[0]}" > /dev/null
      cpio_header digest.db "${SIZES[1]}" 2
      head -c "${SIZES[1]}"
      head -c "${HEADERS[1]}" > /dev/null
      cpio_header mtree.txt "${SIZES[0]}" 1
      cat
    }
  cpio_header root_hash "${SIZES[2]}" 3
  cat "$ROOT_HASH"
  cpio_header 'TRAILER!!!' 0 0
}

# The first prompt ends in '#'. Once the script starts, read one line
# at a time until the restore shell reports its exit status.
wait_guest() {
  local DELIM=$1 END=$((SECONDS + $2)) LINE=''

  while (( SECONDS < END )) &&
        IFS= read -r -u "$OUTPUT" -d "$DELIM" -t "$((END - SECONDS))" LINE; do
    printf '%s%s' "$LINE" "$DELIM" >&8
    LINE=${LINE//$'\r'/}
    case "$LINE" in
      *'panic(cpu'*|*'Kernel panic'*) break ;;
      __M1_MAP)  echo "Building the System file map..." ;;
      __M1_SEAL) echo "Sealing the System volume..." ;;
      __M1_STATUS=0) return 0 ;;
      __M1_STATUS=*) break ;;
    esac
    [[ $DELIM == '#' && ${LINE##*$'\n'} =~ ^(.*\ root|-?sh-[0-9.]+)$ ]] && return 0
  done
  echo "$EMSG Guest setup failed or timed out. See $LOG" >&2
  exit 1
}

stop_guest() {
  kill "$QEMU_PID" 2>/dev/null || :
  wait "$QEMU_PID" 2>/dev/null || :
  QEMU_PID=
}

# Boot the restore ramdisk once to seal the System volume. This creates
# the read-only snapshot that boot.sh uses to start macOS.
seal_disk() {
  local LOG="$DISK/seal.log" INPUT OUTPUT
  local TRUSTCACHE="$MOUNT_DIR/Firmware/$RAMDISK.trustcache"
  local MACHINE="$TYPE,board-id=$BOARD_ID,internal-drive=mac-disk,development-ramdisk=on"

  echo "Preparing the System volume. Serial log: $LOG"
  exec 8>"$LOG"

  coproc GUEST {
    exec xnu-vm/qemu/build/qemu-system-aarch64 \
      -M       "$MACHINE,trustcache=${TRUSTCACHE//,/,,}" \
      -accel   tcg -smp 1 -m 4G -icount shift=1,sleep=on \
      -monitor none -display none -nodefaults -no-reboot \
      -kernel  "$EXTRACT_DIR/$KERNEL" \
      -dtb     "$EXTRACT_DIR/$BOARD_CONFIG.adt" \
      -drive   "if=none,id=mac-disk,format=raw,discard=unmap,detect-zeroes=unmap,file=${IMAGE//,/,,}" \
      -initrd  "$MOUNT_DIR/$RAMDISK" \
      -append  'rd=md0 -s -v serial=3 debug=0x144 keepsyms=1 -noprogress' \
      -serial  stdio 2>&1
  }
  QEMU_PID=$!
  exec {INPUT}>&"${GUEST[1]}" {OUTPUT}<&"${GUEST[0]}"
  wait_guest '#' 540

  # Send one script to the restore shell. Its terminal expects a carriage
  # return after each line. Stop on the first failure and report the status.
  printf 'SNAPSHOT=%s ' "$SNAPSHOT" >&"$INPUT"
  tr '\n' '\r' >&"$INPUT" <<'GUEST_SCRIPT'
/bin/sh -ec '
i=0
while [ ! -c /dev/rdisk1s1 ] && [ "$i" -lt 30 ]; do
  /bin/sleep 2
  i=$((i + 1))
done
test -c /dev/rdisk1s1

# Unpack the files into RAM and build the file map.
/sbin/mount_tmpfs -s 1200m /mnt5
(cd /mnt5 && /bin/dd if=/dev/rdisk0s2 bs=65536 | /bin/pax -r)
echo __M1_MAP
/sbin/mount_apfs -o rdonly /dev/disk1s1 /mnt1
/usr/sbin/mtree -p /mnt1 -m /mnt5/remap.xml -f /mnt5/mtree.txt > /dev/null
test -s /mnt5/remap.xml
/sbin/umount /mnt1

# Seal the System volume and mount the snapshot that boot.sh will use.
echo __M1_SEAL
/System/Library/Filesystems/apfs.fs/Contents/Resources/apfs_sealvolume \
  -p -y -R /mnt5/remap.xml -I /mnt5/root_hash -P -u /mnt5/digest.db -S -r /dev/rdisk1s1
/sbin/umount /mnt5
/sbin/mount_apfs -o rdonly -s "$SNAPSHOT" /dev/disk1s1 /mnt1
/sbin/mount
/sbin/umount /mnt1
'; printf '\n__M1_%s=%s\n' STATUS "$?"
GUEST_SCRIPT
  wait_guest $'\n' 7500
  stop_guest
  UUID=$(sealed_uuid)
  valid_uuid "$UUID" || { echo "$EMSG Cannot confirm sealed volume UUID. See $LOG" >&2; exit 1; }
}

# On exit, stop the guest before removing its temporary disk and
# unmounting the IPSW. A finished disk has already been moved out.
cleanup() {
  [[ -z ${QEMU_PID:-} ]] || stop_guest
  rm -f -- "$IMAGE" "$IMAGE.uuid" "$IMAGE.seal"
  if mountpoint -q "$MOUNT_DIR"; then
    "$FUSERMOUNT" -u "$MOUNT_DIR" || return 1
  fi
  rmdir -- "$MOUNT_DIR" "$WORK"
}

umask 077
FUSERMOUNT=$(command -v fusermount3 || command -v fusermount) ||
  { echo "$EMSG Install FUSE with fusermount3 or fusermount." >&2; exit 1; }
WORK=$(mktemp -d "$DISK/prepare.XXXXXXXX")
IMAGE="$WORK/macos.raw"
MOUNT_DIR="$WORK/ipsw"
QEMU_PID=
mkdir "$MOUNT_DIR"
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# Read the large System image directly from the IPSW to avoid making
# a separate DMG copy. Close file descriptor 9 for mount-zip so it
# does not keep the disk locked after this script exits.
mount-zip -o nocache "$IPSW" "$MOUNT_DIR" 9>&-
MTREE="$MOUNT_DIR/Firmware/$SYSTEM.mtree"

[[ -x xnu-vm/qemu/build/qemu-system-aarch64 && -s "$MTREE" && -s "$MOUNT_DIR/$RAMDISK" &&
   -s "$MOUNT_DIR/Firmware/$RAMDISK.trustcache" ]] ||
  { echo "$EMSG Check the QEMU build and the IPSW restore files." >&2; exit 1; }
command -v lzfse > /dev/null || { echo "$EMSG Install the lzfse command." >&2; exit 1; }
# The offsets above apply only to the exact archive for this build.
printf '%s  %s\n' "$MTREE_SHA256" "$MTREE" | sha256sum --check --status ||
  { echo "$EMSG Unexpected System metadata for $BUILD." >&2; exit 1; }

prepare_disk
# Write the archive straight to the second partition for the guest.
pack_metadata |
  dd of="$IMAGE" bs=4096 seek="$METADATA" iflag=fullblock conv=notrunc,sparse status=none
seal_disk

# Free the space used by the temporary files on the host.
# The disk keeps its original size and partition table.
fallocate -p -o "$((METADATA * 4096))" -l "$((META_BLOCKS * 4096))" "$IMAGE" ||
  echo "Keeping the staging space. Hole punching is unavailable." >&2

# Publish the disk last so the next run sees a complete set of files.
printf '%s\n' "$UUID" > "$IMAGE.uuid"
disk_checksum "$IMAGE" > "$IMAGE.seal"
mv -- "$IMAGE.uuid" "$DISK/macos.uuid"
mv -- "$IMAGE.seal" "$DISK/macos.seal"
mv -- "$IMAGE" "$DISK/macos.raw"

echo "Extracted the files to: $EXTRACT_DIR"
