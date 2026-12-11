# Sony PlayStation 5 Slim (`prospero`)

Product: `lineage_prospero`. The tested hardware is the PS5 Slim. See [UPSTREAM.md](UPSTREAM.md) for the third-party source inventory.

Kernel: ACK `android17-6.18-lts` with the PS5 backport. The loader picks the slot from `misc` like an A/B bootloader and boots `boot_a` or `boot_b`, a version 1 boot image that also holds the recovery ramdisk. The `ps5` hardware selector and its fstab and init script names stay unchanged for boot compatibility.

The TV build uses drm_hwcomposer and minigbm over amdgpu KMS, with ANGLE on RADV. The default Android logical density is 213 DPI. The mode list comes from the sink's EDID. HDMI-CEC presents the console as a playback device, not as a TV sink.

The vendor AIDL Codec2 store in `media/` uses the x86_64 FFmpeg Vulkan backend. It exposes AVC, HEVC Main/Main10 and VP9 profile 0 decoding and AVC/HEVC encoding. Decode blocks are NV12 or P010. The store does not initialize Vulkan during discovery; the platform software store remains available independently. The Oberon VCN 2.x decoder does not implement AV1; RADV exposes hardware AV1 decoding starting at VCN 3.x.

HDMI is an external output: `Ps5AudioOverlay` lets Android connect it from the HDA jack. The primary module uses the jack's ALSA PCM and advertises stereo and the surround PCM modes reported by the sink. A silent output bus represents the disconnected state. This needs [`hardware-interfaces-audio-hdmi.patch`](patches/hardware-interfaces-audio-hdmi.patch) and [`hardware-interfaces-audio-bus-stub.patch`](patches/hardware-interfaces-audio-bus-stub.patch) in the reference audio HAL.

Public USB storage is enabled only when [`system-vold-prospero-boot-disk.patch`](patches/system-vold-prospero-boot-disk.patch) is applied to `system/vold`. The guard excludes the disk that backs the mounted `/metadata` partition before vold can offer it for formatting.

Vendor files come from a [linux-firmware](https://gitlab.com/kernel-firmware/linux-firmware) checkout through `./extract-files.py <linux-firmware>`. `ps5_vcn.bin` is `navi10_vcn.bin` patched by that script. The AMD license only allows unmodified copies, so it is generated locally and not kept in the vendor repository.

Hardware status on the PS5 Slim. Verified: AVC, HEVC Main/Main10 and VP9 decode up to 2160p, AVC and HEVC encode at 1080p, HDR10 output with PQ and BT.2020, thermal and fan reporting, factory Wi-Fi and Bluetooth addresses, and the boot disk staying out of public volumes. Not yet tested: HDMI-CEC, surround PCM and compressed passthrough, DualSense LEDs, Wi-Fi Direct and mounting a second USB disk.
