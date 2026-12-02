#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Not set in time to check, so set before everything else
PRODUCT_IS_ATV := true

PRODUCT_CHARACTERISTICS := tv
PRODUCT_LOCALES := en_US
PRODUCT_SUPPORTS_TUNER := false

# Inherit some common AOSP stuff
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/languages_full.mk)
$(call inherit-product, device/google/atv/products/atv_system.mk)
$(call inherit-product, device/google/atv/products/atv_system_ext.mk)
$(call inherit-product, device/google/atv/products/atv_product.mk)
# atv_vendor.mk is not inherited: it adds legacy audio, time and TV input
# HALs that this device does not use. device.mk selects the PS5 HALs.
$(call inherit-product, $(SRC_TARGET_DIR)/product/media_vendor.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/non_ab_device.mk)

# Inherit some common Lineage stuff
$(call inherit-product, vendor/lineage/config/common_full_tv.mk)

# Inherit device configuration
$(call inherit-product, $(LOCAL_PATH)/device.mk)

# Keep the storage picker for sideloaded apps and the vendor network utility.
PRODUCT_PACKAGES += \
    DocumentsUI \
    netutils-wrapper-1.0

## Device identifier. This must come after all inclusions
PRODUCT_BRAND := Sony
PRODUCT_DEVICE := prospero
PRODUCT_MANUFACTURER := Sony
PRODUCT_MODEL := Sony PlayStation 5 Slim
PRODUCT_NAME := lineage_prospero
