#!/usr/bin/env bash

set -Eeuo pipefail

cd qemu/build/

ninja -j$(nproc) qemu-system-aarch64

cd ../..

qemu/build/qemu-system-aarch64 --version
