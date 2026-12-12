#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

#tell its a tv
PRODUCT_IS_ATV := true
PRODUCT_CHARACTERISTICS := tv
PRODUCT_LOCALES := en_US
PRODUCT_SUPPORTS_TUNER := false

# Inherit common AOSP configuration
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/languages_full.mk)

# Inherit Android TV configuration
$(call inherit-product, device/google/atv/products/atv_system.mk)
$(call inherit-product, device/google/atv/products/atv_system_ext.mk)
$(call inherit-product, device/google/atv/products/atv_product.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/media_vendor.mk)

# Inherit common Lineage TV configuration
$(call inherit-product, vendor/lineage/config/common_tv.mk)

# Inherit device configuration
$(call inherit-product, $(LOCAL_PATH)/device.mk)

# Packages
PRODUCT_PACKAGES += \
    DocumentsUI \
    netutils-wrapper-1.0

# Device identifiers
PRODUCT_NAME := lineage_prospero
PRODUCT_DEVICE := prospero
PRODUCT_BRAND := Sony
PRODUCT_MANUFACTURER := Sony
PRODUCT_MODEL := PlayStation 5