# TWRP product: Lenovo Tab M10 FHD (TB-X606F / achilles6_row_wifi, MT6765)
# Built inside Recovery/build-twrp/twrp-7.1 with bootable/recovery = the Lenovo
# TWRP fork (Recovery/src-lenovo-m10-twrp, TWRP 3.7.0_9).
$(call inherit-product, $(SRC_TARGET_DIR)/product/embedded.mk)
$(call inherit-product, vendor/omni/config/common.mk)

PRODUCT_DEVICE := achilles6_row_wifi

PRODUCT_NAME := omni_achilles6_row_wifi
PRODUCT_BRAND := Lenovo
PRODUCT_MODEL := Lenovo TB-X606F
PRODUCT_MANUFACTURER := LENOVO

$(call inherit-product, device/lenovo/achilles6_row_wifi/device.mk)
