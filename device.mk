#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := device/sony/prospero

## Audio
# Keep the reference AIDL audio modules, with a Prospero-specific primary route
# to the built-in HDMI PCM exposed by the PS5 kernel.
PS5_AUDIO_COMMON := frameworks/av/services/audiopolicy/config
PS5_AUDIO_REFERENCE := device/google/cuttlefish/shared/config/audio/policy

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    $(PS5_AUDIO_COMMON)/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    $(PS5_AUDIO_COMMON)/bluetooth_with_le_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_with_le_audio_policy_configuration_7_0.xml \
    $(PS5_AUDIO_COMMON)/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    $(PS5_AUDIO_COMMON)/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    $(PS5_AUDIO_REFERENCE)/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml

PRODUCT_PACKAGES += \
    com.android.hardware.audio

## Bluetooth
# The internal USB controller is brought up by btusb; the AIDL HAL uses
# the Linux HCI user channel. Requires the Prospero Bluetooth kernel fragment.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml

PRODUCT_PACKAGES += \
    android.hardware.bluetooth-service.default

PRODUCT_PRODUCT_PROPERTIES += \
    bluetooth.profile.hid.host.enabled=true

## Codec2
# The software Codec2 store registers over AIDL; HIDL discovery is unavailable.
PRODUCT_VENDOR_PROPERTIES += \
    media.c2.hal.selection=aidl

## Dynamic partitions
PRODUCT_USE_DYNAMIC_PARTITIONS := true
PRODUCT_BUILD_SUPER_PARTITION := true

## Display
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/display/ps5-display-config.xml:$(TARGET_COPY_OUT_PRODUCT)/etc/displayconfig/default.xml

PRODUCT_PACKAGES += \
    Ps5DisplayOverlay \
    Ps5SettingsProviderOverlay

PRODUCT_PROPERTY_OVERRIDES += \
    ro.sf.lcd_density=213

# Let games use the monitor's full refresh rate instead of 60 Hz.
PRODUCT_VENDOR_PROPERTIES += \
    ro.surface_flinger.game_default_frame_rate_override=0

## Graphics
# GLES via ANGLE on Vulkan. Vulkan driver: RADV (vulkan.radv, built from
# external/mesa3d with the ps5radv Soong modules); SwiftShader (vulkan.pastel)
# stays installed as a fallback (set ro.hardware.vulkan=pastel).
$(call soong_config_set_bool,minigbm,ps5_linear_drm,true)

PRODUCT_PACKAGES += \
    android.hardware.graphics.allocator-service.minigbm \
    com.android.hardware.graphics.composer.drm_hwcomposer \
    gralloc.minigbm \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle \
    mapper.minigbm \
    vulkan.pastel \
    vulkan.radv

PRODUCT_PROPERTY_OVERRIDES += \
    ro.hardware.gralloc=minigbm \
    ro.hardware.hwcomposer=drm

# RADV exposes Vulkan 1.1 on Android builds.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.compute.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_1.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.version.xml

PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=angle \
    ro.hardware.vulkan=radv \
    ro.opengles.version=196610

## Init
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_RAMDISK)/fstab.ps5 \
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.ps5 \
    $(LOCAL_PATH)/init.prospero.memfd.rc:$(TARGET_COPY_OUT_SYSTEM_EXT)/etc/init/init.prospero.memfd.rc \
    $(LOCAL_PATH)/init.ps5.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.ps5.rc \
    $(LOCAL_PATH)/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

## Power
# Shows sleep on the indicator light.
PRODUCT_PACKAGES += \
    android.hardware.power-service.prospero

## Software HALs
# So that system_server can start without a TEE or vendor hardware.
PRODUCT_PACKAGES += \
    android.hardware.health-service.example \
    android.hardware.lights-service.example \
    android.hardware.security.keymint-service \
    android.hardware.usb-service.example \
    com.android.hardware.gatekeeper.nonsecure \
    com.android.hardware.thermal \
    com.android.hardware.vibrator

## TV
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ps5-tv-features.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/ps5-tv-features.xml

PRODUCT_PACKAGES += \
    TvProvider

## Updatable APEX
# The first-boot capex decompression takes ~20 minutes on the USB HDD: ship plain APEXes.
PRODUCT_COMPRESSED_APEX := false

## Firmware
# MT7961 Bluetooth and Wi-Fi from linux-firmware, wireless regulatory database.
PRODUCT_PACKAGES += \
    linux_firmware_mt7921 \
    linux_firmware_mt7921-bt

PRODUCT_COPY_FILES += \
    external/wireless-regdb/regulatory.db:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db \
    external/wireless-regdb/regulatory.db.p7s:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db.p7s

# Built-in drivers load these before /vendor is mounted.
PRODUCT_COPY_FILES += \
    external/wireless-regdb/regulatory.db:$(TARGET_COPY_OUT_RAMDISK)/lib/firmware/regulatory.db \
    external/wireless-regdb/regulatory.db.p7s:$(TARGET_COPY_OUT_RAMDISK)/lib/firmware/regulatory.db.p7s \
    external/linux-firmware/mt7921-bt/mediatek/BT_RAM_CODE_MT7961_1_2_hdr.bin:$(TARGET_COPY_OUT_RAMDISK)/lib/firmware/mediatek/BT_RAM_CODE_MT7961_1_2_hdr.bin \
    $(foreach f,$(wildcard vendor/sony/prospero/proprietary/vendor/firmware/amdgpu/*.bin), \
        $(f):$(TARGET_COPY_OUT_RAMDISK)/lib/firmware/amdgpu/$(notdir $(f)))

## Wi-Fi
# Client Wi-Fi uses nl80211 and the AIDL supplicant on the kernel-created wlan0.
# Do not register a legacy vendor Wi-Fi HAL without an implementation for mt76.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/init.prospero.wifi.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi.rc \
    $(LOCAL_PATH)/wifi/init.prospero.wifi-modules.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi-modules.rc \
    $(LOCAL_PATH)/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml

PRODUCT_PACKAGES += \
    wpa_supplicant

## Inherit from the audio effects makefile
$(call inherit-product, hardware/interfaces/audio/aidl/default/audio_effects.mk)

## Inherit the same ART heap profile as the AOSP Cuttlefish TV product
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

## Inherit from the proprietary files makefile
$(call inherit-product-if-exists, vendor/sony/prospero/prospero-vendor.mk)
