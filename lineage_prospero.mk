#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# The inherited makefiles check this
PRODUCT_IS_ATV := true

PRODUCT_CHARACTERISTICS := tv
PRODUCT_SUPPORTS_TUNER := false

# Inherit common AOSP configuration
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/languages_default.mk)

# Not atv_base.mk: its vendor part adds legacy HALs that the PS5 does not use.
$(call inherit-product, device/google/atv/products/atv_system.mk)
$(call inherit-product, device/google/atv/products/atv_system_ext.mk)
$(call inherit-product, device/google/atv/products/atv_product.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/media_vendor.mk)

# Inherit common LineageOS TV configuration
$(call inherit-product, vendor/lineage/config/common_full_tv.mk)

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

PRODUCT_GMS_CLIENTID_BASE := android-sony-tv
