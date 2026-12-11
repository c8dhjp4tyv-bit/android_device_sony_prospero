#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/sony/prospero

## Architecture
TARGET_ARCH := x86_64
TARGET_ARCH_VARIANT := x86_64
TARGET_CPU_ABI := x86_64
TARGET_CPU_VARIANT := generic
TARGET_IS_64_BIT := true

## Bluetooth
BOARD_HAVE_BLUETOOTH := true

## Graphics
BOARD_USES_DRM_HWCOMPOSER := true
BOARD_USES_MINIGBM := true
TARGET_USES_HWC2 := true

## HIDL
DEVICE_MANIFEST_FILE := $(DEVICE_PATH)/manifest.xml
DEVICE_MATRIX_FILE := $(DEVICE_PATH)/compatibility_matrix.xml

## Kernel
# The PS5 loader picks boot_a or boot_b and appends this to cmdline.txt;
# see initramfs/README.md.
# Android's HDMI control service owns one-touch play.
BOARD_KERNEL_CMDLINE := console=tty0 idle=halt preempt=full firmware_class.path=/vendor/firmware androidboot.hardware=ps5 androidboot.selinux=enforcing ps5_cec.one_touch_play=0 fan.firmware_auto=1
# x86 has no DTB; header v1 keeps kernel and ramdisk in one standard image.
BOARD_BOOT_HEADER_VERSION := 1
BOARD_MKBOOTIMG_ARGS += --header_version $(BOARD_BOOT_HEADER_VERSION)
BOARD_BOOTIMAGE_PARTITION_SIZE := 134217728
BOARD_KERNEL_PAGESIZE := 4096
# Recovery lives in the boot image; the loader adds
# androidboot.force_normal_boot=1 unless misc asks for recovery.
BOARD_USES_RECOVERY_AS_BOOT := true
TARGET_NO_RECOVERY := true
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/fstab.ps5
# Minui draws 32-bit pixels; use the AMD primary plane's XRGB8888 format.
TARGET_RECOVERY_PIXEL_FORMAT := BGRX_8888
BOARD_KERNEL_IMAGE_NAME := bzImage
TARGET_KERNEL_CONFIG := prospero_defconfig
TARGET_KERNEL_SOURCE := kernel/sony/prospero
TARGET_NO_BOOTLOADER := true

## Metadata
BOARD_USES_METADATA_PARTITION := true

## Partitions
AB_OTA_UPDATER := true
AB_OTA_PARTITIONS += boot system system_ext product vendor
# GPT: boot (FAT, loader files), boot_a, boot_b, misc, metadata, super, userdata.
BOARD_FLASH_BLOCK_SIZE := 4096
BOARD_PRODUCTIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_SYSTEM_EXTIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4

BOARD_SUPER_PARTITION_SIZE := 11274289152
BOARD_SUPER_PARTITION_GROUPS := prospero_dynamic_partitions
BOARD_PROSPERO_DYNAMIC_PARTITIONS_PARTITION_LIST := system system_ext product vendor
BOARD_PROSPERO_DYNAMIC_PARTITIONS_SIZE := 11270094848

TARGET_COPY_OUT_PRODUCT := product
TARGET_COPY_OUT_SYSTEM_EXT := system_ext
TARGET_COPY_OUT_VENDOR := vendor
TARGET_USERIMAGES_USE_EXT4 := true

## SELinux
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor

## Wi-Fi
# Use the vendor AIDL supplicant with Linux nl80211.
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true
