#!/usr/bin/env bash

set -Eeuo pipefail

if [ -d /usr/lib/nettle3/pkgconfig ]; then
  # Prepend the nettle3 path since some distributions cannot find it.
  export PKG_CONFIG_PATH="/usr/lib/nettle3/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
else
  echo "WARNING: could not find `/usr/lib/nettle3/pkgconfig`."\
       "Prepend nettle3's pkgconfig to `PKG_CONFIG_PATH` if it fails config.sh."
fi

cd xnu-vm/qemu

meson subprojects download

# Optionally configure with -Doptimization=3 for 10% better performance.
# Memory usage may increase by 0.25 MB.
./configure                       \
    --target-list=aarch64-softmmu \
    --without-default-features    \
    --disable-guest-agent         \
    --disable-werror              \
    --disable-download            \
    --enable-tcg                  \
    --enable-fdt=system           \
    --enable-lzfse                \
    --enable-nettle               \
    --enable-zstd                 \
    --enable-pixman               \
    --enable-png                  \
    -Doptimization=1              \
    -Ddebug=false

cd ../..
