#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

import os
import shutil
import struct
import zlib

from extract_utils.fixups_blob import (
    blob_fixup,
    blob_fixups_user_type,
)
from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)

# The PS5's SMU never answers the VCN firmware, so skip its waits.
VCN_PATCHES = (
    # Skip the SMU wait during boot.
    (0xFD2D, b'\x16\xfe\x0e', b'\xf0\x20\x00'),
    # Return from the runtime SMU helper without sending a request.
    (0x10977, b'\x8c\x28', b'\x3d\xf0'),
)


def fixup_vcn(ctx, file, file_path, *args, **kwargs):
    with open(file_path, 'rb') as f:
        firmware = bytearray(f.read())

    for offset, before, after in VCN_PATCHES:
        end = offset + len(before)
        if firmware[offset:end] != before:
            raise ValueError(f'{file_path}: unexpected instruction at {offset:#x}')
        firmware[offset:end] = after

    # The payload starts after the 256 byte header; its CRC32 is at 0x1c.
    payload_size, payload_offset = struct.unpack_from('<II', firmware, 20)
    if payload_offset != 256 or payload_offset + payload_size != len(firmware):
        raise ValueError(f'{file_path}: unexpected payload size')
    struct.pack_into('<I', firmware, 28, zlib.crc32(firmware[payload_offset:]))

    with open(file_path, 'wb') as f:
        f.write(firmware)


blob_fixups: blob_fixups_user_type = {
    'vendor/firmware/amdgpu/ps5_vcn.bin': blob_fixup().call(fixup_vcn, need_tmp_dir=False),
}  # fmt: skip

module = ExtractUtilsModule(
    'prospero',
    'sony',
    blob_fixups=blob_fixups,
)


def copy_firmware_license(ctx):
    # The vendor tree is regenerated from scratch, but the AMD firmware
    # license must ship with the firmware.
    shutil.copy(
        os.path.join(os.path.dirname(os.path.realpath(__file__)), 'LICENSE.amdgpu'),
        os.path.join(module.vendor_path, 'proprietary/vendor/firmware/amdgpu'),
    )


module.add_postprocess_fn(copy_firmware_license)


if __name__ == '__main__':
    utils = ExtractUtils.device(module)
    utils.run()
