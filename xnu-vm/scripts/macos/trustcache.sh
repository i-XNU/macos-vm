#!/usr/bin/env bash

# Add the signed usercode's CDHash to a copy of the factory restore trust cache.

set -euo pipefail

[[ $# -ne 2 ]] && { echo "Usage: $ trustcache.sh <.trustcache> <extracted-dir>" >&2; exit 1; }

TRUSTCACHE=$1
OUTPUT_DIR=$2
OUTPUT_DIR="${OUTPUT_DIR%/}"

tmp=$OUTPUT_DIR/tmp

mkdir -p $tmp

# Version 1 entries use the 20-byte CodeDirectory hash for this signature.

# Read the Mach-O code signature of our compiled executable.
SIGNATURE=$(ipsw --no-color macho info --sig $OUTPUT_DIR/usercode41)
# Locate the first CDHash in the signature output.
# Extract the first 40 hexadecimal characters (20 bytes) of the CodeDirectory
# hash.
# Convert the hash to uppercase for basenc compatibility.
CDHASH=$(awk '/^[[:space:]]*CDHash:/ {print toupper(substr($2, 1, 40)); exit}' <<< "$SIGNATURE")
# Verify that the CDHash consists of exactly 40 hexadecimal characters.
[[ "$CDHASH" =~ ^[0-9A-F]{40}$ ]]

# Unwrap the cache payload and verify its version, count, and entry boundaries.
# Extract the raw binary trust cache from its IM4P container.
ipsw --no-color img4 im4p extract "$TRUSTCACHE" --output "$tmp/factory"
# The version 1 trust cache header consists of 24 bytes.
#   Bytes  0-3   Version number (4 bytes).
#   Bytes  4-19  UUID (16 bytes).
#   Bytes 20-23  Number of entries (4 bytes).
#
# Skip the first 20 bytes and read the entry count as an unsigned
# 32-bit little-endian integer. Remove any whitespace from the output.
count=$(od --endian=little -An -tu4 -j20 -N4 "$tmp/factory" | tr -d '[:space:]')
# Verify that the extracted entry count is a decimal number.
[[ "$count" =~ ^[0-9]+$ ]]

# Convert each 22-byte entry to one line for deduplication and byte-order
# sorting.
# Skip the 24-byte trust cache header and extract all existing entries.
# Each version 1 entry consists of 22 bytes.
#   Bytes  0-19  CodeDirectory hash (20 bytes).
#   Byte     20  Hash type (1 byte).
#   Byte     21  Flags (1 byte).
#
# Convert the binary entries to hexadecimal, placing each entry on its
# own line of 44 hexadecimal characters (22 bytes * 2).
dd if="$tmp/factory" bs=1 skip=24 status=none | basenc --base16 --wrap=44 > "$tmp/entries"

# The last two bytes identify SHA-256 and zero entry flags.
# Construct a new 22-byte trust cache entry for our executable.
# Append the SHA-256 hash type (02) and zero entry flags (00).
entry=${CDHASH}0200
# Check whether an identical entry already exists in the trust cache.
if ! grep -Fxq "$entry" "$tmp/entries"; then
 # Append our executable's entry to the existing entries.
  printf '%s\n' "$entry" >> "$tmp/entries"
  count=$((count + 1))
fi

# Retain the version and UUID, then write the new count in little-endian order.
{
  # Preserve the original version number (4 bytes) and UUID (16 bytes).
  head -c20 "$tmp/factory"
  # Format the updated entry count as 8 hexadecimal characters (4 bytes).
  # Reverse the byte order to produce a little-endian integer.
  # Convert the hexadecimal representation back to binary.
  # This completes the 24-byte trust cache header.
  printf '%08X' "$count" | sed -E 's/(..)(..)(..)(..)/\4\3\2\1/' | basenc --base16 --decode
  # Sort all entries using byte-wise ordering, independent of the host locale.
  # Remove the newlines separating the hexadecimal entries.
  # Convert the sorted entries back to binary and append them to the header.
  LC_ALL=C sort "$tmp/entries" | tr -d '\n' | basenc --base16 --decode
  # The resulting file no longer contains the IM4P wrapper.
} > $TRUSTCACHE

echo "Successfully build a trustcache for macOS at $OUTPUT_DIR"
