# Sony PlayStation 5 Slim (`prospero`)

Product: `lineage_prospero`. The tested hardware is the PS5 Slim; see the repository README for model support.

Kernel: ACK `android17-6.18-lts` with the PS5 backport. The loader picks the slot from `misc` like an A/B bootloader and boots `boot_a` or `boot_b`, a version 1 boot image that also holds the recovery ramdisk. The `ps5` hardware selector and its fstab and init script names stay unchanged for boot compatibility.

The TV build uses drm_hwcomposer and minigbm over amdgpu KMS, with ANGLE on RADV. The UI follows the active display resolution and defaults to 300 DPI at 1440p.

Codec2 stores are discovered over AIDL. The [optional VCN service](../../../media/README.md) adds a hardware decoder for supported H.264 streams up to 1080p; playback through Brave was verified on PS5 Slim. The Android software decoder is still available.

HDMI is an external output: `Ps5AudioOverlay` lets Android read the HDA HDMI jack, which connects it while a monitor is attached, and the primary module plays 48 kHz stereo PCM to the HDMI PCM of that jack. AIDL requires a permanently attached default output and the console has no speaker, so a silent bus stands for "nothing connected". This needs [`hardware-interfaces-audio-hdmi.patch`](patches/hardware-interfaces-audio-hdmi.patch) and [`hardware-interfaces-audio-bus-stub.patch`](patches/hardware-interfaces-audio-bus-stub.patch) in the reference audio HAL, and the kernel's built-in HDA/HDMI drivers and IEC958 default patch; see [kernel notes](../../../kernel/BACKPORT-NOTES.md#hdmi-audio).

Vendor files come from a [linux-firmware](https://gitlab.com/kernel-firmware/linux-firmware) checkout through `./extract-files.py <linux-firmware>`. `ps5_vcn.bin` is `navi10_vcn.bin` patched by that script. The AMD license only allows unmodified copies, so it is generated locally and not kept in the vendor repository.
