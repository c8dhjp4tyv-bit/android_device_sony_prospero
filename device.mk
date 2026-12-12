#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/sony/prospero

# Pick which mainline_common components PS5 uses.
TARGET_AUDIO_HAL := default-aidl
TARGET_BOOT_HAL := default
TARGET_KEYMINT_HAL_DEFAULT_INSIDE_APEX := false
TARGET_HAS_BATTERY := false
TARGET_GRAPHICS_EGL := angle
TARGET_GRAPHICS_ALLOCATOR_HAL := minigbm
TARGET_HEALTH_HAL := batteryless
TARGET_LIGHT_HAL := none
TARGET_SENSORS_HAL := none
TARGET_HAS_VIBRATOR := false
TARGET_SUPPORTS_SUSPEND := true
TARGET_SUPPORTS_USB_ACCESSORY_MODE := false
TARGET_FOLLOWS_LATEST_VINTF_TARGET_LEVEL := true
TARGET_USES_MAINLINE_COMMON_AB_DEFS := true

$(call inherit-product, device/mainline/common/mainline_common.mk)
## a/b updates
$(call inherit-product, $(SRC_TARGET_DIR)/product/virtual_ab_ota/vabc_features.mk)
PRODUCT_VIRTUAL_AB_COMPRESSION_METHOD := lz4
PRODUCT_USE_DYNAMIC_PARTITIONS := true
PRODUCT_BUILD_SUPER_PARTITION := true

AB_OTA_POSTINSTALL_CONFIG += FILESYSTEM_TYPE_system=ext4

PRODUCT_PACKAGES += snapuserd_ramdisk bootctl

PRODUCT_VENDOR_PROPERTIES += ro.sf.lcd_density=213

## Init
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/fstab.ps5:$(TARGET_COPY_OUT_RECOVERY)/root/first_stage_ramdisk/fstab.ps5 \
    $(DEVICE_PATH)/init.ps5.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.ps5.rc \
    $(DEVICE_PATH)/fstab.ps5:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.ps5


# Compressed APEXes take ~20 minutes to decompress on the first boot from a USB HDD.
PRODUCT_COMPRESSED_APEX := false

## Inherit the same ART heap profile as the AOSP Cuttlefish TV product
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

## Inherit from the proprietary files makefile
$(call inherit-product-if-exists, vendor/sony/prospero/prospero-vendor.mk)
