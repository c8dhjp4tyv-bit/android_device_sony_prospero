# Sony PlayStation 5 Slim (`prospero`)

Product: `lineage_prospero`. The tested hardware is the PS5 Slim; see the repository README for model support.

Kernel: ACK `android17-6.18-lts` with the PS5 backport. The loader boots a raw `bzImage` and `initrd.img` from USB, without a `boot.img`. The `ps5` hardware selector and its fstab and init script names stay unchanged for boot compatibility.

The TV build uses drm_hwcomposer and minigbm over amdgpu KMS, with ANGLE on RADV. The UI follows the active display resolution and defaults to 300 DPI at 1440p.

The software Codec2 store is discovered over AIDL. A 1080p H.264 clip decoded successfully through Android's `c2.android.avc.decoder` on real hardware. This is CPU decoding; Android does not yet use AMD VCN for video decoding.

The primary audio policy sends 48 kHz stereo PCM to the built-in AMD HDMI output (`CARD_0_DEV_3` on the tested PS5 Slim). Android labels the attached sink as `Speaker` because the reference AIDL HAL treats native HDMI device types as hotplug devices. Playback was verified at the monitor's headphone jack. The route requires the kernel's built-in HDA/HDMI drivers and IEC958 default patch; see [kernel notes](../../../kernel/BACKPORT-NOTES.md#hdmi-audio).
