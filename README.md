<!--
    SPDX-FileCopyrightText: The LineageOS Project
    SPDX-License-Identifier: Apache-2.0
-->

# Sony PlayStation 5 (prospero)

LineageOS for Android TV on the PS5. Tested on the PS5 Slim (GPU `1002:13DB`).
The first model is untested, the PS5 Pro is not supported.

| Part | |
| --- | --- |
| CPU, GPU | AMD Zen 2, RDNA 2 (`x86_64`) |
| Kernel | Android Common Kernel 6.18 with the PS5 changes |
| Storage | USB disk; the internal drive is not touched |

## What works

Graphics (Vulkan 1.4, OpenGL ES through ANGLE), HDMI video up to 144 Hz with
HDR10, HDMI audio, HDMI-CEC, Ethernet, Wi-Fi, Bluetooth, DualSense, sleep, and
hardware decoding of H.264, HEVC and VP9 and encoding of H.264 and HEVC.

## Limitations

- The console has no bootloader for Android. A loader has to be started from the
  PS5's own system at every boot.
- The USB ports only work as host: no MTP, and ADB needs the network.
- Hardware-backed keys, DRM playback and Wi-Fi hotspot are not available.

## Build

See [ps5-lineageos](https://github.com/c8dhjp4tyv-bit/ps5-lineageos) for the
manifest, the patches and the installation.
