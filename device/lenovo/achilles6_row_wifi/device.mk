DEVICE_PATH := device/lenovo/achilles6_row_wifi

# Panel: 10.3" 1200x1920 portrait (live fb0 modes: 1200x1920p-0, 1216x3840)
TARGET_SCREEN_WIDTH := 1200
TARGET_SCREEN_HEIGHT := 1920

# Device codename assert (TB-X606F = achilles6_row_wifi)
TARGET_OTA_ASSERT_DEVICE := achilles6_row_wifi

# Ramdisk rc files installed into $(TARGET_ROOT_OUT) by $(DEVICE_PATH)/Android.mk
PRODUCT_PACKAGES += \
    init.recovery.mt6765.rc \
    init.recovery.usb.rc \
    ueventd.mt6765.rc
