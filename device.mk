#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := device/sony/prospero

# Audio
PS5_AUDIO_COMMON := frameworks/av/services/audiopolicy/config

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    $(PS5_AUDIO_COMMON)/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    $(PS5_AUDIO_COMMON)/bluetooth_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration_7_0.xml \
    $(PS5_AUDIO_COMMON)/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    $(PS5_AUDIO_COMMON)/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    $(PS5_AUDIO_COMMON)/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml

PRODUCT_PACKAGES += \
    com.android.hardware.audio

$(call inherit-product, hardware/interfaces/audio/aidl/default/audio_effects.mk)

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
    bootctl \
    com.android.hardware.boot \
    otapreopt_script \
    snapuserd_ramdisk \
    update_engine \
    update_engine_client \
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
    android.hardware.graphics.allocator-service.minigbm \
    com.android.hardware.graphics.composer.drm_hwcomposer \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle \
    mapper.minigbm \
    vulkan.pastel \
    vulkan.radv

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.compute.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_1.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.version.xml

PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=angle \
    ro.hardware.hwcomposer=drm \
    ro.hardware.vulkan=radv \
    ro.opengles.version=196610

# Init
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_RECOVERY)/root/first_stage_ramdisk/fstab.ps5 \
    $(LOCAL_PATH)/init.ps5.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.ps5.rc \
    $(LOCAL_PATH)/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# Only enable USB storage when vold can exclude the boot disk.
ifneq ($(wildcard system/vold/ProsperoBootDisk.h),)
PRODUCT_PACKAGES += prospero_fstab_usb
else
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.ps5
endif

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
    linux_firmware_mt7921-bt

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
