#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 3 ]] && { echo "Usage: $ userland.sh <iPhone-line>" \
                         "<iOS-version> <extracted-dir>" >&2; exit 1; }

IPHONE=$1
IOS_VERSION=$2
FIRMWARE=$3

DEBUG=n

mkdir -p sdk/usr/lib

# The text stub supplies libSystem linker metadata, the original RAM disk
# supplies dyld and the runtime libraries.
cat > "sdk/usr/lib/libSystem.B.tbd" <<'TBD'
--- !tapi-tbd-v3
archs: [ arm64 ]
platform: ios
install-name: /usr/lib/libSystem.B.dylib
current-version: 1.0.0
compatibility-version: 1.0.0
exports: []
...
TBD

# Expects at least clang19 and ld64.lld19
clang --target=arm64-apple-ios$IOS_VERSION -g -O0 -ffreestanding -fno-builtin -fno-stack-protector -std=c17 -Wall -Wextra -Werror -c scripts/ios/shell.c -o $FIRMWARE/$IPHONE-shell.o
if [[ $DEBUG == "n" ]]; then
  clang --target=arm64-apple-ios$IOS_VERSION -O0 -c scripts/ios/debug_entry.S -o $FIRMWARE/debug_entry.o
else
  clang --target=arm64-apple-ios$IOS_VERSION -O0 -DWAIT_FOR_LLDB -c scripts/ios/debug_entry.S -o $FIRMWARE/debug_entry.o
fi
touch -d @0 $FIRMWARE/$IPHONE-shell.o $FIRMWARE/debug_entry.o

#ld64.lld -arch arm64 -platform_version ios $IOS_VERSION $IOS_VERSION -e _start -syslibroot sdk -L sdk/usr/lib -needed-lSystem.B -o $FIRMWARE/$IPHONE-shell $FIRMWARE/$IPHONE-shell.o
#ld64.lld -arch arm64 -platform_version ios $IOS_VERSION $IOS_VERSION -e _start -syslibroot sdk -L sdk/usr/lib -needed-lSystem.B -o $FIRMWARE/$IPHONE-shell $FIRMWARE/debug_entry.o $FIRMWARE/$IPHONE-shell.o
ld64.lld -arch arm64 -platform_version ios $IOS_VERSION $IOS_VERSION -e _lldb_entry -syslibroot sdk -L sdk/usr/lib -needed-lSystem.B -o $FIRMWARE/$IPHONE-shell $FIRMWARE/debug_entry.o $FIRMWARE/$IPHONE-shell.o

# ad-hoc code-sign a Mach-O executable
ipsw --no-color macho sign --ad-hoc --id org.qemu.$IPHONE-shell --overwrite $FIRMWARE/$IPHONE-shell
# Inspect and display the embedded code signature of the Mach-O binary.
ipsw --no-color macho info --sig $FIRMWARE/$IPHONE-shell > $FIRMWARE/$IPHONE-shell.signature.txt
cat $FIRMWARE/$IPHONE-shell.signature.txt

# For debugging with LLDB
dsymutil --flat -o $FIRMWARE/$IPHONE-shell.dwarf $FIRMWARE/$IPHONE-shell
llvm-dwarfdump --uuid $FIRMWARE/$IPHONE-shell $FIRMWARE/$IPHONE-shell.dwarf

echo "Successfully compiled a userland for $IPHONE's kernel on iOS $IOS_VERSION at $FIRMWARE"
