# Lenovo M10 FHD TWRP recovery branch

Branch `lenovo` is based on `master` and contains only Lenovo device files and Lenovo-only recovery deltas. The shared code remains on `master`.

## Required device paths

- Device tree: `device/lenovo/achilles6_row_wifi/`
- Product: `omni_achilles6_row_wifi-eng`
- AOSP tree: `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/Recovery/build-twrp/twrp-7.1`
- Private layout: `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/AndroidBackup/PARTITION_LAYOUT.tsv`
- Approved private export: `/home/twinfinz/.hermes/workspace/repository-cleanup/lenovo-recovery`

## Build steps

```sh
BRANCH=/home/twinfinz/.hermes/workspace/repository-cleanup/twrp-branches
AOSP=/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/Recovery/build-twrp/twrp-7.1
EXPORT=/home/twinfinz/.hermes/workspace/repository-cleanup/lenovo-recovery
git -C "$BRANCH" checkout lenovo
cp -a "$BRANCH/bootable/recovery/." "$AOSP/bootable/recovery/"
cp -a "$BRANCH/device/lenovo/." "$AOSP/device/lenovo/"
cp -a "$EXPORT/bootable/recovery/prebuilt/." "$AOSP/bootable/recovery/prebuilt/"
cp -a "$EXPORT/bootable/recovery/fb2png/libpng/lib/libpng.a" "$AOSP/bootable/recovery/fb2png/libpng/lib/"
cp -a "$EXPORT/bootable/recovery/gui/theme/common/fonts/." "$AOSP/bootable/recovery/gui/theme/common/fonts/"
cp -a "$EXPORT/bootable/recovery/gui/theme/extra-languages/fonts/." "$AOSP/bootable/recovery/gui/theme/extra-languages/fonts/"
cp -a "$EXPORT/device/lenovo/achilles6_row_wifi/prebuilt/." "$AOSP/device/lenovo/achilles6_row_wifi/prebuilt/"
cd "$AOSP"
source build/envsetup.sh
lunch omni_achilles6_row_wifi-eng
make recoveryimage -j2
```

The source-only branch intentionally omits prebuilt binaries, kernels, fonts, test images, and key material. Restore only the listed build inputs from the approved private export. No build or device operation was performed while creating this branch.
