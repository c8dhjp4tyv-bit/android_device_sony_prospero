#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/sony/prospero
MAINLINE_COMMON_PATH := device/mainline/common

# Architecture
TARGET_ARCH := x86_64
TARGET_ARCH_VARIANT := x86_64
TARGET_CPU_ABI := x86_64
TARGET_CPU_VARIANT := generic

TARGET_2ND_ARCH := x86
# The x86_64 variant builds 32-bit code for prescott and its post-RA scheduler,
# which reorders some loads wrongly in clang r596125 (llvm/llvm-project#166744).
TARGET_2ND_ARCH_VARIANT := sandybridge
TARGET_2ND_CPU_ABI := x86
TARGET_2ND_CPU_VARIANT := generic

# VINTF
DEVICE_MANIFEST_FILE := $(DEVICE_PATH)/manifest.xml

# Graphics
# Lineage's Mesa builds RADV through the mainline_common Mesa component;
# GLES stays on ANGLE.
BOARD_MESA3D_VULKAN_DRIVERS := amd
# libdrm_amdgpu 2.4.133+ for the SMEM with NULL PRT workaround.
BOARD_MESA3D_USES_LIBDRM_UPSTREAM := true
# Vulkan only: minigbm allocates buffers, so Mesa's GBM is not needed.
BOARD_MESA3D_MESON_ARGS += -Dgbm=disabled
# Vulkan Video for the Codec2 HAL: H.264/H.265 decode and encode, VP9 decode.
# Mesa hides it from apps, as the CDD requires.
BOARD_MESA3D_MESON_ARGS += \
    -Dvideo-codecs=h264dec,h264enc,h265dec,h265enc,vp9dec
MAINLINE_COMMON_DISABLE_COMMON_BOARD_DEFS := true
include $(MAINLINE_COMMON_PATH)/BoardConfigMainlineCommon.mk
# P010 and RGB10 dumb buffers for HEVC Main 10 and HDR10 output.
$(call soong_config_set_string_list,minigbm_upstream,cflags,\
    $(call soong_config_get,minigbm_upstream,cflags) -DDUMB_DRIVER_10BIT_FORMATS)

# Kernel
# idle=halt is what the community's PS5 Linux images use.
BOARD_KERNEL_CMDLINE := \
    console=ttynull \
    idle=halt \
    quiet \
    vt.global_cursor_default=0 \
    firmware_class.path=/vendor/firmware \
    androidboot.hardware=ps5 \
    androidboot.selinux=enforcing \
    ps5_cec.one_touch_play=0

BOARD_KERNEL_IMAGE_NAME := bzImage
TARGET_KERNEL_CONFIG := prospero_defconfig
TARGET_KERNEL_SOURCE := kernel/sony/prospero

# Boot image
# loader only supports boot image header versions 0 through 2.
BOARD_BOOT_HEADER_VERSION := 1
BOARD_MKBOOTIMG_ARGS += --header_version $(BOARD_BOOT_HEADER_VERSION)
BOARD_BOOTIMAGE_PARTITION_SIZE := 134217728
BOARD_KERNEL_PAGESIZE := 4096

# Bootloader
TARGET_NO_BOOTLOADER := true

# Recovery
BOARD_USES_RECOVERY_AS_BOOT := true
TARGET_RECOVERY_FSTAB_GENRULE := prospero_fstab_usb_gen
TARGET_RECOVERY_PIXEL_FORMAT := BGRX_8888
TARGET_RECOVERY_UI_LIB := //$(DEVICE_PATH):librecovery_ui_prospero

# Metadata
BOARD_USES_METADATA_PARTITION := true

# A/B OTA
AB_OTA_UPDATER := true
AB_OTA_PARTITIONS += \
    boot \
    product \
    system \
    system_ext \
    vendor

# Partitions
BOARD_FLASH_BLOCK_SIZE := 4096
BOARD_PRODUCTIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_SYSTEM_EXTIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
TARGET_USERIMAGES_USE_EXT4 := true

# Dynamic partitions
BOARD_SUPER_PARTITION_SIZE := 11274289152
BOARD_SUPER_PARTITION_GROUPS := prospero_dynamic_partitions
BOARD_PROSPERO_DYNAMIC_PARTITIONS_PARTITION_LIST := system system_ext product vendor
BOARD_PROSPERO_DYNAMIC_PARTITIONS_SIZE := 11270094848

# Space for add-ons, such as Google apps, that are installed from recovery.
include vendor/lineage/config/BoardConfigReservedSize.mk

TARGET_COPY_OUT_PRODUCT := product
TARGET_COPY_OUT_SYSTEM_EXT := system_ext
TARGET_COPY_OUT_VENDOR := vendor

# Properties
TARGET_PRODUCT_PROP += $(DEVICE_PATH)/product.prop
TARGET_SYSTEM_PROP += $(DEVICE_PATH)/system.prop
TARGET_VENDOR_PROP += $(DEVICE_PATH)/vendor.prop

# SELinux
BOARD_VENDOR_SEPOLICY_DIRS += \
    $(DEVICE_PATH)/sepolicy/vendor \
    $(MAINLINE_COMMON_PATH)/sepolicy/vendor

# Security patch level
VENDOR_SECURITY_PATCH := $(PLATFORM_SECURITY_PATCH)

# Wi-Fi
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true
