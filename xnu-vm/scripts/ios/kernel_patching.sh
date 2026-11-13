#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 3 ]] && { echo "Usage: $ kernel_patching.sh <iPhone-ID>" \
                         "<iOS-version> <extracted-dir>" >&2; exit 1; }

EMSG="error:"

IPHONE_ID=$1
IOS_VERSION=$2
FIRMWARE=$3

WD=$PWD

cd $FIRMWARE

cmp -s kernelcache kernelcache.patched || cp -n --reflink=auto kernelcache kernelcache.patched
chmod u+w kernelcache.patched

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X (Global); iOS 11.1
  # iPhone X (GSM);    iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)

    test "$(od -An -tx1 -j $((0xd5f32c)) -N4 kernelcache | tr -d ' \n')" = f85fbca9 \
    || echo "WARNING: Unexpected bytes at: 0xd5f32c"
    test "$(od -An -tx1 -j $((0xd5f330)) -N4 kernelcache | tr -d ' \n')" = f65701a9 \
    || echo "WARNING: Unexpected bytes at: 0xd5f330"

    # Admit the locally signed PID1 through the iOS 11 static trust lookup,
    # consistently across signature validation and exec policy.
    # mov w0, #1
    printf '\x20\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0xd5f32c)) conv=notrunc status=none
    # Return before the replaced trust lookup prologue allocates a stack frame.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0xd5f330)) conv=notrunc status=none

  ;;

  # iPhone XS;             iOS 12.0.
  # iPhone XS Max (China); iOS 12.0.
  # iPhone XS Max;         iOS 12.0.
  iPhone11,2,12.0|\
  iPhone11,4,12.0|\
  iPhone11,6,12.0)

    test "$(od -An -tx1 -j $((0xe89e7c))  -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0xe89e7c"
    test "$(od -An -tx1 -j $((0x1052478)) -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0x1052478"
    test "$(od -An -tx1 -j $((0x10e69cc)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x10e69cc"

    # Poll the absent IORTC service immediately in the inlined boot path.
    # mov x1, #0
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0xe89e7c)) conv=notrunc status=none
    # Poll the absent IORTC service immediately in IOKitInitializeTime.
    # mov x1, #0
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0x1052478)) conv=notrunc status=none
    # Return from IOSecureBSDRoot because this direct boot machine has no
    # platform root authentication service.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x10e69cc)) conv=notrunc status=none

  ;;

  # iPhone 11; iOS 13.0.
  iPhone12,1,13.0)

    test "$(od -An -tx1 -j $((0x10e9228)) -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0x10e9228"
    test "$(od -An -tx1 -j $((0x11627f0)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x11627f0"

    # Poll the unavailable IORTC service immediately.
    # mov x1, #0
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0x10e9228)) conv=notrunc status=none
    # Omit the unsupported platform root authentication hook for direct RAM
    # disk boot.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x11627f0)) conv=notrunc status=none

  ;;

  # iPhone 11 Pro; iOS 13.0.
  # iPhone 11 Pro Max; iOS 13.0.
  iPhone12,3,13.0|\
  iPhone12,5,13.0)

    test "$(od -An -tx1 -j $((0x10f1228)) -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0x10f1228"
    test "$(od -An -tx1 -j $((0x116a7f0)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x116a7f0"

    # Poll the unavailable IORTC service immediately.
    # mov x1, #0
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0x10f1228)) conv=notrunc status=none
    # Omit the unsupported platform root authentication hook for direct RAM
    # disk boot.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x116a7f0)) conv=notrunc status=none

  ;;

  # iPhone 12 Mini;    iOS 14.1.
  # iPhone 12;         iOS 14.1.
  # iPhone 12 Pro;     iOS 14.1.
  # iPhone 12 Pro Max; iOS 14.1.
  iPhone13,1,14.1|\
  iPhone13,2,14.1|\
  iPhone13,3,14.1|\
  iPhone13,4,14.1)

    test "$(od -An -tx1 -j $((0x1138908)) -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0x1138908"
    test "$(od -An -tx1 -j $((0x1200fb8)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x1200fb8"

    # Poll the unavailable IORTC service immediately.
    # mov x1, #0
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0x1138908)) conv=notrunc status=none

    # Omit the unsupported platform root authentication hook for direct RAM
    # disk boot.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x1200fb8)) conv=notrunc status=none

  ;;

  # iPhone 13 Mini;    iOS 15.0.
  # iPhone 13;         iOS 15.0.
  # iPhone 13 Pro;     iOS 15.0.
  # iPhone 13 Pro Max; iOS 15.0.
  iPhone14,4,15.0|\
  iPhone14,5,15.0|\
  iPhone14,2,15.0|\
  iPhone14,3,15.0)

    test "$(od -An -tx1 -j $((0x11d40a4)) -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0x11d40a4"
    test "$(od -An -tx1 -j $((0x12a6730)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x12a6730"

    # Poll the unavailable IORTC service immediately.
    # mov x1, #0
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0x11d40a4)) conv=notrunc status=none

    # Omit the unsupported platform root authentication hook for direct RAM
    # disk boot.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x12a6730)) conv=notrunc status=none

  ;;

  # iPhone 14;      iOS 16.0.
  # iPhone 14 Plus; iOS 16.0.
  iPhone14,7,16.0|\
  iPhone14,8,16.0)

    test "$(od -An -tx1 -j $((0x132c434)) -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0x132c434"
    test "$(od -An -tx1 -j $((0x13fb920)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x13fb920"
    test "$(od -An -tx1 -j $((0x1ec4de0)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x1ec4de0"
    test "$(od -An -tx1 -j $((0x1ec4de4)) -N4 kernelcache | tr -d ' \n')" = fa67bba9 \
    || echo "WARNING: Unexpected bytes at: 0x1ec4de4"

    # Poll the unavailable IORTC service immediately.
    # RTC wait: mov x1, #0.
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0x132c434)) conv=notrunc status=none

    # Omit the unsupported platform root authentication hook for direct RAM
    # disk boot.
    # Platform root authentication hook: ret.
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x13fb920)) conv=notrunc status=none

    # Return ENOENT for the unavailable Image4 ignition metadata query instead
    # of waiting for unmodeled platform readiness.
    # Missing ignition metadata: mov w0, #2; ret
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x1ec4de0)) conv=notrunc status=none

    # Return before the original handler creates a stack frame.
    # dyld uses its no blob fallback.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x1ec4de4)) conv=notrunc status=none

  ;;

  # iPhone 14 Pro;     iOS 16.0.
  # iPhone 14 Pro Max; iOS 16.0.
  iPhone15,2,16.0|\
  iPhone15,3,16.0)

    test "$(od -An -tx1 -j $((0x1324330)) -N4 kernelcache | tr -d ' \n')" = c100c0f2 \
    || echo "WARNING: Unexpected bytes at: 0x1324330"
    test "$(od -An -tx1 -j $((0x13f381c)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x13f381c"
    test "$(od -An -tx1 -j $((0x1eba7d0)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x1eba7d0"
    test "$(od -An -tx1 -j $((0x1eba7d4)) -N4 kernelcache | tr -d ' \n')" = fa67bba9 \
    || echo "WARNING: Unexpected bytes at: 0x1eba7d4"

    # Poll the unavailable IORTC service immediately.
    # RTC wait: mov x1, #0.
    printf '\x01\x00\x80\xd2' | dd of=kernelcache.patched bs=1 seek=$((0x1324330)) conv=notrunc status=none

    # Omit the unsupported platform root authentication hook for direct RAM
    # disk boot.
    # Platform root authentication hook: ret.
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x13f381c)) conv=notrunc status=none

    # Return ENOENT for the unavailable Image4 ignition metadata query instead
    # of waiting for unmodeled platform readiness.
    # Missing ignition metadata: mov w0, #2; ret.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x1eba7d0)) conv=notrunc status=none

    # Return before the original handler creates a stack frame.
    # dyld uses its no blob fallback.
    # ret
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x1eba7d4)) conv=notrunc status=none

  ;;

  # iPhone 15;      iOS 17.0.2
  # iPhone 15 Plus; iOS 17.0.2
  iPhone15,4,17.0.2|\
  iPhone15,5,17.0.2)

    test "$(od -An -tx1 -j $((0x1dc18f0)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x1dc18f0"
    test "$(od -An -tx1 -j $((0x1dc18f4)) -N4 kernelcache | tr -d ' \n')" = fa67bba9 \
    || echo "WARNING: Unexpected bytes at: 0x1dc18f4"

    # Return ENOENT for the unavailable Image4 ignition metadata query.
    # dyld can use its no blob fallback.
    # mov w0, #2: Return ENOENT for the missing metadata.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x1dc18f0)) conv=notrunc status=none

    # Return before the original handler creates a stack frame or waits for
    # unmodeled platform readiness.
    # ret: Return before the original handler changes its stack.
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x1dc18f4)) conv=notrunc status=none

  ;;

  # iPhone 15 Pro;     iOS 17.0.2
  # iPhone 15 Pro Max; iOS 17.0.2
  iPhone16,1,17.0.2|\
  iPhone16,2,17.0.2)

    test "$(od -An -tx1 -j $((0x1e73820)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x1e73820"
    test "$(od -An -tx1 -j $((0x1e73824)) -N4 kernelcache | tr -d ' \n')" = fa67bba9 \
    || echo "WARNING: Unexpected bytes at: 0x1e73824"

    # Return ENOENT for the unavailable Image4 ignition metadata query.
    # dyld can use its no blob fallback.
    # mov w0, #2: Return ENOENT for the missing metadata.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x1e73820)) conv=notrunc status=none

    # Return before the original handler creates a stack frame or waits for
    # unmodeled platform readiness.
    # ret: Return before the original handler changes its stack.
    printf '\xc0\x03\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x1e73824)) conv=notrunc status=none

  ;;

  # iPhone 16;         iOS 18.0
  # iPhone 16 Plus;    iOS 18.0
  # iPhone 16 Pro;     iOS 18.0
  # iPhone 16 Pro Max; iOS 18.0
  iPhone17,3,18.0|\
  iPhone17,4,18.0|\
  iPhone17,1,18.0|\
  iPhone17,2,18.0)

    test "$(od -An -tx1 -j $((0x217ded4)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x217ded4"
    test "$(od -An -tx1 -j $((0x217ded8)) -N4 kernelcache | tr -d ' \n')" = ff8302d1 \
    || echo "WARNING: Unexpected bytes at: 0x217ded8"
    test "$(od -An -tx1 -j $((0x217dedc)) -N4 kernelcache | tr -d ' \n')" = f85f06a9 \
    || echo "WARNING: Unexpected bytes at: 0x217dedc"

    # After the PACIBSP landing instruction, report ENOENT for the absent
    # Image4 ignition blob on the development RAM disk.
    # mov w0, #2: Report that the ignition metadata is absent.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x217ded8)) conv=notrunc status=none

    # Return with the matching LR authentication before the original stack
    # frame is allocated.
    # retab: Authenticate LR and return. The original PACIBSP is preserved.
    printf '\xff\x0f\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x217dedc)) conv=notrunc status=none

  ;;

  # iPhone Air; iOS 26.0
  iPhone18,4,26.0)

    test "$(od -An -tx1 -j $((0x2574dd8)) -N4 kernelcache | tr -d ' \n')" = ff8302d1 \
    || echo "WARNING: Unexpected bytes at: 0x2574dd8"
    test "$(od -An -tx1 -j $((0x2574ddc)) -N4 kernelcache | tr -d ' \n')" = f85f06a9 \
    || echo "WARNING: Unexpected bytes at: 0x2574ddc"

    # After the PACIBSP landing instruction, report ENOENT for the absent
    # Image4 ignition blob on the development RAM disk.
    # mov w0, #2: Report that the ignition metadata is absent.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x2574dd8)) conv=notrunc status=none

    # Return with the matching LR authentication before the original stack
    # frame is allocated.
    # retab: Authenticate LR and return. The original PACIBSP is preserved.
    printf '\xff\x0f\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x2574ddc)) conv=notrunc status=none

  ;;

  # iPhone 17;         iOS 26.0
  # iPhone 17 Pro;     iOS 26.0
  # iPhone 17 Pro Max; iOS 26.0
  iPhone18,3,26.0|\
  iPhone18,1,26.0|\
  iPhone18,2,26.0)

    test "$(od -An -tx1 -j $((0x257a794)) -N4 kernelcache | tr -d ' \n')" = 7f2303d5 \
    || echo "WARNING: Unexpected bytes at: 0x257a794"
    test "$(od -An -tx1 -j $((0x257a798)) -N4 kernelcache | tr -d ' \n')" = ff8302d1 \
    || echo "WARNING: Unexpected bytes at: 0x257a798"
    test "$(od -An -tx1 -j $((0x257a79c)) -N4 kernelcache | tr -d ' \n')" = f85f06a9 \
    || echo "WARNING: Unexpected bytes at: 0x257a79c"

    # Return with the matching LR authentication before the original stack
    # frame is allocated.
    # mov w0, #2: Report that the ignition metadata is absent.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x257a798)) conv=notrunc status=none

    # After the PACIBSP landing instruction, report ENOENT for the absent
    # Image4 ignition blob on the development RAM disk.
    # retab: Authenticate LR and return. The original PACIBSP is preserved.
    printf '\xff\x0f\x5f\xd6' | dd of=kernelcache.patched bs=1 seek=$((0x257a79c)) conv=notrunc status=none

  ;;

  # iPhone 18 Pro;     iOS 27.0
  # iPhone 18 Pro Max; iOS 27.0
  iPhone19,2,27.0|\
  iPhone19,7,27.0)

    # Original BTI and PACIBSPPC landing sequence. Preserve these 8 bytes.
    test "$(od -An -tx1 -j $((0x1feddf0)) -N8 kernelcache | tr -d ' \n')" = 5f2403d5fea7c1da \
    || echo "WARNING: Unexpected bytes at: 0x1feddf0"

    test "$(od -An -tx1 -j $((0x1feddf8)) -N4 kernelcache | tr -d ' \n')" = ffc302d1 \
    || echo "WARNING: Unexpected bytes at: 0x1feddf8"
    test "$(od -An -tx1 -j $((0x1feddfc)) -N4 kernelcache | tr -d ' \n')" = fa6706a9 \
    || echo "WARNING: Unexpected bytes at: 0x1feddfc"

    # Report ENOENT after the original BTI and PACIBSPPC landing sequence for
    # the unavailable development ignition blob.
    # mov w0, #2: report that the ignition metadata is absent.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x1feddf8)) conv=notrunc status=none

    # Authenticate the LR with SP and the original PACIBSPPC address before
    # returning.
    # retabsppc #-8: Authenticate using SP and the original signing
    # instruction PC.
    printf '\x5f\x00\x20\x55' | dd of=kernelcache.patched bs=1 seek=$((0x1feddfc)) conv=notrunc status=none

  ;;

  # iPhone 18 Pro Max (US); iOS 27.0
  iPhone19,3,27.0)

    test "$(od -An -tx1 -j $((0x1fee9f8)) -N4 kernelcache | tr -d ' \n')" = ffc302d1 \
    || echo "WARNING: Unexpected bytes at: 0x1fee9f8"
    test "$(od -An -tx1 -j $((0x1fee9fc)) -N4 kernelcache | tr -d ' \n')" = fa6706a9 \
    || echo "WARNING: Unexpected bytes at: 0x1fee9fc"

    # Report ENOENT after the original BTI and PACIBSPPC landing sequence for
    # the unavailable development ignition blob.
    # mov w0, #2: report that the ignition metadata is absent.
    printf '\x40\x00\x80\x52' | dd of=kernelcache.patched bs=1 seek=$((0x1fee9f8)) conv=notrunc status=none

    # Authenticate the LR with SP and the original PACIBSPPC address before
    # returning.
    # retabsppc #-8: Authenticate using SP and the original signing
    # instruction PC.
    printf '\x5f\x00\x20\x55' | dd of=kernelcache.patched bs=1 seek=$((0x1fee9fc)) conv=notrunc status=none

  ;;

  *)
    echo "$EMSG Unsupported ID or version: $IPHONE_ID $IOS_VERSION" >&2; exit 1;
  ;;
esac

echo "Successfully patched $IPHONE_ID's kernel for iOS $IOS_VERSION at $FIRMWARE"

cd $WD

