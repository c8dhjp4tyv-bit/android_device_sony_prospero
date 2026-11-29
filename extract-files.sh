#!/bin/bash
# Pulls the firmware from a PS5 running Linux (ssh) into vendor/sony/prospero.
# usage: ./extract-files.sh user@host   (needs /boot/efi/lib/firmware dumped by the loader)
set -e
SRC=${1:?user@host}
OUT=$(dirname "$0")/../../../vendor/sony/prospero/proprietary/vendor/firmware/amdgpu
mkdir -p "$OUT" "$OUT/../nxp"
scp "$SRC":/boot/efi/lib/firmware/amdgpu/viola_*.bin "$OUT"/
scp "$SRC":/boot/efi/lib/nxp/pcieuartiw620_combo_v1.bin "$OUT"/../nxp/
