# Sony PlayStation 5 (Oberon / GFX1013).
PRODUCT_IS_ATV := true
PRODUCT_CHARACTERISTICS := tv
PRODUCT_SUPPORTS_TUNER := false
PRODUCT_LOCALES := en_US

$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/languages_full.mk)
$(call inherit-product, device/google/atv/products/atv_system.mk)
$(call inherit-product, device/google/atv/products/atv_system_ext.mk)
$(call inherit-product, device/google/atv/products/atv_product.mk)
# Keep the platform vendor baseline; device.mk selects the PS5 HALs.
$(call inherit-product, $(SRC_TARGET_DIR)/product/media_vendor.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/non_ab_device.mk)
$(call inherit-product, vendor/lineage/config/common_full_tv.mk)
$(call inherit-product, device/sony/prospero/device.mk)

# Keep the storage picker for sideloaded apps and the vendor network utility.
PRODUCT_PACKAGES += DocumentsUI netutils-wrapper-1.0

PRODUCT_NAME := lineage_prospero
PRODUCT_DEVICE := prospero
PRODUCT_BRAND := Sony
PRODUCT_MODEL := Sony PlayStation 5 Slim
PRODUCT_MANUFACTURER := Sony
