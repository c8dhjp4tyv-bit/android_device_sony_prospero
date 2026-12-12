#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/sony/prospero

include device/mainline/common/BoardConfigMainlineCommon.mk

# Architecture
TARGET_ARCH := x86_64
TARGET_ARCH_VARIANT := x86_64
TARGET_CPU_ABI := x86_64
TARGET_CPU_VARIANT := generic
TARGET_2ND_ARCH := x86
TARGET_2ND_ARCH_VARIANT := x86
TARGET_2ND_CPU_ABI := x86
TARGET_2ND_CPU_VARIANT := generic

# Kernel
# The loader has no bootconfig support, so androidboot.* goes on the cmdline.
BOARD_KERNEL_CMDLINE := \
    $(MAINLINE_COMMON_KERNEL_PARAMS) \
    $(MAINLINE_COMMON_ANDROIDBOOT_PARAMS) \
    console=tty0 \
    idle=halt \
    preempt=full \
    androidboot.hardware=ps5

BOARD_KERNEL_IMAGE_NAME := bzImage
TARGET_KERNEL_CONFIG := prospero_defconfig
TARGET_KERNEL_SOURCE := kernel/sony/prospero

# Boot image
# x86 has no device tree blob and the loader reads only v0-v2 images, so v1 is used here, which keeps kernel and ramdisk in a single boot image.
BOARD_BOOT_HEADER_VERSION := 1
# Tell mkbootimg to write a v1 header.
BOARD_MKBOOTIMG_ARGS += --header_version $(BOARD_BOOT_HEADER_VERSION)
# boot_a and boot_b are both 128 MiB on the disk.
BOARD_BOOTIMAGE_PARTITION_SIZE := 134217728
BOARD_KERNEL_PAGESIZE := 4096

# Recovery
# Recovery is in the boot image. If misc asks for recovery, the loader boots
# recovery, otherwise it adds androidboot.force_normal_boot=1.
BOARD_USES_RECOVERY_AS_BOOT := true
TARGET_NO_RECOVERY := true
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/fstab.ps5
# minui must match the AMD primary plane's XRGB8888.
TARGET_RECOVERY_PIXEL_FORMAT := BGRX_8888

# Metadata
# /metadata holds the FBE encryption keys and the A/B OTA state.
BOARD_USES_METADATA_PARTITION := true

# Partitions
# GPT: boot (FAT, loader files), boot_a, boot_b, misc, metadata, super, userdata.
AB_OTA_UPDATER := true
AB_OTA_PARTITIONS += boot system system_ext product vendor

BOARD_FLASH_BLOCK_SIZE := 4096
BOARD_PRODUCTIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_SYSTEM_EXTIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
TARGET_USERIMAGES_USE_EXT4 := true

# super is 10752 MiB on the disk; 4 MiB of it is kept for its own metadata.
BOARD_SUPER_PARTITION_SIZE := 11274289152
BOARD_SUPER_PARTITION_GROUPS := prospero_dynamic_partitions
BOARD_PROSPERO_DYNAMIC_PARTITIONS_PARTITION_LIST := system system_ext product vendor
BOARD_PROSPERO_DYNAMIC_PARTITIONS_SIZE := $(shell expr $(BOARD_SUPER_PARTITION_SIZE) - 4194304)

TARGET_COPY_OUT_PRODUCT := product
TARGET_COPY_OUT_SYSTEM_EXT := system_ext
TARGET_COPY_OUT_VENDOR := vendor

# Graphics
# radeonsi provides GBM/gralloc buffers, RADV (amd) provides Vulkan for ANGLE.
BOARD_MESA3D_GALLIUM_DRIVERS := radeonsi
BOARD_MESA3D_VULKAN_DRIVERS := amd