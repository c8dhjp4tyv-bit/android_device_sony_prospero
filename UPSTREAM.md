# Upstream source inventory

| Component | Upstream source and authorship | Prospero integration |
| --- | --- | --- |
| Android | [Android Open Source Project](https://android.googlesource.com/), the Android Open Source Project and the individual file authors | Android framework, HAL interfaces, audio reference implementation, input and USB/ALSA plumbing, SELinux, and `update_engine`. The original paths of the adjusted files are in `patches/`. |
| Android distribution | [LineageOS](https://github.com/LineageOS), The LineageOS Project and contributors | TV product, recovery and OTA integration, device overlays and services. |
| GPU userspace | [Mesa](https://gitlab.freedesktop.org/mesa/mesa) via the [AOSP Mesa tree](https://android.googlesource.com/platform/external/mesa3d), Mesa contributors, including the RADV and Android integration maintainers | Prospero RADV Vulkan Video, Android gralloc metadata and separate `mesa3d_ps5_radv_*` hermetic modules. |
| Graphics allocator | [minigbm](https://chromium.googlesource.com/chromiumos/platform/minigbm/), The Chromium OS Authors and contributors | AMD linear allocation and the standard Android allocator/mapper interfaces. |
| Display composer | [drm_hwcomposer](https://gitlab.freedesktop.org/drm-hwcomposer/drm-hwcomposer), drm_hwcomposer contributors and the Android Open Source Project | Android boot display configuration and content HDR10 on the legacy AMD display pipeline. |
| Codec backend | [FFmpeg](https://ffmpeg.org/), FFmpeg contributors, including the Vulkan Video codec authors | Vulkan decode and encode through the LineageOS `android_external_ffmpeg` fork and the device Codec2 service. |
| Kernel | [Linux](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/) via [Android Common Kernel](https://android.googlesource.com/kernel/common/), upstream Linux and Android kernel contributors | ACK Android 17 6.18 plus the PS5 platform backport. The kernel sources credit Andy Nguyen for the PS5 PCI and MP1 drivers, and Armandas Kvietkus for the indicator and buzzer drivers. The Linux AMD DRM, MediaTek wireless and PlayStation HID drivers retain their upstream headers. |
| Firmware | [linux-firmware](https://gitlab.com/kernel-firmware/linux-firmware), AMD and MediaTek; the relevant redistributable notices and upstream blob hashes are retained in the firmware sources and `proprietary-files.txt` | Stock GPU and wireless firmware. The local VCN fixup is applied by `extract-files.py`; the modified firmware is not redistributed. |
| Wireless regulatory data | [wireless-regdb](https://git.kernel.org/pub/scm/linux/kernel/git/wens/wireless-regdb.git/), wireless-regdb contributors | Signed regulatory database supplied by Android's `external/wireless-regdb`. |

Use the individual repositories' Git history, copyright notices and license files for per-file and per-change attribution.
