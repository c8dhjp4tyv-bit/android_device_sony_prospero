LOCAL_PATH := device/sony/prospero
$(call inherit-product-if-exists, vendor/sony/prospero/prospero-vendor.mk)
$(call inherit-product, hardware/interfaces/audio/aidl/default/audio_effects.mk)
# Use the same ART heap profile as the AOSP Cuttlefish TV product.
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

# ANGLE/SwiftShader need CPU-mappable linear scanout buffers on PS5.
$(call soong_config_set_bool,minigbm,ps5_linear_drm,true)

PRODUCT_PACKAGES += \
    com.android.hardware.graphics.composer.drm_hwcomposer \
    android.hardware.graphics.allocator-service.minigbm \
    mapper.minigbm \
    gralloc.minigbm \
    com.android.hardware.audio \
    Ps5DisplayOverlay \
    TvProvider

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ps5-tv-features.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/ps5-tv-features.xml \
    $(LOCAL_PATH)/display/ps5-display-config.xml:$(TARGET_COPY_OUT_PRODUCT)/etc/displayconfig/default.xml

# Keep the reference AIDL audio modules, with a Prospero-specific primary route
# to the built-in HDMI PCM exposed by the PS5 kernel.
PS5_AUDIO_REFERENCE := device/google/cuttlefish/shared/config/audio/policy
PS5_AUDIO_COMMON := frameworks/av/services/audiopolicy/config
PRODUCT_COPY_FILES += \
    $(PS5_AUDIO_REFERENCE)/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    $(PS5_AUDIO_COMMON)/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    $(PS5_AUDIO_COMMON)/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    $(PS5_AUDIO_COMMON)/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    $(PS5_AUDIO_COMMON)/bluetooth_with_le_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_with_le_audio_policy_configuration_7_0.xml

# The internal USB controller is brought up by btusb; the AIDL HAL uses
# the Linux HCI user channel. Requires the Prospero Bluetooth kernel fragment.
PRODUCT_PACKAGES += android.hardware.bluetooth-service.default
PRODUCT_PRODUCT_PROPERTIES += bluetooth.profile.hid.host.enabled=true
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml

# Client Wi-Fi uses nl80211 and the AIDL supplicant on the kernel-created wlan0.
# Do not register a legacy vendor Wi-Fi HAL without an implementation for mt76.
PRODUCT_PACKAGES += wpa_supplicant
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    $(LOCAL_PATH)/wifi/init.prospero.wifi.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.prospero.wifi.rc \
    $(LOCAL_PATH)/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf

# The software Codec2 store registers over AIDL; HIDL discovery is unavailable.
PRODUCT_VENDOR_PROPERTIES += media.c2.hal.selection=aidl

# Software HALs so that system_server can start without a TEE or vendor hardware
PRODUCT_PACKAGES += \
    android.hardware.security.keymint-service \
    android.hardware.health-service.example \
    android.hardware.lights-service.example \
    android.hardware.usb-service.example \
    com.android.hardware.gatekeeper.nonsecure \
    com.android.hardware.power \
    com.android.hardware.thermal \
    com.android.hardware.vibrator

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.ps5.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.ps5.rc \
    $(LOCAL_PATH)/init.prospero.memfd.rc:$(TARGET_COPY_OUT_SYSTEM_EXT)/etc/init/init.prospero.memfd.rc \
    $(LOCAL_PATH)/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc \
    $(LOCAL_PATH)/fstab.ps5:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.ps5

PRODUCT_PROPERTY_OVERRIDES += \
    ro.hardware.gralloc=minigbm \
    ro.hardware.hwcomposer=drm

# GLES via ANGLE on Vulkan. Vulkan driver: RADV (vulkan.radv, built from external/mesa3d with the ps5radv
# Soong modules); SwiftShader (vulkan.pastel) stays installed as a fallback (set ro.hardware.vulkan=pastel).
PRODUCT_PACKAGES += \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle \
    vulkan.pastel \
    vulkan.radv

PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=angle \
    ro.hardware.vulkan=radv \
    ro.opengles.version=196610

PRODUCT_PROPERTY_OVERRIDES += \
    ro.sf.lcd_density=213

# The first-boot capex decompression takes ~20 minutes on the USB HDD: ship plain APEXes
PRODUCT_COMPRESSED_APEX := false
