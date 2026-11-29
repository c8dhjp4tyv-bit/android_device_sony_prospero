# Sony PlayStation 5 Slim (`prospero`)

Product: `lineage_prospero`. The tested hardware is the PS5 Slim; see the repository README for model support.

Kernel: ACK `android17-6.18-lts` with the PS5 backport. The loader boots a raw `bzImage` and `initrd.img` from USB, without a `boot.img`. The `ps5` hardware selector and its fstab and init script names stay unchanged for boot compatibility.

The TV build uses drm_hwcomposer and minigbm over amdgpu KMS, with ANGLE on RADV. The UI follows the active display resolution and defaults to 300 DPI at 1440p.
