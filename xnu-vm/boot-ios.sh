#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 3 ]] && { echo "Usage: $ boot-ios.sh <iPhone-ID> <iOS-version> <extracted-dir>" >&2; exit 1; }

IPHONE_ID=$1
IOS_VERSION=$2
FIRMWARE=$3

FIRMWARE=${FIRMWARE%/}

SPTM=$FIRMWARE/sptm
TXM=$FIRMWARE/txm

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
    IPHONE=iphonex
  ;;
  # iPhone XS; iOS 12.0.
  iPhone11,2,12.0)
    IPHONE=iphonexs
  ;;
  # iPhone XS Max (China); iOS 12.0.
  iPhone11,4,12.0)
    IPHONE=iphonexs
  ;;
  # iPhone XS Max; iOS 12.0.
  iPhone11,6,12.0)
    IPHONE=iphonexs
  ;;
  # iPhone 11; iOS 13.0.
  iPhone12,1,13.0)
    IPHONE=iphone11
  ;;
  # iPhone 11 Pro; iOS 13.0.
  iPhone12,3,13.0)
    IPHONE=iphone11
  ;;
  # iPhone 11 Pro Max; iOS 13.0.
  iPhone12,5,13.0)
    IPHONE=iphone11
  ;;
  # iPhone 12 Mini; iOS 14.1.
  iPhone13,1,14.1)
    IPHONE=iphone12
  ;;
  # iPhone 12; iOS 14.1.
  iPhone13,2,14.1)
    IPHONE=iphone12
  ;;
  # iPhone 12 Pro; iOS 14.1.
  iPhone13,3,14.1)
    IPHONE=iphone12
  ;;
  # iPhone 12 Pro Max; iOS 14.1.
  iPhone13,4,14.1)
    IPHONE=iphone12
  ;;
  # iPhone 13 Mini; iOS 15.0.
  iPhone14,4,15.0)
    IPHONE=iphone13
  ;;
  # iPhone 13; iOS 15.0.
  iPhone14,5,15.0)
    IPHONE=iphone13
  ;;
  # iPhone 13 Pro; iOS 15.0.
  iPhone14,2,15.0)
    #IPHONE=iphone_13_pro
    IPHONE=iphone13
  ;;
  # iPhone 13 Pro Max; iOS 15.0.
  iPhone14,3,15.0)
    IPHONE=iphone13
  ;;
  # iPhone 14; iOS 16.0.
  iPhone14,7,16.0)
    IPHONE=iphone14
  ;;
  # iPhone 14 Plus; iOS 16.0.
  iPhone14,8,16.0)
    IPHONE=iphone14
  ;;
  # iPhone 14 Pro; iOS 16.0.
  iPhone15,2,16.0)
    IPHONE=iphone14
  ;;
  # iPhone 14 Pro Max; iOS 16.0.
  iPhone15,3,16.0)
    IPHONE=iphone14
  ;;
  # iPhone 15; iOS 17.0.2
  iPhone15,4,17.0.2)
    IPHONE=iphone15
  ;;
  # iPhone 15 Plus; iOS 17.0.2
  iPhone15,5,17.0.2)
    IPHONE=iphone15
  ;;
  # iPhone 15 Pro; iOS 17.0.2
  iPhone16,1,17.0.2)
    IPHONE=iphone15
  ;;
  # iPhone 15 Pro Max; iOS 17.0.2
  iPhone16,2,17.0.2)
    IPHONE=iphone15
  ;;
  # iPhone 16; iOS 18.0
  iPhone17,3,18.0)
    IPHONE=iphone16
  ;;
  # iPhone 16 Plus; iOS 18.0
  iPhone17,4,18.0)
    IPHONE=iphone16
  ;;
  # iPhone 16 Pro; iOS 18.0
  iPhone17,1,18.0)
    IPHONE=iphone16
  ;;
  # iPhone 16 Pro Max; iOS 18.0
  iPhone17,2,18.0)
    IPHONE=iphone16
  ;;
  # iPhone Air; iOS 26.0
  iPhone18,4,26.0)
    IPHONE=iphone17
  ;;
  # iPhone 17; iOS 26.0
  iPhone18,3,26.0)
    IPHONE=iphone17
  ;;
  # iPhone 17 Pro; iOS 26.0
  iPhone18,1,26.0)
    IPHONE=iphone17
  ;;
  # iPhone 17 Pro Max; iOS 26.0
  iPhone18,2,26.0)
    IPHONE=iphone17
  ;;
  # iPhone 18 Pro; iOS 27.0
  iPhone19,2,27.0)
    IPHONE=iphone18
  ;;
  # iPhone 18 Pro Max (US); iOS 27.0
  iPhone19,3,27.0)
    IPHONE=iphone18
  ;;
  # iPhone 18 Pro Max; iOS 27.0
  iPhone19,7,27.0)
    IPHONE=iphone18
  ;;
  *)
    echo "Unsupported ID or version:" $IPHONE_ID $IOS_VERSION >&2; exit 1;
  ;;
esac

TRUSTCACHE="$FIRMWARE"/$IPHONE-shell.trustcache

TRUSTCACHE=${TRUSTCACHE//,/,,}
SPTM=${SPTM//,/,,}
TXM=${TXM//,/,,}

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
    qemu/build/qemu-system-aarch64                              \
    -M       "$IPHONE,development-ramdisk=on"                   \
    -accel   tcg                                                \
    -smp     1                                                  \
    -m       4G                                                 \
    -display none                                               \
    -monitor none                                               \
    -nodefaults                                                 \
    -no-reboot                                                  \
    -kernel  $FIRMWARE/kernelcache.patched                      \
    -dtb     $FIRMWARE/devicetree.adt                           \
    -initrd  $FIRMWARE/$IPHONE-shell.dmg                        \
    -append  'rd=md0 -v serial=3 debug=0x144 keepsyms=1'        \
    -chardev stdio,id=terminal                                  \
    -serial  chardev:terminal                                   #\
    #-gdb tcp:127.0.0.1:1234                                     \
    #-S                                                          \
    #-chardev stdio,id=terminal,logfile=serial.log,logappend=off \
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
  BOOT_ARGS='rd=md0 -v serial=3 debug=0x144 keepsyms=1'
  if [[ $IOS_VERSION == 15.0 ]]; then
    BOOT_ARGS+=' vm_compressor=0'
  fi
  qemu/build/qemu-system-aarch64                                \
    -M       "$IPHONE,trustcache=$TRUSTCACHE"                   \
    -accel   tcg                                                \
    -smp     1                                                  \
    -m       4G                                                 \
    -display none                                               \
    -monitor none                                               \
    -nodefaults                                                 \
    -no-reboot                                                  \
    -kernel  $FIRMWARE/kernelcache.patched                      \
    -dtb     $FIRMWARE/devicetree.adt                           \
    -initrd  $FIRMWARE/$IPHONE-shell.dmg                        \
    -append  "$BOOT_ARGS"                                       \
    -chardev stdio,id=terminal                                  \
    -serial  chardev:terminal                                   #\
    #-gdb tcp:127.0.0.1:1234                                     \
    #-S                                                          \
    #-chardev stdio,id=terminal,logfile=serial.log,logappend=off \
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
    qemu/build/qemu-system-aarch64 \
      -M       "$IPHONE,sptm=$SPTM,txm=$TXM,trustcache=$TRUSTCACHE"      \
      -accel   tcg                                                       \
      -smp     1                                                         \
      -m       8G                                                        \
      -display none                                                      \
      -monitor none                                                      \
      -nodefaults                                                        \
      -no-reboot                                                         \
      -kernel  $FIRMWARE/kernelcache.patched                             \
      -dtb     $FIRMWARE/devicetree.adt                                  \
      -initrd  $FIRMWARE/$IPHONE-shell.dmg                               \
      -append  'rd=md0 -v serial=3 debug=0x144 keepsyms=1 wdt=-1 cpus=1' \
      -chardev stdio,id=terminal                                         \
      -serial  chardev:terminal                                          #\
      #-gdb tcp:127.0.0.1:1234                                            \
      #-S                                                                 \
      #-chardev stdio,id=terminal,logfile=serial.log,logappend=off        \
  ;;
  *)
    echo "Unsupported ID or version:" $IPHONE_ID $IOS_VERSION >&2; exit 1;
  ;;
esac
