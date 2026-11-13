#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 3 ]] && { echo "Usage: $ setup-ios.sh <iPhone-ID> <iOS-version> <.ipsw>" >&2; exit 1; }

IPHONE_ID=$1
IOS_VERSION=$2

IPSW=$(realpath -m $3)
OUTPUT_DIR=$(realpath -m firmware/)

IPHONE=empty
BOARD_CONFIG=empty
BUILD_ID=empty

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
    IPHONE=iphonex
    BOARD_CONFIG=D221AP
    BUILD_ID=15B93
    EXTRACT_DIR=$OUTPUT_DIR/15B93__iPhone10,3_6
    echo "Original filename: iPhone10,6_11.1_15B93_Restore.ipsw"
  ;;
  # iPhone XS; iOS 12.0.
  iPhone11,2,12.0)
    IPHONE=iphonexs
    BOARD_CONFIG=D321AP
    BUILD_ID=16A366
    echo "Original filename: iPhone11,2_12.0_16A366_Restore.ipsw"
  ;;
  # iPhone XS Max (China); iOS 12.0.
  iPhone11,4,12.0)
    IPHONE=iphonexs
    BOARD_CONFIG=D331AP
    BUILD_ID=16A366
    EXTRACT_DIR=$OUTPUT_DIR/16A366__iPhone11,4_6
  	echo "Original filename: iPhone11,4,iPhone11,6_12.0_16A366_Restore.ipsw"
  ;;
  # iPhone XS Max; iOS 12.0.
  iPhone11,6,12.0)
    IPHONE=iphonexs
    BOARD_CONFIG=D331pAP
    BUILD_ID=16A366
  	echo "Original filename: iPhone11,4,iPhone11,6_12.0_16A366_Restore.ipsw"
  ;;
  # iPhone 11; iOS 13.0.
  iPhone12,1,13.0)
    IPHONE=iphone11
    BOARD_CONFIG=N104AP
    BUILD_ID=17A577
    echo "Original filename: iPhone_13.0_17A577_Restore.ipsw"
  ;;
  # iPhone 11 Pro; iOS 13.0.
  iPhone12,3,13.0)
    IPHONE=iphone11
    BOARD_CONFIG=D421AP
    BUILD_ID=17A577
    EXTRACT_DIR=$OUTPUT_DIR/17A577__iPhone12,3_5
    echo "Original filename: iPhone12,3,iPhone12,5_13.0_17A577_Restore.ipsw"
  ;;
  # iPhone 11 Pro Max; iOS 13.0.
  iPhone12,5,13.0)
    IPHONE=iphone11
    BOARD_CONFIG=D431AP
    BUILD_ID=17A577
    EXTRACT_DIR=$OUTPUT_DIR/17A577__iPhone12,3_5
    echo "Original filename: iPhone12,3,iPhone12,5_13.0_17A577_Restore.ipsw"
  ;;
  # iPhone 12 Mini; iOS 14.1.
  iPhone13,1,14.1)
    IPHONE=iphone12
    BOARD_CONFIG=D52gAP
    BUILD_ID=18A8395
    echo "Original filename: iPhone13,1_14.1_18A8395_Restore.ipsw"
  ;;
  # iPhone 12; iOS 14.1.
  iPhone13,2,14.1)
    IPHONE=iphone12
    BOARD_CONFIG=D53gAP
    BUILD_ID=18A8395
    echo "Original filename: iPhone13,2_14.1_18A8395_Restore.ipsw"
  ;;
  # iPhone 12 Pro; iOS 14.1.
  iPhone13,3,14.1)
    IPHONE=iphone12
    BOARD_CONFIG=D53pAP
    BUILD_ID=18A8395
    echo "Original filename: iPhone13,3_14.1_18A8395_Restore.ipsw"
  ;;
  # iPhone 12 Pro Max; iOS 14.1.
  iPhone13,4,14.1)
    IPHONE=iphone12
    BOARD_CONFIG=D54pAP
    BUILD_ID=18A8395
    echo "Original filename: iPhone13,4_14.1_18A8395_Restore.ipsw"
  ;;
  # iPhone 13 Mini; iOS 15.0.
  iPhone14,4,15.0)
    IPHONE=iphone13
    BOARD_CONFIG=D16AP
    BUILD_ID=19A346
    echo "Original filename: iPhone14,4_15.0_19A346_Restore.ipsw"
  ;;
  # iPhone 13; iOS 15.0.
  iPhone14,5,15.0)
    IPHONE=iphone13
    BOARD_CONFIG=D17AP
    BUILD_ID=19A346
    echo "Original filename: iPhone14,5_15.0_19A346_Restore.ipsw"
  ;;
  # iPhone 13 Pro; iOS 15.0.
  iPhone14,2,15.0)
    #IPHONE=iphone_13_pro
    IPHONE=iphone13
    BOARD_CONFIG=D63AP
    BUILD_ID=19A346
    echo "Original filename: iPhone14,2_15.0_19A346_Restore.ipsw"
  ;;
  # iPhone 13 Pro Max; iOS 15.0.
  iPhone14,3,15.0)
    IPHONE=iphone13
    BOARD_CONFIG=D64AP
    BUILD_ID=19A346
    echo "Original filename: iPhone14,3_15.0_19A346_Restore.ipsw"
  ;;
  # iPhone 14; iOS 16.0.
  iPhone14,7,16.0)
    IPHONE=iphone14
    BOARD_CONFIG=D27AP
    BUILD_ID=20A362
    echo "Original filename: iPhone14,7_16.0_20A362_Restore.ipsw"
  ;;
  # iPhone 14 Plus; iOS 16.0.
  iPhone14,8,16.0)
    IPHONE=iphone14
    BOARD_CONFIG=D28AP
    BUILD_ID=20A362
    echo "Original filename: iPhone14,8_16.0_20A362_Restore.ipsw"
  ;;
  # iPhone 14 Pro; iOS 16.0.
  iPhone15,2,16.0)
    IPHONE=iphone14
    BOARD_CONFIG=D73AP
    BUILD_ID=20A362
    echo "Original filename: iPhone15,2_16.0_20A362_Restore.ipsw"
  ;;
  # iPhone 14 Pro Max; iOS 16.0.
  iPhone15,3,16.0)
    IPHONE=iphone14
    BOARD_CONFIG=D74AP
    BUILD_ID=20A362
    echo "Original filename: iPhone15,3_16.0_20A362_Restore.ipsw"
  ;;
  # iPhone 15; iOS 17.0.2
  iPhone15,4,17.0.2)
    IPHONE=iphone15
    BOARD_CONFIG=D37AP
    BUILD_ID=21A350
    echo "Original filename: iPhone15,4_17.0.2_21A350_Restore.ipsw"
  ;;
  # iPhone 15 Plus; iOS 17.0.2
  iPhone15,5,17.0.2)
    IPHONE=iphone15
    BOARD_CONFIG=D38AP
    BUILD_ID=21A350
    echo "Original filename: iPhone15,5_17.0.2_21A350_Restore.ipsw"
  ;;
  # iPhone 15 Pro; iOS 17.0.2
  iPhone16,1,17.0.2)
    IPHONE=iphone15
    BOARD_CONFIG=D83AP
    BUILD_ID=21A350
    echo "Original filename: iPhone16,1_17.0.2_21A350_Restore.ipsw"
  ;;
  # iPhone 15 Pro Max; iOS 17.0.2
  iPhone16,2,17.0.2)
    IPHONE=iphone15
    BOARD_CONFIG=D84AP
    BUILD_ID=21A350
    echo "Original filename: iPhone16,2_17.0.2_21A350_Restore.ipsw"
  ;;
  # iPhone 16; iOS 18.0
  iPhone17,3,18.0)
    IPHONE=iphone16
    BOARD_CONFIG=D47AP
    BUILD_ID=22A3354
    echo "Original filename: iPhone17,3_18.0_22A3354_Restore.ipsw"
  ;;
  # iPhone 16 Plus; iOS 18.0
  iPhone17,4,18.0)
    IPHONE=iphone16
    BOARD_CONFIG=D48AP
    BUILD_ID=22A3354
    echo "Original filename: iPhone17,4_18.0_22A3354_Restore.ipsw"
  ;;
  # iPhone 16 Pro; iOS 18.0
  iPhone17,1,18.0)
    IPHONE=iphone16
    BOARD_CONFIG=D93AP
    BUILD_ID=22A3354
    echo "Original filename: iPhone17,1_18.0_22A3354_Restore.ipsw"
  ;;
  # iPhone 16 Pro Max; iOS 18.0
  iPhone17,2,18.0)
    IPHONE=iphone16
    BOARD_CONFIG=D94AP
    BUILD_ID=22A3354
    echo "Original filename: iPhone17,2_18.0_22A3354_Restore.ipsw"
  ;;
  # iPhone Air; iOS 26.0
  iPhone18,4,26.0)
    IPHONE=iphone17
    BOARD_CONFIG=D23AP
    BUILD_ID=23A341
    echo "Original filename: iPhone18,4_26.0_23A341_Restore.ipsw"
  ;;
  # iPhone 17; iOS 26.0
  iPhone18,3,26.0)
    IPHONE=iphone17
    BOARD_CONFIG=V57AP
    BUILD_ID=23A341
    echo "Original filename: iPhone18,3_26.0_23A341_Restore.ipsw"
  ;;
  # iPhone 17 Pro; iOS 26.0
  iPhone18,1,26.0)
    IPHONE=iphone17
    BOARD_CONFIG=V53AP
    BUILD_ID=23A341
    echo "Original filename: iPhone18,1_26.0_23A341_Restore.ipsw"
  ;;
  # iPhone 17 Pro Max; iOS 26.0
  iPhone18,2,26.0)
    IPHONE=iphone17
    BOARD_CONFIG=V54AP
    BUILD_ID=23A341
    echo "Original filename: iPhone18,2_26.0_23A341_Restore.ipsw"
  ;;
  # iPhone 18 Pro; iOS 27.0
  iPhone19,2,27.0)
    IPHONE=iphone18
    BOARD_CONFIG=V63AP
    BUILD_ID=24A437
    echo "Original filename: iPhone19,2_27.0_24A437_Restore.ipsw"
  ;;
  # iPhone 18 Pro Max (US); iOS 27.0
  iPhone19,3,27.0)
    IPHONE=iphone18
    BOARD_CONFIG=V64AP
    BUILD_ID=24A437
    echo "Original filename: iPhone19,3_27.0_24A437_Restore.ipsw"
  ;;
  # iPhone 18 Pro Max; iOS 27.0
  iPhone19,7,27.0)
    IPHONE=iphone18
    BOARD_CONFIG=V64sAP
    BUILD_ID=24A437
    echo "Original filename: iPhone19,7_27.0_24A437_Restore.ipsw"
  ;;
  *)
    echo "Unsupported ID or version:" $IPHONE_ID $IOS_VERSION >&2; exit 1;
  ;;
esac

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
    EXTRACT_DIR=$OUTPUT_DIR/15B93__iPhone10,3_6
  ;;
  # iPhone XS Max (China); iOS 12.0.
  iPhone11,4,12.0)
    EXTRACT_DIR=$OUTPUT_DIR/16A366__iPhone11,4_6
  ;;
  # iPhone 11 Pro; iOS 13.0.
  iPhone12,3,13.0)
    EXTRACT_DIR=$OUTPUT_DIR/17A577__iPhone12,3_5
  ;;
  # iPhone 11 Pro Max; iOS 13.0.
  iPhone12,5,13.0)
    EXTRACT_DIR=$OUTPUT_DIR/17A577__iPhone12,3_5
  ;;
  *)
    EXTRACT_DIR=$OUTPUT_DIR/"$BUILD_ID"__"$IPHONE_ID"
  ;;
esac

mkdir -p firmware $OUTPUT_DIR

echo -e "Extracting and patching files for:\niPhone ID: $IPHONE_ID\n"\
"Board Config: $BOARD_CONFIG\niOS version: $IOS_VERSION\nBuild ID: $BUILD_ID"

bash scripts/ios/ipsw.sh $IPHONE_ID $IOS_VERSION $BUILD_ID $IPSW $OUTPUT_DIR || exit $?

bash scripts/ios/kernel_patching.sh $IPHONE_ID $IOS_VERSION $EXTRACT_DIR || exit $?

bash scripts/ios/userland.sh $IPHONE $IOS_VERSION $EXTRACT_DIR || exit $?

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
  ;;
  *)
    bash scripts/ios/trustcache.sh $IPHONE $EXTRACT_DIR || exit $?
  ;;
esac

bash scripts/ios/ramdisk.sh $IPHONE $IPHONE_ID $IOS_VERSION $EXTRACT_DIR || exit $?

echo "Finished initializing the environment for $IPHONE with ID $IPHONE_ID"\
     "on iOS $IOS_VERSION. Relevant files reside at: $EXTRACT_DIR"
