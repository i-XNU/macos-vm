#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 4 ]] && { echo "Usage: $ ramdisk.sh <iPhone-line> <iPhone-ID>" \
                         "<iOS-version> <extracted-dir>" >&2; exit 1; }

EMSG="error:"

IPHONE=$1
IPHONE_ID=$2
IOS_VERSION=$3
FIRMWARE=$4

WD=$PWD
cd $FIRMWARE

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
  iPhone10,3,11.1|\
  iPhone10,6,11.1)
    SIZE_FIELD=621398
    RESOURCE=57720832
  ;;
  # iPhone XS;             iOS 12.0.
  # iPhone XS Max (China); iOS 12.0.
  # iPhone XS Max;         iOS 12.0.
  iPhone11,2,12.0|\
  iPhone11,4,12.0|\
  iPhone11,6,12.0)
    SIZE_FIELD=2029528
    RESOURCE=50421760
  ;;
  # iPhone 11;         iOS 13.0.
  # iPhone 11 Pro;     iOS 13.0.
  # iPhone 11 Pro Max; iOS 13.0.
  iPhone12,1,13.0|\
  iPhone12,3,13.0|\
  iPhone12,5,13.0)
    SIZE_FIELD=1366342
    RESOURCE=33320960
  ;;
  # iPhone 12 Mini;    iOS 14.1.
  # iPhone 12;         iOS 14.1.
  # iPhone 12 Pro;     iOS 14.1.
  # iPhone 12 Pro Max; iOS 14.1.
  iPhone13,1,14.1|\
  iPhone13,2,14.1|\
  iPhone13,3,14.1|\
  iPhone13,4,14.1)
    SIZE_FIELD=1547920
    RESOURCE=53116928
  ;;
  # iPhone 13 Mini;    iOS 15.0.
  # iPhone 13;         iOS 15.0.
  # iPhone 13 Pro;     iOS 15.0.
  # iPhone 13 Pro Max; iOS 15.0.
  iPhone14,4,15.0|\
  iPhone14,5,15.0|\
  iPhone14,2,15.0|\
  iPhone14,3,15.0)
    SIZE_FIELD=1891160
    RESOURCE=59527168
  ;;
  # iPhone 14;         iOS 16.0.
  # iPhone 14 Plus;    iOS 16.0.
  # iPhone 14 Pro;     iOS 16.0.
  # iPhone 14 Pro Max; iOS 16.0.
  iPhone14,7,16.0|\
  iPhone14,8,16.0|\
  iPhone15,2,16.0|\
  iPhone15,3,16.0)
    SIZE_FIELD=2400250
    RESOURCE=81461248
  ;;
  # iPhone 15;         iOS 17.0.2
  # iPhone 15 Plus;    iOS 17.0.2
  # iPhone 15 Pro;     iOS 17.0.2
  # iPhone 15 Pro Max; iOS 17.0.2
  iPhone15,4,17.0.2|\
  iPhone15,5,17.0.2|\
  iPhone16,1,17.0.2|\
  iPhone16,2,17.0.2)
    SIZE_FIELD=121620959
    INODE_SIZE=121621127
    METADATA=121618432
    RESOURCE=41771008
  ;;
  # iPhone 16;         iOS 18.0
  # iPhone 16 Plus;    iOS 18.0
  # iPhone 16 Pro;     iOS 18.0
  # iPhone 16 Pro Max; iOS 18.0
  iPhone17,3,18.0|\
  iPhone17,4,18.0|\
  iPhone17,1,18.0|\
  iPhone17,2,18.0)
    SIZE_FIELD=136190161
    INODE_SIZE=136190329
    METADATA=136187904
    RESOURCE=54923264
  ;;
  # iPhone Air;        iOS 26.0
  # iPhone 17;         iOS 26.0
  # iPhone 17 Pro;     iOS 26.0
  # iPhone 17 Pro Max; iOS 26.0
  iPhone18,4,26.0|\
  iPhone18,3,26.0|\
  iPhone18,1,26.0|\
  iPhone18,2,26.0)
    SIZE_FIELD=174538380
    INODE_SIZE=174538524
    METADATA=174534656
    RESOURCE=63664128
  ;;
  # iPhone 18 Pro;          iOS 27.0
  # iPhone 18 Pro Max (US); iOS 27.0
  # iPhone 18 Pro Max;      iOS 27.0
  iPhone19,2,27.0|\
  iPhone19,3,27.0|\
  iPhone19,7,27.0)
    SIZE_FIELD=212655005
    INODE_SIZE=212655149
    METADATA=212652032
    RESOURCE=76800000
  ;;
  *)
    echo "$EMSG Unsupported ID or version: $IPHONE_ID $IOS_VERSION" >&2; exit 1;
  ;;
esac

TABLE=$((RESOURCE+260))
PAYLOAD=$((TABLE+12))
PROGRAM_SIZE=$(stat -c %s $IPHONE-shell)

# Create the block table describing how our executable is stored in the ramdisk.
# The block table consists of three 4-byte little-endian integers (12 bytes).
#   Bytes  0-3   Number of blocks (1).
#   Bytes  4-7   Offset to the first block (12 bytes).
#   Bytes  8-11  Size of the first block, including its storage marker.

# One block, with data starting 12 bytes after the block-count field.
# Write the number of blocks (0x01) and the first block offset (0x0C).
printf '\x01\x00\x00\x00\x0c\x00\x00\x00' > $IPHONE-shell.table
# Add 1 byte to the executable size to account for the storage marker.
# Format the resulting size as 8 hexadecimal characters (4 bytes).
# Reverse the byte order to produce a little-endian integer.
# Convert it back to binary and append it to complete the block table.
printf '%08X' "$((PROGRAM_SIZE+1))" | sed -E 's/(..)(..)(..)(..)/\4\3\2\1/' | basenc --base16 --decode >> $IPHONE-shell.table
# Stored block marker followed by the signed executable.
# Create the data block containing our signed executable.
# The 0xFF marker indicates that the following data is stored uncompressed.
printf '\xff' > $IPHONE-shell.block
# Append the signed executable immediately after the storage marker.
cat $IPHONE-shell >> $IPHONE-shell.block
# 8 byte little-endian uncompressed size.
# Prepare the uncompressed executable size as an 8-byte little-endian integer.
# This size excludes the additional 0xFF storage marker.
#
# printf formats the size as 16 hexadecimal characters (8 bytes).
# fold splits the hexadecimal string into individual bytes.
# tac reverses the byte order to produce a little-endian integer.
# tr removes the newlines separating the bytes.
# basenc converts the hexadecimal representation back to binary.
printf '%016X' "$PROGRAM_SIZE" | fold -w2 | tac | tr -d '\n' | basenc --base16 --decode > $IPHONE-shell.size

case $IPHONE_ID,$IOS_VERSION in
  # iPhone X; iOS 11.1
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
  iPhone10,3,11.1|\
  iPhone10,6,11.1|\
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

    # Write the prepared executable and its associated metadata directly
    # into the existing ramdisk copy using the previously determined offsets.
    #
    # bs=1          Use individual bytes as the unit for seeking.
    # seek          Specify the absolute byte offset within the ramdisk.
    # conv=notrunc  Preserve the existing contents outside the written region.
    # status=none   Suppress transfer statistics.

    cmp -s restore.dmg $IPHONE-shell.dmg || cp -n --reflink=auto restore.dmg $IPHONE-shell.dmg
    chmod u+w $IPHONE-shell.dmg

    # Replace the original 8-byte uncompressed executable size.
    dd if=$IPHONE-shell.size  of=$IPHONE-shell.dmg bs=1 seek="$SIZE_FIELD" conv=notrunc status=none
    # Replace the original block table with our newly constructed 12-byte table.
    dd if=$IPHONE-shell.table of=$IPHONE-shell.dmg bs=1 seek="$TABLE"      conv=notrunc status=none
    # Replace the original executable with the 0xFF storage marker followed
    # by our signed executable.
    dd if=$IPHONE-shell.block of=$IPHONE-shell.dmg bs=1 seek="$PAYLOAD"    conv=notrunc status=none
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

    # Copy the metadata node and verify its original APFS Fletcher-64 checksum.
    # Extract the original 4096-byte APFS metadata node containing the
    # file information associated with the executable we are replacing.
    #
    # METADATA contains the absolute byte offset of the metadata node.
    # Divide it by 4096 to convert the byte offset into a block number.
    # Read exactly one block from the original restore ramdisk.
    dd if=restore.dmg of=metadata.original bs=4096 skip="$((METADATA/4096))" count=1 status=none

    # Update both uncompressed size fields in that private node, then recompute
    # its checksum:

    # Create a working copy of the original metadata node.
    # Avoid copying it again if an identical working copy already exists.
    cmp -s metadata.original metadata.patched || cp metadata.original metadata.patched

    # Update the uncompressed executable size in the compression metadata.
    # Subtract METADATA to convert the absolute ramdisk offset into a
    # relative byte offset within the extracted 4096-byte metadata node.
    dd if=$IPHONE-shell.size of=metadata.patched bs=1 seek="$((SIZE_FIELD-METADATA))" conv=notrunc status=none

    # Update the uncompressed executable size stored in the APFS inode.
    # Both size fields must reflect the actual size of our executable,
    # excluding the block table and the 0xFF storage marker.
    dd if=$IPHONE-shell.size of=metadata.patched bs=1 seek="$((INODE_SIZE-METADATA))" conv=notrunc status=none

    # od `-w4` emits one little-endian word per line. `a` sums the words and `b`
    # sums those prefixes, both modulo 2^{32}-1. The final two checksum words
    # are stored in little-endian order.
    # Recalculate the APFS Fletcher-64 checksum of the modified metadata node.
    # Modifying either size field invalidates the original checksum.
    #
    # The first 8 bytes of the metadata node contain the existing checksum.
    # Skip those bytes and calculate the checksum over the remaining 4088 bytes.
    #
    # -An             Suppress address offsets in the output.
    # -v              Include repeated values instead of collapsing them.
    # -tu4            Interpret each 4-byte word as an unsigned decimal integer.
    # --endian=little Interpret the words in little-endian byte order.
    # -w4             Output one 4-byte word per line.
    # -j8             Skip the original 8-byte checksum.
    #
    # Calculate the two running sums required by Fletcher-64.
    #   a  Sum of all processed 32-bit words.
    #   b  Sum of the successive values of a.
    #
    # Both sums are calculated modulo 4294967295 (2^32 - 1).
    # Calculate the two final 32-bit checksum words, x and y.
    # Format each word as 8 hexadecimal characters.
    od -An -v -tu4 --endian=little -w4 -j8 metadata.patched \
      | awk '{a=(a+$1)%4294967295; b=(b+a)%4294967295}
        END {x=4294967295-(a+b)%4294967295; y=4294967295-(a+x)%4294967295;
        printf "%08X%08X",x,y}' > checksum.patched.hex

    # Convert both 32-bit checksum words to little-endian byte order.
    # Reverse the bytes within each word independently, preserving their order.
    # Convert the resulting 16 hexadecimal characters into 8 binary bytes.
    sed -E 's/(..)(..)(..)(..)(..)(..)(..)(..)/\4\3\2\1\8\7\6\5/' \
      checksum.patched.hex | basenc --base16 --decode > checksum.patched.bin

    # Replace the first 8 bytes of the metadata node with the new checksum.
    # Preserve the remaining 4088 bytes of updated metadata.
    dd if=checksum.patched.bin of=metadata.patched conv=notrunc status=none

    # Write the prepared metadata node, block table and executable into a
    # private image copy:

    # Create a private copy of the original restore ramdisk.
    # Skip copying if an identical image already exists.
    # Use copy-on-write cloning when supported by the host filesystem
    # to minimize disk usage and unnecessary writes.
    cmp -s restore.dmg $IPHONE-shell.dmg || cp --reflink=auto restore.dmg $IPHONE-shell.dmg
    # Ensure that the owner has permission to modify the ramdisk.
    chmod u+w $IPHONE-shell.dmg

    # Write the complete 4096-byte metadata node back to its original location.
    # This includes both updated size fields and the recalculated checksum.
    dd if=metadata.patched of=$IPHONE-shell.dmg bs=4096 seek="$((METADATA/4096))" conv=notrunc status=none
    # Replace the original block table with our newly constructed 12-byte table.
    dd if=$IPHONE-shell.table of=$IPHONE-shell.dmg bs=1 seek="$TABLE" conv=notrunc status=none
    # Replace the original executable with the 0xFF storage marker followed
    # by our signed executable.
    dd if=$IPHONE-shell.block of=$IPHONE-shell.dmg bs=1 seek="$PAYLOAD" conv=notrunc status=none
  ;;
  *)
    echo "$EMSG Unsupported ID or version: $IPHONE_ID $IOS_VERSION" >&2; exit 1;
  ;;
esac

cd $WD

echo "Successfully build a RAM disk for $IPHONE at $FIRMWARE"
