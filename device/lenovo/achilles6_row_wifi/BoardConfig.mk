# Lenovo Tab M10 FHD (TB-X606F / achilles6_row_wifi, MT6765) - TWRP 3.7.0_9
# Build tree: Recovery/build-twrp/twrp-7.1 (same manifest as the MT6735 Pad Pro tree).
# Every value below was verified live or from AndroidBackup/ on 2026-12-26
# (see wiki/projects/lenovo-m10fhd-a17/current-state.md).
DEVICE_PATH := device/lenovo/achilles6_row_wifi

# Platform (ro.board.platform=mt6765, kernel cmdline bootopt=64S3,32N2,64N2)
TARGET_BOARD_PLATFORM := mt6765
TARGET_BOOTLOADER_BOARD_NAME := mt6765
TARGET_NO_BOOTLOADER := true
TARGET_NO_RADIOIMAGE := true

# Architecture: arm64 kernel, arm64-v8a + armeabi-v7a userspace (zygote64_32)
TARGET_ARCH := arm64
TARGET_ARCH_VARIANT := armv8-a
TARGET_CPU_ABI := arm64-v8a
TARGET_CPU_ABI2 :=
TARGET_CPU_VARIANT := cortex-a53

TARGET_2ND_ARCH := arm
TARGET_2ND_ARCH_VARIANT := armv7-a-neon
TARGET_2ND_CPU_ABI := armeabi-v7a
TARGET_2ND_CPU_ABI2 := armeabi
TARGET_2ND_CPU_VARIANT := cortex-a53

# Kernel: prebuilt from the stock TB-X606F recovery image (identical to
# src-mcladams-x606f/prebuilt/x606f_zImage, 9414171 bytes).
# Stock recovery.img header: base 0x40078000, pagesize 2048, header v1,
# kernel load 0x40080000, ramdisk load 0x51b00000, tags 0x47880000.
TARGET_PREBUILT_KERNEL := $(DEVICE_PATH)/prebuilt/x606f_zImage
BOARD_KERNEL_BASE := 0x40078000
BOARD_KERNEL_PAGESIZE := 2048
BOARD_KERNEL_OFFSET := 0x00008000
BOARD_RAMDISK_OFFSET := 0x11a88000
BOARD_KERNEL_TAGS_OFFSET := 0x07808000
BOARD_BOOTIMG_HEADER_VERSION := 1
BOARD_CUSTOM_MKBOOTIMG := /usr/bin/mkbootimg
BOARD_KERNEL_CMDLINE := bootopt=64S3,32N2,64N2 androidboot.selinux=permissive
BOARD_MKBOOTIMG_ARGS := --kernel_offset $(BOARD_KERNEL_OFFSET) --ramdisk_offset $(BOARD_RAMDISK_OFFSET) --tags_offset $(BOARD_KERNEL_TAGS_OFFSET) --header_version $(BOARD_BOOTIMG_HEADER_VERSION)

# Partitions (AndroidBackup/PARTITION_LAYOUT.tsv + live /dev/block/by-name)
BOARD_FLASH_BLOCK_SIZE := 131072
BOARD_BOOTIMAGE_PARTITION_SIZE := 0x2000000
BOARD_RECOVERYIMAGE_PARTITION_SIZE := 0x2000000
BOARD_SYSTEMIMAGE_PARTITION_SIZE := 0xf3800000
TARGET_USERIMAGES_USE_EXT4 := true
BOARD_HAS_LARGE_FILESYSTEM := true

# Recovery
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/recovery/root/etc/recovery.fstab
TARGET_RECOVERY_PIXEL_FORMAT := RGBX_8888
BOARD_HAS_NO_SELECT_BUTTON := true
RECOVERY_SDCARD_ON_DATA := true

# TWRP
ifneq ($(wildcard bootable/recovery/gui),)
RECOVERY_VARIANT := twrp
endif
TW_THEME := portrait_hdpi
TW_SCREEN_BLANK_ON_BOOT := true
TW_DEFAULT_LANGUAGE := en
# /sys/class/backlight does not exist on this kernel; stock 3.6.0_11 logged it.
# Live: /sys/class/leds/lcd-backlight/brightness, max_brightness 255.
TW_BRIGHTNESS_PATH := /sys/class/leds/lcd-backlight/brightness
TW_MAX_BRIGHTNESS := 255
TW_DEFAULT_BRIGHTNESS := 255
TW_NO_REBOOT_BOOTLOADER := false
TW_EXCLUDE_SUPERSU := true
TW_EXCLUDE_TWRPAPP := true
# FDE/FBE crypto code (libe4crypt + libcryptfsfde). Needed so TWRP detects the
# FBE /data and skips the decrypt prompt + /data file backup instead of failing.
TW_INCLUDE_CRYPTO := true
# The saved init.recovery.usb.rc from bootable/recovery/etc drives the legacy
# /sys/class/android_usb/android0 gadget, which this kernel does not expose.
# rootdir/init.recovery.usb.rc drives the configfs gadget (/config/usb_gadget/g1).
TW_EXCLUDE_DEFAULT_USB_INIT := true
TW_EXCLUDE_ENCRYPTED_BACKUPS := true
TW_ENABLE_DOWNLOAD_MODE := true
TW_ENABLE_EDL_MODE := true
