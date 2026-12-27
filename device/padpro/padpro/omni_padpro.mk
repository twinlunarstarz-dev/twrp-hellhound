# TWRP product (omni based minimal manifest)
$(call inherit-product, $(SRC_TARGET_DIR)/product/embedded.mk)
$(call inherit-product, vendor/omni/config/common.mk)

PRODUCT_DEVICE := padpro

PRODUCT_NAME := omni_padpro
PRODUCT_BRAND := PadPro
PRODUCT_MODEL := Pad Pro MT6735
PRODUCT_MANUFACTURER := alps
