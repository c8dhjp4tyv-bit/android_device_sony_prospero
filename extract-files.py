#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

import os
import shutil

from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)

module = ExtractUtilsModule(
    'prospero',
    'sony',
)


def copy_firmware_license(ctx):
    # Keep the AMD firmware license alongside the blobs.
    shutil.copy(
        os.path.join(os.path.dirname(os.path.realpath(__file__)), 'LICENSE.amdgpu'),
        os.path.join(module.vendor_path, 'proprietary/vendor/firmware/amdgpu'),
    )


module.add_postprocess_fn(copy_firmware_license)


if __name__ == '__main__':
    utils = ExtractUtils.device(module)
    utils.run()
