#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := device/sony/prospero

## Audio
# The reference AIDL audio modules: HDMI is an external output connected from
# the HDA jack, with a silent attached bus as the default device.
PS5_AUDIO_COMMON := frameworks/av/services/audiopolicy/config

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    $(PS5_AUDIO_COMMON)/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    $(PS5_AUDIO_COMMON)/bluetooth_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration_7_0.xml \
    $(PS5_AUDIO_COMMON)/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    $(PS5_AUDIO_COMMON)/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    $(PS5_AUDIO_COMMON)/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml

PRODUCT_PACKAGES += \
    com.android.hardware.audio \
    Ps5AudioOverlay

## USB
# Host ports only; the console has no USB device mode.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.usb.host.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.host.xml

## Bluetooth
# The internal USB controller is brought up by btusb; the AIDL HAL uses
# the Linux HCI user channel.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml

PRODUCT_PACKAGES += \
    android.hardware.bluetooth-service.default

PRODUCT_PRODUCT_PROPERTIES += \
    bluetooth.profile.a2dp.source.enabled=true \
    bluetooth.profile.avrcp.target.enabled=true \
    bluetooth.profile.hid.host.enabled=true

# A2DP is encoded by the Bluetooth stack, not offloaded to the controller.
PRODUCT_VENDOR_PROPERTIES += \
    ro.bluetooth.a2dp_offload.supported=false

## Codec2
# The vendor AVC decoder and the platform software store both use AIDL.
PRODUCT_PACKAGES += \
    android.hardware.media.c2-service.prospero

PRODUCT_VENDOR_PROPERTIES += \
    media.c2.hal.selection=aidl

## A/B updates
$(call inherit-product, $(SRC_TARGET_DIR)/product/virtual_ab_ota/vabc_features.mk)
PRODUCT_VIRTUAL_AB_COMPRESSION_METHOD := lz4
PRODUCT_USE_DYNAMIC_PARTITIONS := true
PRODUCT_BUILD_SUPER_PARTITION := true

AB_OTA_POSTINSTALL_CONFIG += \
    RUN_POSTINSTALL_system=true \
    POSTINSTALL_PATH_system=system/bin/otapreopt_script \
    FILESYSTEM_TYPE_system=ext4 \
    POSTINSTALL_OPTIONAL_system=true

PRODUCT_PACKAGES += \
    otapreopt_script \
    com.android.hardware.boot \
    snapuserd_ramdisk \
    update_engine \
    update_engine_client \
    update_verifier \
    bootctl

## Display
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/display/ps5-display-config.xml:$(TARGET_COPY_OUT_PRODUCT)/etc/displayconfig/default.xml

PRODUCT_PACKAGES += \
    Ps5DisplayOverlay \
    Ps5LineageSdkOverlay \
    Ps5SettingsProviderOverlay

PRODUCT_PROPERTY_OVERRIDES += \
    ro.sf.lcd_density=213

# Let games use the monitor's full refresh rate instead of 60 Hz.
PRODUCT_VENDOR_PROPERTIES += \
    ro.surface_flinger.game_default_frame_rate_override=0 \
    ro.surface_flinger.has_HDR_display=true \
    ro.surface_flinger.has_wide_color_display=true

## HDMI-CEC
# A TV-form-factor Android device that acts as an HDMI source, not a TV sink.
PRODUCT_SYSTEM_PROPERTIES += \
    ro.hdmi.cec_device_types=playback_device

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.hdmi.cec.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.hdmi.cec.xml

PRODUCT_PACKAGES += \
    android.hardware.tv.hdmi-service.prospero

## Graphics
# GLES via ANGLE on Vulkan. Vulkan driver: RADV (vulkan.radv, built from
# external/mesa3d with the ps5radv Soong modules); SwiftShader (vulkan.pastel)
# stays installed as a fallback (set ro.hardware.vulkan=pastel).
PRODUCT_PACKAGES += \
    android.hardware.graphics.allocator-service.minigbm \
    com.android.hardware.graphics.composer.drm_hwcomposer \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle \
    mapper.minigbm \
    vulkan.pastel \
    vulkan.radv

PRODUCT_PROPERTY_OVERRIDES += \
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
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_RECOVERY)/root/first_stage_ramdisk/fstab.ps5 \
    $(LOCAL_PATH)/init.ps5.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.ps5.rc \
    $(LOCAL_PATH)/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# Never let a generic vold offer to format the USB disk Android boots from.
ifneq ($(wildcard system/vold/ProsperoBootDisk.h),)
PRODUCT_PACKAGES += prospero_fstab_usb
else
PRODUCT_COPY_FILES += $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.ps5
endif

## Power
# Shows sleep on the indicator light.
PRODUCT_PACKAGES += \
    android.hardware.power-service.prospero

## Health
PRODUCT_PACKAGES += \
    android.hardware.health-service.prospero

## Security
# The console has no TEE that Android can use.
PRODUCT_PACKAGES += \
    android.hardware.security.keymint-service \
    com.android.hardware.gatekeeper.nonsecure

## Thermal
PRODUCT_PACKAGES += \
    android.hardware.thermal-service.prospero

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

# Built-in drivers load these before /vendor is mounted. The boot image
# ramdisk is the recovery ramdisk (recovery as boot).
PS5_RAMDISK_FIRMWARE := $(TARGET_COPY_OUT_RECOVERY)/root/lib/firmware
PRODUCT_COPY_FILES += \
    external/wireless-regdb/regulatory.db:$(PS5_RAMDISK_FIRMWARE)/regulatory.db \
    external/wireless-regdb/regulatory.db.p7s:$(PS5_RAMDISK_FIRMWARE)/regulatory.db.p7s \
    $(foreach f,$(wildcard vendor/sony/prospero/proprietary/vendor/firmware/amdgpu/*.bin), \
        $(f):$(PS5_RAMDISK_FIRMWARE)/amdgpu/$(notdir $(f)))

## Wi-Fi
# Client Wi-Fi uses nl80211 and the AIDL supplicant on the kernel-created wlan0.
# Do not register a legacy vendor Wi-Fi HAL without an implementation for mt76.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/init.prospero.wifi.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi.rc \
    $(LOCAL_PATH)/wifi/init.prospero.wifi-modules.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi-modules.rc \
    $(LOCAL_PATH)/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.direct.xml

# The AIDL supplicant creates a cfg80211 P2P_DEVICE off the mt7921 station.
PRODUCT_VENDOR_PROPERTIES += \
    wifi.direct.interface=p2p-dev-wlan0

PRODUCT_PACKAGES += \
    wpa_supplicant

## Inherit from the audio effects makefile
$(call inherit-product, hardware/interfaces/audio/aidl/default/audio_effects.mk)

## Inherit the same ART heap profile as the AOSP Cuttlefish TV product
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

## Inherit from the proprietary files makefile
$(call inherit-product-if-exists, vendor/sony/prospero/prospero-vendor.mk)
