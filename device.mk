#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := device/sony/prospero
MAINLINE_COMMON_PATH := device/mainline/common

# A/B updates
$(call inherit-product, $(SRC_TARGET_DIR)/product/virtual_ab_ota/vabc_features.mk)

PRODUCT_VIRTUAL_AB_COMPRESSION_METHOD := lz4
PRODUCT_USE_DYNAMIC_PARTITIONS := true

AB_OTA_POSTINSTALL_CONFIG += \
    RUN_POSTINSTALL_system=true \
    POSTINSTALL_PATH_system=system/bin/otapreopt_script \
    FILESYSTEM_TYPE_system=ext4 \
    POSTINSTALL_OPTIONAL_system=true

TARGET_BOOT_HAL := default

PRODUCT_PACKAGES += \
    bootctl \
    otapreopt_script \
    snapuserd.recovery \
    snapuserd_ramdisk \
    update_engine \
    update_engine_client \
    update_engine_sideload \
    update_verifier

# APEX
# Avoid slow first-boot decompression on USB hard drives.
PRODUCT_COMPRESSED_APEX := false

# API level
PRODUCT_SHIPPING_API_LEVEL := 37

# ART
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

# Audio
# Lineage's mainline audio HAL routes HDMI by its ALSA jack controls and
# keeps a null speaker as the default output on an HDMI-only console.
# The AOSP AIDL effects are not visible to other APEXes, so the effects
# come from the legacy effect libraries behind the AIDL wrapper.
TARGET_AUDIO_EFFECT_HAL := legacy
TARGET_AUDIO_HAL := mainline

# Bluetooth
TARGET_BLUETOOTH_HAL := default-aidl

PRODUCT_PACKAGES += \
    android.hardware.bluetooth_le.prebuilt.xml

# Codec2
PRODUCT_PACKAGES += \
    android.hardware.media.c2-service.prospero

# Display
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/display/ps5-display-config.xml:$(TARGET_COPY_OUT_PRODUCT)/etc/displayconfig/default.xml

# Firmware
PRODUCT_PACKAGES += \
    linux_firmware_mt7921 \
    linux_firmware_mt7921-bt \
    prospero_vcn_firmware \
    prospero_vcn_firmware_ramdisk \
    wireless-regdb

# Built-in drivers need firmware before /vendor is mounted.
PS5_RAMDISK_FIRMWARE := $(TARGET_COPY_OUT_RECOVERY)/root/lib/firmware

PRODUCT_COPY_FILES += \
    external/linux-firmware-mainline/wireless-regdb/regulatory.db:$(PS5_RAMDISK_FIRMWARE)/regulatory.db \
    external/linux-firmware-mainline/wireless-regdb/regulatory.db.p7s:$(PS5_RAMDISK_FIRMWARE)/regulatory.db.p7s \
    $(foreach f,$(wildcard vendor/sony/prospero/proprietary/vendor/firmware/amdgpu/*.bin), \
        $(f):$(PS5_RAMDISK_FIRMWARE)/amdgpu/$(notdir $(f)))

# Graphics
PRODUCT_PACKAGES += \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle

# RADV from Lineage's Mesa (vulkan.radeon); EGL stays on ANGLE.
# minigbm-upstream allocates linear dumb buffers.
# mainline_common's option for ANGLE also declares the latest OpenGL ES dEQP level,
# which the PS5 has not been tested for.
TARGET_GRAPHICS_EGL := none
TARGET_GRAPHICS_VULKAN := mesa
TARGET_GRAPHICS_ALLOCATOR_HAL := minigbm-upstream
TARGET_MINIGBM_PLATFORM := generic

TARGET_GRAPHICS_COMPOSER_HAL := drm_hwcomposer

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.compute.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_4.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.version.xml

# HDMI-CEC
TARGET_TV_HDMI_CEC_HAL := baylibre

# Health
TARGET_HEALTH_HAL := batteryless

# Init
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_RECOVERY)/root/first_stage_ramdisk/fstab.ps5 \
    $(LOCAL_PATH)/init.ps5.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.ps5.rc \
    $(LOCAL_PATH)/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# vold ignores the USB boot disk because it holds /data and /metadata.
PRODUCT_PACKAGES += prospero_fstab_usb

# Overlays
PRODUCT_PACKAGES += \
    Ps5AudioOverlay \
    Ps5DisplayOverlay \
    Ps5LineageSdkOverlay \
    Ps5SettingsProviderOverlay

# Power
TARGET_POWER_HAL := none

PRODUCT_PACKAGES += \
    android.hardware.power-service.prospero

# Recovery
# The USB ports only work in host mode, so ADB needs the network.
TARGET_ENABLE_RECOVERY_ETHERNET_DHCP := true

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.recovery.ps5.rc:$(TARGET_COPY_OUT_RECOVERY)/root/init.recovery.ps5.rc

# Security
# Android has no access to a hardware-backed TEE on the PS5.
TARGET_GATEKEEPER_HAL := software-aidl
TARGET_KEYMINT_HAL_DEFAULT_INSIDE_APEX := false
TARGET_SECURITY_KEYMINT_HAL := default

# Thermal
PRODUCT_PACKAGES += \
    android.hardware.thermal-service.prospero

# TV
PRODUCT_PACKAGES += \
    android.hardware.ethernet.prebuilt.xml

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.software.app_widgets.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.app_widgets.xml

# USB
TARGET_SUPPORTS_USB_ACCESSORY_MODE := false

PRODUCT_PACKAGES += \
    android.hardware.usb.host.prebuilt.xml

# Wi-Fi
TARGET_HOSTAPD_AND_WPA_SUPPLICANT_FORM := none

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/init.prospero.wifi.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi.rc \
    $(LOCAL_PATH)/wifi/init.prospero.wifi-modules.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi-modules.rc \
    $(LOCAL_PATH)/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf

PRODUCT_PACKAGES += \
    android.hardware.wifi.direct.prebuilt.xml \
    android.hardware.wifi.prebuilt.xml \
    wpa_supplicant

# Not needed: no vibrator and sensors, and the power HAL handles the indicator light
TARGET_HAS_VIBRATOR := false
TARGET_LIGHT_HAL := none
TARGET_MEMTRACK_HAL := none
TARGET_SENSORS_HAL := none

# Inherit from mainline/common, after the options above
MAINLINE_COMMON_DISABLE_COMMON_PRODUCT_DEFS := true
TARGET_USES_MAINLINE_COMMON_AB_DEFS := false
include $(MAINLINE_COMMON_PATH)/mainline_common.mk

# Inherit proprietary files
$(call inherit-product-if-exists, vendor/sony/prospero/prospero-vendor.mk)
