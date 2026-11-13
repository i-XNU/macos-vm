#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 3 ]] && { echo "Usage: $ boot-macos.sh <Mac-ID> <macOS> <extracted-dir>" >&2; exit 1; }

EMSG="error:"

MAC_ID=$1
MACOS_VERSION=$2
FIRMWARE=$3

case "$MAC_ID","$MACOS_VERSION" in
  Macmini9,1,11.0.1)
    BOARD_CONFIG=J274AP BOARD_ID=0x22  BUILD=20B29  RAMDISK=038-90442-035.dmg
    KERNELCACHE=mac13g
    TYPE=t8103
    MCHIP=m1
  ;;
  MacBookPro18,3,12.0.1)
    BOARD_CONFIG=J314sAP BOARD_ID=0x08 BUILD=21A559 RAMDISK=018-66261-082.dmg
    KERNELCACHE=mac13j
    TYPE=t6000
    MCHIP=m1pro
  ;;
  MacBookPro18,1,12.0.1)
    BOARD_CONFIG=J316sAP BOARD_ID=0x0A BUILD=21A559 RAMDISK=018-66261-082.dmg
    KERNELCACHE=mac13j
    TYPE=t6000
    MCHIP=m1pro
  ;;
  MacBookPro18,4,12.0.1)
    BOARD_CONFIG=J314cAP BOARD_ID=0x08 BUILD=21A559 RAMDISK=018-66261-082.dmg
    KERNELCACHE=mac13j
    TYPE=t6001
    MCHIP=m1max
  ;;
  MacBookPro18,2,12.0.1)
    BOARD_CONFIG=J316cAP BOARD_ID=0x0A BUILD=21A559 RAMDISK=018-66261-082.dmg
    KERNELCACHE=mac13j
    TYPE=t6001
    MCHIP=m1max
  ;;
  Mac13,1,12.3)
    BOARD_CONFIG=J375cAP BOARD_ID=0x04 BUILD=21E230 RAMDISK=078-03057-085.dmg
    KERNELCACHE=mac13j
    TYPE=t6001
    MCHIP=m1max
  ;;
  Mac13,2,12.3)
    BOARD_CONFIG=J375dAP BOARD_ID=0x0C BUILD=21E230 RAMDISK=078-03057-085.dmg
    KERNELCACHE=mac13j
    TYPE=t6002
    MCHIP=m1ultra
  ;;
  Mac14,2,12.4)
    BOARD_CONFIG=J413AP BOARD_ID=0x28 BUILD=21F2081 RAMDISK=078-31399-038.dmg
    KERNELCACHE=mac14g
    TYPE=t8112
    MCHIP=m2
  ;;
  Mac14,7,12.4)
    BOARD_CONFIG=J493AP BOARD_ID=0x2A BUILD=21F2081 RAMDISK=078-31399-038.dmg
    KERNELCACHE=mac14g
    TYPE=t8112
    MCHIP=m2
  ;;
  Mac14,3,13.2)
    BOARD_CONFIG=J473AP BOARD_ID=0x24 BUILD=22D49   RAMDISK=098-26741-060.dmg
    KERNELCACHE=mac14g
    TYPE=t8112
    MCHIP=m2
  ;;
  Mac14,9,13.2)
    BOARD_CONFIG=J414sAP BOARD_ID=0x04 BUILD=22D49  RAMDISK=098-26741-060.dmg
    KERNELCACHE=mac14j
    TYPE=t6020
    MCHIP=m2pro
  ;;
  Mac14,10,13.2)
    BOARD_CONFIG=J416sAP BOARD_ID=0x06 BUILD=22D49  RAMDISK=098-26741-060.dmg
    KERNELCACHE=mac14j
    TYPE=t6020
    MCHIP=m2pro
  ;;
  Mac14,12,13.2)
    BOARD_CONFIG=J474sAP BOARD_ID=0x02 BUILD=22D49  RAMDISK=098-26741-060.dmg
    KERNELCACHE=mac14j
    TYPE=t6020
    MCHIP=m2pro
  ;;
  Mac14,5,13.2)
    BOARD_CONFIG=J414cAP BOARD_ID=0x04 BUILD=22D49 RAMDISK=098-26741-060.dmg
    KERNELCACHE=mac14j
    TYPE=t6021
    MCHIP=m2max
  ;;
  Mac14,6,13.2)
    BOARD_CONFIG=J416cAP BOARD_ID=0x06 BUILD=22D49 RAMDISK=098-26741-060.dmg
    KERNELCACHE=mac14j
    TYPE=t6021
    MCHIP=m2max
  ;;
  Mac14,13,13.4)
    BOARD_CONFIG=J475cAP BOARD_ID=0x0A BUILD=22F2073 RAMDISK=096-51156-038.dmg
    KERNELCACHE=mac14j
    TYPE=t6021
    MCHIP=m2max
  ;;
  Mac14,14,13.4)
    BOARD_CONFIG=J475dAP BOARD_ID=0x0A BUILD=22F2073 RAMDISK=096-51156-038.dmg
    KERNELCACHE=mac14j
    TYPE=t6022
    MCHIP=m2ultra
  ;;
  Mac15,3,14.1)
    BOARD_CONFIG=J504AP  BOARD_ID=0x22 BUILD=23B2077 RAMDISK=097-82045-038.dmg
    KERNELCACHE=mac15g
    TYPE=t8122
    MCHIP=m3
  ;;
  Mac15,12,14.4)
    BOARD_CONFIG=J613AP BOARD_ID=0x30 BUILD=23E214   RAMDISK=096-17234-333.dmg
    KERNELCACHE=mac15g
    TYPE=t8122
    MCHIP=m3
  ;;
  Mac15,13,14.4)
    BOARD_CONFIG=J615AP  BOARD_ID=0x32 BUILD=23E214  RAMDISK=096-17234-333.dmg
    KERNELCACHE=mac15g
    TYPE=t8122
    MCHIP=m3
  ;;
  Mac15,6,14.1)
    BOARD_CONFIG=J514sAP BOARD_ID=0x04 BUILD=23B2077 RAMDISK=097-82045-038.dmg
    KERNELCACHE=mac15s
    TYPE=t6030
    MCHIP=m3pro
  ;;
  Mac15,7,14.1)
    BOARD_CONFIG=J516sAP BOARD_ID=0x06 BUILD=23B2077 RAMDISK=097-82045-038.dmg
    KERNELCACHE=mac15s
    TYPE=t6030
    MCHIP=m3pro
  ;;
  Mac15,8,14.1)
    BOARD_CONFIG=J514cAP BOARD_ID=0x44 BUILD=23B2077 RAMDISK=097-82045-038.dmg
    KERNELCACHE=mac15j
    TYPE=t6031
    MCHIP=m3max
  ;;
  Mac15,9,14.1)
    BOARD_CONFIG=J516cAP BOARD_ID=0x46 BUILD=23B2077 RAMDISK=097-82045-038.dmg
    KERNELCACHE=mac15j
    TYPE=t6031
    MCHIP=m3max
  ;;
  Mac15,10,14.1)
    BOARD_CONFIG=J514mAP BOARD_ID=0x44 BUILD=23B2077 RAMDISK=097-82045-038.dmg
    KERNELCACHE=mac15j
    TYPE=t6034
    MCHIP=m3max
  ;;
  Mac15,11,14.1)
    BOARD_CONFIG=J516mAP BOARD_ID=0x46 BUILD=23B2077 RAMDISK=097-82045-038.dmg
    KERNELCACHE=mac15j
    TYPE=t6034
    MCHIP=m3max
  ;;
  Mac15,14,15.3.2)
    BOARD_CONFIG=J575dAP BOARD_ID=0x44 BUILD=24D2082 RAMDISK=044-76974-044.dmg
    KERNELCACHE=mac15j
    TYPE=t6032
    MCHIP=m3ultra
  ;;
  Mac16,10,15.1)
    BOARD_CONFIG=J773gAP BOARD_ID=0x2A BUILD=24B2083 RAMDISK=044-34564-048.dmg
    KERNELCACHE=mac16g  SPTM_ID=t8132
    TYPE=t8132
    MCHIP=m4
  ;;
  Mac16,1,15.1)
    BOARD_CONFIG=J604AP BOARD_ID=0x22 BUILD=24B2083 RAMDISK=044-34564-048.dmg
    KERNELCACHE=mac16g  SPTM_ID=t8132
    TYPE=t8132
    MCHIP=m4
  ;;
  Mac16,12,15.3.2)
    BOARD_CONFIG=J713AP BOARD_ID=0x2C BUILD=24D2082 RAMDISK=044-76974-044.dmg
    KERNELCACHE=mac16g  SPTM_ID=t8132
    TYPE=t8132
    MCHIP=m4
  ;;
  Mac16,13,15.3.2)
    BOARD_CONFIG=J715AP BOARD_ID=0x2E BUILD=24D2082 RAMDISK=044-76974-044.dmg
    KERNELCACHE=mac16g  SPTM_ID=t8132
    TYPE=t8132
    MCHIP=m4
  ;;
  Mac16,11,15.1)
    BOARD_CONFIG=J773sAP BOARD_ID=0x02 BUILD=24B2083 RAMDISK=044-34564-048.dmg
    KERNELCACHE=mac16j   SPTM_ID=t6041
    TYPE=t6040
    MCHIP=m4pro
  ;;
  Mac16,8,15.1)
    BOARD_CONFIG=J614sAP BOARD_ID=0x04 BUILD=24B2083 RAMDISK=044-34564-048.dmg
    KERNELCACHE=mac16j   SPTM_ID=t6041
    TYPE=t6040
    MCHIP=m4pro
  ;;
  Mac16,7,15.1)
    BOARD_CONFIG=J616sAP BOARD_ID=0x06 BUILD=24B2083 RAMDISK=044-34564-048.dmg
    KERNELCACHE=mac16j   SPTM_ID=t6041
    TYPE=t6040
    MCHIP=m4pro
  ;;
  Mac16,6,15.1)
    BOARD_CONFIG=J614cAP BOARD_ID=0x04 BUILD=24B2083 RAMDISK=044-34564-048.dmg
    KERNELCACHE=mac16j   SPTM_ID=t6041
    TYPE=t6041
    MCHIP=m4max
  ;;
  Mac16,5,15.1)
    BOARD_CONFIG=J616cAP BOARD_ID=0x06 BUILD=24B2083 RAMDISK=044-34564-048.dmg
    KERNELCACHE=mac16j   SPTM_ID=t6041
    TYPE=t6041
    MCHIP=m4max
  ;;
  Mac16,9,15.3.2)
    BOARD_CONFIG=J575cAP BOARD_ID=0x02 BUILD=24D2082 RAMDISK=044-76974-044.dmg
    KERNELCACHE=mac16j   SPTM_ID=t6041
    TYPE=t6041
    MCHIP=m4max
  ;;
  Mac17,2,26.0.1)
    BOARD_CONFIG=J704AP BOARD_ID=0x22 BUILD=25A8364  RAMDISK=043-57176-056.dmg
    KERNELCACHE=mac17g  SPTM_ID=t8142
    TYPE=t8142
    MCHIP=m5
  ;;
  Mac17,3,26.3.1)
    BOARD_CONFIG=J813AP BOARD_ID=0x24 BUILD=25D2128  RAMDISK=094-33864-053.dmg
    KERNELCACHE=mac17g  SPTM_ID=t8142
    TYPE=t8142
    MCHIP=m5
  ;;
  Mac17,4,26.3.1)
    BOARD_CONFIG=J815AP BOARD_ID=0x26 BUILD=25D2128  RAMDISK=094-33864-053.dmg
    KERNELCACHE=mac17g  SPTM_ID=t8142
    TYPE=t8142
    MCHIP=m5
  ;;
  Mac17,16,27.0)
    BOARD_CONFIG=J873sAP BOARD_ID=0x02 BUILD=26A428  RAMDISK=043-70833-682.dmg
    KERNELCACHE=mac17j   SPTM_ID=t6050
    TYPE=t6050
    MCHIP=m5pro
  ;;
  Mac17,9,26.3.1)
    BOARD_CONFIG=J714sAP BOARD_ID=0x08 BUILD=25D2128 RAMDISK=094-33864-053.dmg
    KERNELCACHE=mac17j   SPTM_ID=t6050
    TYPE=t6050
    MCHIP=m5pro
  ;;
  Mac17,8,26.3.1)
    BOARD_CONFIG=J716sAP BOARD_ID=0x0C BUILD=25D2128 RAMDISK=094-33864-053.dmg
    KERNELCACHE=mac17j   SPTM_ID=t6050
    TYPE=t6050
    MCHIP=m5pro
  ;;
  Mac17,14,27.0)
    BOARD_CONFIG=J775cAP BOARD_ID=0x10 BUILD=26A428  RAMDISK=043-70833-682.dmg
    KERNELCACHE=mac17j   SPTM_ID=t6050
    TYPE=t6050
    MCHIP=m5max
  ;;
  Mac17,7,26.3.1)
    BOARD_CONFIG=J714cAP BOARD_ID=0x0A BUILD=25D2128 RAMDISK=094-33864-053.dmg
    KERNELCACHE=mac17j   SPTM_ID=t6050
    TYPE=t6050
    MCHIP=m5max
  ;;
  Mac17,6,26.3.1)
    BOARD_CONFIG=J716cAP BOARD_ID=0x0E BUILD=25D2128 RAMDISK=094-33864-053.dmg
    KERNELCACHE=mac17j   SPTM_ID=t6050
    TYPE=t6050
    MCHIP=m5max
  ;;
  Mac17,15,27.0)
    BOARD_CONFIG=J775dAP BOARD_ID=0x12 BUILD=26A428  RAMDISK=043-70833-682.dmg
    KERNELCACHE=mac17j   SPTM_ID=t6050
    TYPE=t6050
    MCHIP=m5ultra
  ;;
  *)
    echo "$EMSG Unsupported Mac with version: $MAC_ID $MACOS_VERSION" >&2; exit 1
  ;;
esac

FIRMWARE="${FIRMWARE%/}"
BOARD_CONFIG="${BOARD_CONFIG,,}"

TRUSTCACHE="$FIRMWARE/$RAMDISK.trustcache"
RAMDISK_IMG=$FIRMWARE/usercode_ramdisk.img

TRUSTCACHE=${TRUSTCACHE//,/,,}

case "$MAC_ID","$MACOS_VERSION" in
  Macmini9,1,11.0.1|\
  MacBookPro18,3,12.0.1|\
  MacBookPro18,1,12.0.1|\
  MacBookPro18,4,12.0.1|\
  MacBookPro18,2,12.0.1|\
  Mac13,1,12.3|\
  Mac13,2,12.3|\
  Mac14,2,12.4|\
  Mac14,7,12.4|\
  Mac14,3,13.2|\
  Mac14,9,13.2|\
  Mac14,10,13.2|\
  Mac14,12,13.2|\
  Mac14,5,13.2|\
  Mac14,6,13.2|\
  Mac14,13,13.4|\
  Mac14,14,13.4|\
  Mac15,3,14.1|\
  Mac15,12,14.4|\
  Mac15,13,14.4|\
  Mac15,6,14.1|\
  Mac15,7,14.1|\
  Mac15,8,14.1|\
  Mac15,9,14.1|\
  Mac15,10,14.1|\
  Mac15,11,14.1|\
  Mac15,14,15.3.2)

  qemu/build/qemu-system-aarch64 \
    -M "$MCHIP,development-ramdisk=on,trustcache=$TRUSTCACHE"                           \
    -accel   tcg                                                                        \
    -smp     1                                                                          \
    -m       4G                                                                         \
    -monitor none                                                                       \
    -display none                                                                       \
    -nodefaults                                                                         \
    -no-reboot                                                                          \
    -kernel  "$FIRMWARE/kernelcache.release.$KERNELCACHE"                               \
    -dtb     "$FIRMWARE/$BOARD_CONFIG.adt"                                              \
    -initrd  "$RAMDISK_IMG"                                                             \
    -append  'rd=md0 -restore -v serial=3 debug=0x144 keepsyms=1 -noprogress -s'        \
    -chardev stdio,id=terminal                                                          \
    -serial  chardev:terminal                                                           \
    #-gdb tcp:127.0.0.1:1234                                                            \
    #-S
    #-chardev stdio,id=terminal,logfile=serial.log,logappend=off \

  ;;
  # M4+
  Mac16,10,15.1|\
  Mac16,1,15.1|\
  Mac16,12,15.3.2|\
  Mac16,13,15.3.2|\
  Mac16,11,15.1|\
  Mac16,8,15.1|\
  Mac16,7,15.1|\
  Mac16,6,15.1|\
  Mac16,5,15.1|\
  Mac16,9,15.3.2|\
  Mac17,2,26.0.|\
  Mac17,3,26.3.1|\
  Mac17,4,26.3.1|\
  Mac17,16,27.0|\
  Mac17,9,26.3.1|\
  Mac17,8,26.3.1|\
  Mac17,14,27.0|\
  Mac17,7,26.3.1|\
  Mac17,6,26.3.1|\
  Mac17,15,27.0)
    SPTM="$FIRMWARE/decoded/sptm.$SPTM_ID.release"
    TXM="$FIRMWARE/decoded/txm.macosx.release"
    KERNEL="$FIRMWARE/decoded/kernelcache.release.$KERNELCACHE.decompressed"
    SPTM=${SPTM//,/,,}
    TXM=${TXM//,/,,}

    qemu/build/qemu-system-aarch64 \
      -M       "$MCHIP,development-ramdisk=on,sptm=$SPTM,txm=$TXM,trustcache=$TRUSTCACHE" \
      -accel   tcg                                                                        \
      -smp     1                                                                          \
      -m       4G                                                                         \
      -display none                                                                       \
      -monitor none                                                                       \
      -nodefaults                                                                         \
      -no-reboot                                                                          \
      -kernel  "$KERNEL"                                                                  \
      -dtb     "$FIRMWARE/$BOARD_CONFIG.adt"                                              \
      -initrd  "$RAMDISK_IMG"                                                             \
      -append  'rd=md0 -v -restore -v serial=3 debug=0x144 keepsyms=1 -noprogress -s'     \
      -chardev stdio,id=terminal                                                          \
      -serial  chardev:terminal                                          #\
      #-gdb tcp:127.0.0.1:1234                                            \
      #-S                                                                 \
      #-chardev stdio,id=terminal,logfile=serial.log,logappend=off        \

  ;;
  *)
    echo "$EMSG Unsupported Mac with version: $MAC_ID $MACOS_VERSION" >&2; exit 1
  ;;
esac
