#!/usr/bin/env bash

set -Eeuo pipefail

[[ $# -ne 2 ]] && { echo "Usage: $ usercode.sh <macOS-version> <extracted-dir>" >&2; exit 1; }

MACOS=$1
OUTPUT_DIR=$2

DEBUG=n

mkdir -p sdk/usr/lib

# The text stub supplies libSystem linker metadata; the original RAM disk
# supplies dyld and the runtime libraries.
cat > "sdk/usr/lib/libSystem.B.tbd" <<'TBD'
--- !tapi-tbd-v3
# Link-time symbol declarations for the SDK-free demo.
# The guest provides the actual libSystem implementation at runtime.
archs: [ arm64 ]
platform: macosx
install-name: /usr/lib/libSystem.B.dylib
current-version: 1.0.0
compatibility-version: 1.0.0
exports:
  - archs: [ arm64 ]
    symbols: [
      ___stack_chk_fail, ___stack_chk_guard, ___stdinp, ___stdoutp,
      _fflush, _fgets, _perror, _printf, _puts,
      _strcmp, _strcspn, _uname, dyld_stub_binder
    ]
...
TBD

clang --target=arm64-apple-macos$MACOS -std=c17 -O0 -g -Wall -Wextra -Werror -ffreestanding -fno-builtin -c scripts/macos/usercode41.c -o $OUTPUT_DIR/usercode41.o

if [[ $DEBUG == "n" ]]; then
  clang --target=arm64-apple-macos$MACOS -O0 -Wall -Wextra -Werror -c scripts/macos/debug_entry.S -o $OUTPUT_DIR/debug_entry.o
  ld64.lld -arch arm64 -platform_version macos $MACOS $MACOS -adhoc_codesign -L sdk/usr/lib -lSystem.B -o $OUTPUT_DIR/usercode41 $OUTPUT_DIR/usercode41.o
else
  # When debugging the host loaded code:
  clang --target=arm64-apple-macos$MACOS -O0 -Wall -Wextra -Werror -DDEBUG_USERSPACE_MODE -c scripts/macos/debug_entry.S -o $OUTPUT_DIR/debug_entry.o
  ld64.lld -arch arm64 -platform_version macos $MACOS $MACOS -adhoc_codesign -e _lldb_entry -syslibroot sdk -L sdk/usr/lib -lSystem.B -o $OUTPUT_DIR/usercode41 $OUTPUT_DIR/debug_entry.o $OUTPUT_DIR/usercode41.o
fi
# For debugging with LLDB
dsymutil --flat -o $OUTPUT_DIR/usercode41.dwarf $OUTPUT_DIR/usercode41
llvm-dwarfdump --uuid $OUTPUT_DIR/usercode41 $OUTPUT_DIR/usercode41.dwarf

echo "The compiled usercode will reside at /bin/ in the kernel's filesystem."
echo "Successfully compiled C user code for the kernel for macOS $MACOS at $OUTPUT_DIR"
