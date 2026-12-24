#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := device/sony/prospero

# Audio
# Lineage's mainline audio HAL routes HDMI by its ALSA jack controls and
# keeps a null speaker as the default output on an HDMI-only console.
PRODUCT_SOONG_NAMESPACES += hardware/mainline/common

PRODUCT_PACKAGES += \
    alsa-ucm-conf-all \
    com.android.hardware.audio.mainline

# The AOSP AIDL effects are not visible to other APEXes, so the effects
# come from the legacy effect libraries behind the AIDL wrapper.
PRODUCT_PACKAGES += \
    android.hardware.audio.effect.service-aidl.legacy \
    aosp_audio_effects.xml \
    libbundlewrapper \
    libdownmix \
    libdynproc \
    libhapticgenerator \
    libldnhncr \
    libreverbwrapper \
    libvisualizer

$(call soong_config_set_bool,frameworks_av,use_aosp_audio_effects_config,true)

# USB
PRODUCT_PACKAGES += \
    android.hardware.usb.host.prebuilt.xml

# Bluetooth
PRODUCT_PACKAGES += \
    android.hardware.bluetooth-service.default \
    android.hardware.bluetooth.prebuilt.xml \
    android.hardware.bluetooth_le.prebuilt.xml

PRODUCT_PRODUCT_PROPERTIES += \
    bluetooth.profile.a2dp.source.enabled=true \
    bluetooth.profile.avrcp.target.enabled=true \
    bluetooth.profile.hid.host.enabled=true

PRODUCT_VENDOR_PROPERTIES += \
    ro.bluetooth.a2dp_offload.supported=false

# Codec2
PRODUCT_PACKAGES += \
    android.hardware.media.c2-service.prospero

PRODUCT_VENDOR_PROPERTIES += \
    media.c2.hal.selection=aidl

# A/B updates
$(call inherit-product, $(SRC_TARGET_DIR)/product/virtual_ab_ota/vabc_features.mk)

PRODUCT_VIRTUAL_AB_COMPRESSION_METHOD := lz4
PRODUCT_USE_DYNAMIC_PARTITIONS := true

AB_OTA_POSTINSTALL_CONFIG += \
    RUN_POSTINSTALL_system=true \
    POSTINSTALL_PATH_system=system/bin/otapreopt_script \
    FILESYSTEM_TYPE_system=ext4 \
    POSTINSTALL_OPTIONAL_system=true

PRODUCT_PACKAGES += \
    android.hardware.boot-service.default_recovery \
    bootctl \
    com.android.hardware.boot \
    otapreopt_script \
    snapuserd.recovery \
    snapuserd_ramdisk \
    update_engine \
    update_engine_client \
    update_engine_sideload \
    update_verifier

# Display
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/display/ps5-display-config.xml:$(TARGET_COPY_OUT_PRODUCT)/etc/displayconfig/default.xml

PRODUCT_VENDOR_PROPERTIES += \
    ro.sf.lcd_density=213 \
    ro.surface_flinger.game_default_frame_rate_override=0 \
    ro.surface_flinger.has_HDR_display=true \
    ro.surface_flinger.has_wide_color_display=true

# Overlays
PRODUCT_PACKAGES += \
    Ps5AudioOverlay \
    Ps5DisplayOverlay \
    Ps5LineageSdkOverlay \
    Ps5SettingsProviderOverlay

# HDMI-CEC
# The PS5 acts as an HDMI playback device.
PRODUCT_SYSTEM_PROPERTIES += \
    ro.hdmi.cec_device_types=playback_device

# Do not hold a wakelock while active source; the power button wakes the PS5.
PRODUCT_SYSTEM_PROPERTIES += \
    persist.sys.hdmi.keep_awake=false

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.hdmi.cec.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.hdmi.cec.xml

PRODUCT_PACKAGES += \
    android.hardware.tv.hdmi-service.prospero

# Graphics
PRODUCT_PACKAGES += \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle

# RADV from Lineage's Mesa (vulkan.radeon); EGL stays on ANGLE.
# minigbm-upstream allocates linear dumb buffers.
TARGET_GRAPHICS_EGL := angle
TARGET_GRAPHICS_VULKAN := mesa
TARGET_GRAPHICS_ALLOCATOR_HAL := minigbm-upstream
TARGET_MINIGBM_PLATFORM := generic
include device/mainline/common/optional/mesa/product.mk
include device/mainline/common/optional/minigbm-upstream/product.mk

# drm_hwcomposer-upstream, with the boot display mode and legacy HDR10 opt-ins.
TARGET_GRAPHICS_COMPOSER_HAL := drm_hwcomposer
include device/mainline/common/optional/drm_hwcomposer/product.mk
PRODUCT_VENDOR_PROPERTIES += \
    vendor.hwc.drm.boot_mode_enabled=1 \
    vendor.hwc.drm.legacy_hdr10=1

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.compute.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_4.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.version.xml

PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=angle \
    ro.hardware.hwcomposer=drm \
    ro.hardware.vulkan=radeon \
    vendor.minigbm.generic_backend=dumb_generic \
    ro.opengles.version=196610

# Init
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_RECOVERY)/root/first_stage_ramdisk/fstab.ps5 \
    $(LOCAL_PATH)/init.ps5.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.ps5.rc \
    $(LOCAL_PATH)/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# vold ignores the USB boot disk because it holds /data and /metadata.
PRODUCT_PACKAGES += prospero_fstab_usb

# Recovery
# The USB ports only work in host mode, so ADB needs the network.
TARGET_ENABLE_RECOVERY_ETHERNET_DHCP := true
PRODUCT_SOONG_NAMESPACES += device/mainline/common
include device/mainline/common/optional/recovery-ethernet-dhcp/product.mk

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.recovery.ps5.rc:$(TARGET_COPY_OUT_RECOVERY)/root/init.recovery.ps5.rc

# Power
PRODUCT_PACKAGES += \
    android.hardware.power-service.prospero

# Health
PRODUCT_PACKAGES += \
    android.hardware.health-service.batteryless \
    android.hardware.health-service.batteryless_recovery

# Security
# Android has no access to a hardware-backed TEE on the PS5.
PRODUCT_PACKAGES += \
    android.hardware.security.keymint-service \
    com.android.hardware.gatekeeper.nonsecure

# Thermal
PRODUCT_PACKAGES += \
    android.hardware.thermal-service.prospero

# TV
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ps5-tv-features.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/ps5-tv-features.xml

# APEX
# Avoid slow first-boot decompression on USB hard drives.
PRODUCT_COMPRESSED_APEX := false

# Firmware
PRODUCT_PACKAGES += \
    linux_firmware_mt7921 \
    linux_firmware_mt7921-bt \
    prospero_vcn_firmware \
    prospero_vcn_firmware_ramdisk

PRODUCT_COPY_FILES += \
    external/wireless-regdb/regulatory.db:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db \
    external/wireless-regdb/regulatory.db.p7s:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db.p7s

# Built-in drivers need firmware before /vendor is mounted.
PS5_RAMDISK_FIRMWARE := $(TARGET_COPY_OUT_RECOVERY)/root/lib/firmware

PRODUCT_COPY_FILES += \
    external/wireless-regdb/regulatory.db:$(PS5_RAMDISK_FIRMWARE)/regulatory.db \
    external/wireless-regdb/regulatory.db.p7s:$(PS5_RAMDISK_FIRMWARE)/regulatory.db.p7s \
    $(foreach f,$(wildcard vendor/sony/prospero/proprietary/vendor/firmware/amdgpu/*.bin), \
        $(f):$(PS5_RAMDISK_FIRMWARE)/amdgpu/$(notdir $(f)))

# Wi-Fi
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/init.prospero.wifi.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi.rc \
    $(LOCAL_PATH)/wifi/init.prospero.wifi-modules.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi-modules.rc \
    $(LOCAL_PATH)/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf

PRODUCT_PACKAGES += \
    android.hardware.wifi.prebuilt.xml \
    android.hardware.wifi.direct.prebuilt.xml \
    wpa_supplicant

PRODUCT_VENDOR_PROPERTIES += \
    wifi.direct.interface=p2p-dev-wlan0

# ART
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

# Inherit proprietary files
$(call inherit-product-if-exists, vendor/sony/prospero/prospero-vendor.mk)
