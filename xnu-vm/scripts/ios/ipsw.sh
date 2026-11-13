#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 5 ]] && { echo "Usage: $ ipsw.sh <iPhone-ID> <iOS-version>" \
                         "<Build-ID> <.IPSW> <output-dir>" >&2; exit 1; }

EMSG="error:"

IPHONE_ID=$1
IOS_VERSION=$2
BUILD_ID=$3
IPSW=$4
OUTPUT_DIR=$5
OUTPUT_DIR="${OUTPUT_DIR%/}"
EXTRACT_DIR=$OUTPUT_DIR/"$BUILD_ID"__"$IPHONE_ID"

CACHE_ID=none
SPTM_ID=none

case $IPHONE_ID in
  # iPhone X
  iPhone10,3|\
  iPhone10,6)
    BOARD_CONFIG=D221AP # X Global's board ID D22AP yields to this when extracted.
  ;;
  # iPhone XS
  iPhone11,2)
    BOARD_CONFIG=D321AP
  ;;
  # iPhone XS Max (China)
  iPhone11,4)
    BOARD_CONFIG=D331AP
  ;;
  # iPhone XS Max
  iPhone11,6)
    BOARD_CONFIG=D331pAP
  ;;
  # iPhone 11
  iPhone12,1)
    BOARD_CONFIG=N104AP
  ;;
  # iPhone 11 Pro
  iPhone12,3)
    BOARD_CONFIG=D421AP
  ;;
  # iPhone 11 Pro Max
  iPhone12,5)
    BOARD_CONFIG=D431AP
  ;;
  # iPhone 12 Mini
  iPhone13,1)
    BOARD_CONFIG=D52gAP
  ;;
  # iPhone 12
  iPhone13,2)
    BOARD_CONFIG=D53gAP
  ;;
  # iPhone 12 Pro
  iPhone13,3)
    BOARD_CONFIG=D53pAP
  ;;
  # iPhone 12 Pro Max
  iPhone13,4)
    BOARD_CONFIG=D54pAP
  ;;
  # iPhone 13 Mini
  iPhone14,4)
    BOARD_CONFIG=D16AP
  ;;
  # iPhone 13
  iPhone14,5)
    BOARD_CONFIG=D17AP
  ;;
  # iPhone 13 Pro
  iPhone14,2)
    BOARD_CONFIG=D63AP
  ;;
  # iPhone 13 Pro Max
  iPhone14,3)
    BOARD_CONFIG=D64AP
  ;;
  # iPhone 14
  iPhone14,7)
    BOARD_CONFIG=D27AP
  ;;
  # iPhone 14 Plus
  iPhone14,8)
    BOARD_CONFIG=D28AP
  ;;
  # iPhone 14 Pro
  iPhone15,2)
    BOARD_CONFIG=D73AP
  ;;
  # iPhone 14 Pro Max
  iPhone15,3)
    BOARD_CONFIG=D74AP
  ;;
  # iPhone 15
  iPhone15,4)
    BOARD_CONFIG=D37AP
  ;;
  # iPhone 15 Plus
  iPhone15,5)
    BOARD_CONFIG=D38AP
  ;;
  # iPhone 15 Pro
  iPhone16,1)
    BOARD_CONFIG=D83AP
  ;;
  # iPhone 15 Pro Max
  iPhone16,2)
    BOARD_CONFIG=D84AP
  ;;
  # iPhone 16
  iPhone17,3)
    BOARD_CONFIG=D47AP
  ;;
  # iPhone 16 Plus
  iPhone17,4)
    BOARD_CONFIG=D48AP
  ;;
  # iPhone 16 Pro
  iPhone17,1)
    BOARD_CONFIG=D93AP
  ;;
  # iPhone 16 Pro Max
  iPhone17,2)
    BOARD_CONFIG=D94AP
  ;;
  # iPhone Air
  iPhone18,4)
    BOARD_CONFIG=D23AP
  ;;
  # iPhone 17
  iPhone18,3)
    BOARD_CONFIG=V57AP
  ;;
  # iPhone 17 Pro
  iPhone18,1)
    BOARD_CONFIG=V53AP
  ;;
  # iPhone 17 Pro Max
  iPhone18,2)
    BOARD_CONFIG=V54AP
  ;;
  # iPhone 18 Pro
  iPhone19,2)
    BOARD_CONFIG=V63AP
  ;;
  # iPhone 18 Pro Max (US)
  iPhone19,3)
    BOARD_CONFIG=V64AP
  ;;
  # iPhone 18 Pro Max
  iPhone19,7)
    BOARD_CONFIG=V64sAP
  ;;
  *)
    echo "$EMSG Unsupported ID or version: $IPHONE_ID $IOS_VERSION" >&2; exit 1;
  ;;
esac

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
    RAMDISK=058-84556-096
    CACHE_ID=iphone10b
    EXTRACT_DIR=$OUTPUT_DIR/15B93__iPhone10,3_6
  ;;
  # iPhone XS; iOS 12.0.
  iPhone11,2,12.0)
    RAMDISK=048-15811-206
    CACHE_ID=iphone11
  ;;
  # iPhone XS Max; iOS 12.0, iPhone XS Max (China); iOS 12.0
  iPhone11,6,12.0|iPhone11,4,12.0)
    RAMDISK=048-15811-206
    CACHE_ID=iphone11
    EXTRACT_DIR=$OUTPUT_DIR/16A366__iPhone11,4_6
  ;;
  # iPhone 11; iOS 13.0.
  iPhone12,1,13.0)
    RAMDISK=048-96113-001
    CACHE_ID=iphone12b
  ;;
  # iPhone 11 Pro, iPhone 11 Pro Max; iOS 13.0.
  iPhone12,3,13.0|iPhone12,5,13.0)
    RAMDISK=048-96113-001
    CACHE_ID=iphone12
    EXTRACT_DIR=$OUTPUT_DIR/17A577__iPhone12,3_5
  ;;
  # iPhone 12 Mini, iPhone 12, iPhone 12 Pro, iPhone 12 Pro Max; iOS 14.1.
  iPhone13,1,14.1|iPhone13,2,14.1|iPhone13,3,14.1|iPhone13,4,14.1)
    RAMDISK=038-70146-081
    CACHE_ID=iphone13
  ;;
  # iPhone 13 Mini, iPhone 13, iPhone 13 Pro, iPhone 13 Pro Max; iOS 15.0.
  iPhone14,4,15.0|iPhone14,5,15.0|iPhone14,2,15.0|iPhone14,3,15.0)
    RAMDISK=038-42528-639
    CACHE_ID=iphone14
  ;;
  # iPhone 14, iPhone 14 Plus; iOS 16.0.
  iPhone14,7,16.0|iPhone14,8,16.0)
    RAMDISK=098-08840-001
    CACHE_ID=iphone14b
  ;;
  # iPhone 14 Pro, iPhone 14 Pro Max; iOS 16.0.
  iPhone15,2,16.0|iPhone15,3,16.0)
    RAMDISK=098-08840-001
    CACHE_ID=iphone15
  ;;
  # iPhone 15, iPhone 15 Plus; iOS 17.0.2
  iPhone15,4,17.0.2|iPhone15,5,17.0.2)
    RAMDISK=078-28142-722
    CACHE_ID=iphone15b
    SPTM_ID=t8120
  ;;
  # iPhone 15 Pro, iPhone 15 Pro Max; iOS 17.0.2
  iPhone16,1,17.0.2|iPhone16,2,17.0.2)
    RAMDISK=078-28142-722
    CACHE_ID=iphone16
    SPTM_ID=t8122
  ;;
  # iPhone 16, iPhone 16 Plus, iPhone 16 Pro, iPhone 16 Pro Max; iOS 18.0
  iPhone17,3,18.0|iPhone17,4,18.0|iPhone17,1,18.0|iPhone17,2,18.0)
    RAMDISK=044-37483-002
    CACHE_ID=iphone17
    SPTM_ID=t8140
  ;;
  # iPhone Air; iOS 26.0
  iPhone18,4,26.0)
    RAMDISK=090-88917-698
    CACHE_ID=d23
    SPTM_ID=t8150
  ;;
  # iPhone 17; iOS 26.0
  iPhone18,3,26.0)
    RAMDISK=090-88917-698
    CACHE_ID=v57
    SPTM_ID=t8150
  ;;
  # iPhone 17 Pro; iOS 26.0
  iPhone18,1,26.0)
    RAMDISK=090-88917-698
    CACHE_ID=v53
    SPTM_ID=t8150
  ;;
  # iPhone 17 Pro Max; iOS 26.0
  iPhone18,2,26.0)
    RAMDISK=090-88917-698
    CACHE_ID=v54
    SPTM_ID=t8150
  ;;
  # iPhone 18 Pro; iOS 27.0
  iPhone19,2,27.0)
    RAMDISK=094-72340-463
    CACHE_ID=v6x-pandia
    SPTM_ID=t8160
  ;;
  # iPhone 18 Pro Max (US); iOS 27.0
  iPhone19,3,27.0)
    RAMDISK=094-72340-463
    CACHE_ID=v64
    SPTM_ID=t8160
  ;;
  # iPhone 18 Pro Max; iOS 27.0
  iPhone19,7,27.0)
    RAMDISK=094-72340-463
    CACHE_ID=v6x-pandia
    SPTM_ID=t8160
  ;;
  *)
    echo "$EMSG Unrecognized ID or version: $IPHONE_ID $IOS_VERSION" >&2; exit 1;
  ;;
esac

echo 'IPSW:'         $IPSW
echo 'Board Config:' $BOARD_CONFIG
echo 'Version:'      $IOS_VERSION
echo 'Board ID:'     $BUILD_ID
echo 'RAM Disk:'     $RAMDISK
echo 'Cache ID:'     $CACHE_ID
echo 'SPTM ID:'      $SPTM_ID
echo 'Destination:'  $EXTRACT_DIR

BOARD_CONFIG="${BOARD_CONFIG,,}"

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
    EXTRACT="^(BuildManifest[.]plist|kernelcache[.]release[.]$CACHE_ID|Firmware/all_flash/DeviceTree[.]d221ap[.]im4p|$RAMDISK[.]dmg)$"
  ;;
  # iPhone XS;             iOS 12.0.
  # iPhone XS Max (China); iOS 12.0.
  # iPhone XS Max;         iOS 12.0.
  # iPhone 11;             iOS 13.0.
  # iPhone 11 Pro;         iOS 13.0.
  # iPhone 11 Pro Max;     iOS 13.0.
  # iPhone 12 Mini;        iOS 14.1.
  # iPhone 12;             iOS 14.1.
  # iPhone 12 Pro;         iOS 14.1.
  # iPhone 12 Pro Max;     iOS 14.1.
  # iPhone 13 Mini;        iOS 15.0.
  # iPhone 13;             iOS 15.0.
  # iPhone 13 Pro;         iOS 15.0.
  # iPhone 13 Pro Max;     iOS 15.0.
  # iPhone 14;             iOS 16.0.
  # iPhone 14 Plus;        iOS 16.0.
  # iPhone 14 Pro;         iOS 16.0.
  # iPhone 14 Pro Max;     iOS 16.0.
  iPhone11,2,12.0|\
  iPhone11,4,12.0|\
  iPhone11,6,12.0|\
  iPhone12,1,13.0|\
  iPhone12,3,13.0|\
  iPhone12,5,13.0|\
  iPhone13,1,14.1|\
  iPhone13,2,14.1|\
  iPhone13,3,14.1|\
  iPhone13,4,14.1|\
  iPhone14,4,15.0|\
  iPhone14,5,15.0|\
  iPhone14,2,15.0|\
  iPhone14,3,15.0|\
  iPhone14,7,16.0|\
  iPhone14,8,16.0|\
  iPhone15,2,16.0|\
  iPhone15,3,16.0)
    EXTRACT="^(BuildManifest[.]plist|kernelcache[.]release[.]$CACHE_ID|Firmware/all_flash/DeviceTree[.]$BOARD_CONFIG[.]im4p|$RAMDISK[.]dmg|Firmware/$RAMDISK[.]dmg[.]trustcache)$"
  ;;
  # iPhone 15;              iOS 17.0.2
  # iPhone 15 Plus;         iOS 17.0.2
  # iPhone 15 Pro;          iOS 17.0.2
  # iPhone 15 Pro Max;      iOS 17.0.2
  # iPhone 16;              iOS 18.0
  # iPhone 16 Plus;         iOS 18.0
  # iPhone 16 Pro;          iOS 18.0
  # iPhone 16 Pro Max;      iOS 18.0
  # iPhone Air;             iOS 26.0
  # iPhone 17;              iOS 26.0
  # iPhone 17 Pro;          iOS 26.0
  # iPhone 17 Pro Max;      iOS 26.0
  # iPhone 18 Pro;          iOS 27.0
  # iPhone 18 Pro Max (US); iOS 27.0
  # iPhone 18 Pro Max;      iOS 27.0
  iPhone15,4,17.0.2|\
  iPhone15,5,17.0.2|\
  iPhone16,1,17.0.2|\
  iPhone16,2,17.0.2|\
  iPhone17,3,18.0|\
  iPhone17,4,18.0|\
  iPhone17,1,18.0|\
  iPhone17,2,18.0|\
  iPhone18,4,26.0|\
  iPhone18,3,26.0|\
  iPhone18,1,26.0|\
  iPhone18,2,26.0|\
  iPhone19,2,27.0|\
  iPhone19,3,27.0|\
  iPhone19,7,27.0)
    EXTRACT="^(BuildManifest[.]plist|kernelcache[.]release[.]$CACHE_ID|Firmware/all_flash/DeviceTree[.]$BOARD_CONFIG[.]im4p|$RAMDISK[.]dmg|Firmware/$RAMDISK[.]dmg[.]trustcache|Firmware/sptm[.]$SPTM_ID[.]release[.]im4p|Firmware/txm[.]iphoneos[.]release[.]im4p)$"
  ;;
  *)
    echo "$EMSG Unsupported ID or version: $IPHONE_ID $IOS_VERSION" >&2; exit 1;
  ;;
esac

ipsw --no-color extract --pattern $EXTRACT --output $OUTPUT_DIR $IPSW

ipsw --no-color img4 im4p extract --output $EXTRACT_DIR/kernelcache $EXTRACT_DIR/kernelcache.release.$CACHE_ID

ipsw --no-color img4 im4p extract --output $EXTRACT_DIR/devicetree.adt $EXTRACT_DIR/Firmware/all_flash/DeviceTree.$BOARD_CONFIG.im4p

ipsw --no-color img4 im4p extract --output $EXTRACT_DIR/restore.dmg $EXTRACT_DIR/$RAMDISK.dmg

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
  ;;
  *)
    ipsw --no-color img4 im4p extract --output $EXTRACT_DIR/restore.trustcache $EXTRACT_DIR/Firmware/$RAMDISK.dmg.trustcache
  ;;
esac

case $IPHONE_ID in
  iPhone15,4|iPhone15,5|\
  iPhone16,1|iPhone16,2|\
  iPhone17,3|iPhone17,4|iPhone17,2|iPhone17,1|\
  iPhone18,4|iPhone18,3|iPhone18,2|iPhone18,1|\
  iPhone19,2|iPhone19,3|iPhone19,7)
    ipsw --no-color img4 im4p extract --output $EXTRACT_DIR/sptm $EXTRACT_DIR/Firmware/sptm.$SPTM_ID.release.im4p
    ipsw --no-color img4 im4p extract --output $EXTRACT_DIR/txm  $EXTRACT_DIR/Firmware/txm.iphoneos.release.im4p
  ;;
  *)
  ;;
esac

echo "Extracted the files to: $EXTRACT_DIR"
