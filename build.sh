#!/usr/bin/env bash

set -Eeuo pipefail

cd xnu-vm/qemu/build/

ninja -j$(nproc) qemu-system-aarch64

cd ../../..

xnu-vm/qemu/build/qemu-system-aarch64 --version
