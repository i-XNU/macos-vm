#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 2 ]] && { echo "Usage: $ trustcache.sh <iPhone-line>" \
                         "<extracted-dir>" >&2; exit 1; }

IPHONE=$1
FIRMWARE=$2

WD=$PWD
cd $FIRMWARE

# Extract the first 40 hexadecimal characters (20 bytes) of the shell's CDHash.
CDHASH=$(awk '/CDHash:/ {print substr($2,1,40); exit}' $IPHONE-shell.signature.txt)
# Convert the hash to uppercase for basenc compatibility.
CDHASH=${CDHASH^^}
# Verify that the hash consists of exactly 40 hexadecimal characters.
[[ "$CDHASH" =~ ^[0-9A-F]{40}$ ]]

# Skip the 24-byte trust cache header and convert the existing entries to hex.
# Each entry is 22 bytes, represented by 44 hexadecimal characters per line.
dd if=restore.trustcache bs=1 skip=24 status=none | basenc --base16 --wrap=44 > factory.entries.hex

# Create a trust cache entry for our shell.
# 20-byte CDHash + 1-byte hash type (02, SHA-256) + 1-byte flags (00).
printf '%s0200\n' "$CDHASH" > $IPHONE-shell.entry.hex

# Merge the original entries with our shell's entry and sort them by CDHash.
cat factory.entries.hex $IPHONE-shell.entry.hex | LC_ALL=C sort > $IPHONE-shell.entries.hex

# Preserve the original trust cache version (4 bytes) and UUID (16 bytes).
head -c20 restore.trustcache > $IPHONE-shell.trustcache

# Count the total number of entries, including our shell.
COUNT=$(wc -l < $IPHONE-shell.entries.hex)

# Convert the entry count to a 4-byte little-endian integer.
# Append it to complete the 24-byte trust cache header.
printf '%08X' "$COUNT" | sed -E 's/(..)(..)(..)(..)/\4\3\2\1/' | basenc --base16 --decode >> $IPHONE-shell.trustcache

# Remove newlines, convert the sorted hexadecimal entries back to binary
# and append them to the new trust cache.
tr -d '\n' < $IPHONE-shell.entries.hex | basenc --base16 --decode >> $IPHONE-shell.trustcache

cd $WD

echo "Successfully build a trustcache for $IPHONE at $FIRMWARE"
