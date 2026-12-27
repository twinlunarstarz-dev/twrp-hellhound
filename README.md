# Lenovo M10 FHD TWRP recovery branch

Branch `lenovo` is based on `master` and contains only Lenovo device files and Lenovo-only recovery deltas. The shared code, including all 57 verified upstream-public recovery files, remains on `master`.

## Required device paths

- Device tree: `device/lenovo/achilles6_row_wifi/`
- Product: `omni_achilles6_row_wifi-eng`
- AOSP tree: `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/Recovery/build-twrp/twrp-7.1`
- Private layout: `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/AndroidBackup/PARTITION_LAYOUT.tsv`
- Approved private export: `/home/twinfinz/.hermes/workspace/repository-cleanup/lenovo-recovery`
- Private prebuilt restored only from export: `device/lenovo/achilles6_row_wifi/prebuilt/x606f_zImage`

## Build steps

The branch already contains the upstream-public recovery files. Restore only the device-specific private prebuilt from the approved export:

```sh
BRANCH=/home/twinfinz/.hermes/workspace/repository-cleanup/twrp-branches
AOSP=/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/Recovery/build-twrp/twrp-7.1
EXPORT=/home/twinfinz/.hermes/workspace/repository-cleanup/lenovo-recovery
git -C "$BRANCH" checkout lenovo
cp -a "$BRANCH/bootable/recovery/." "$AOSP/bootable/recovery/"
cp -a "$BRANCH/device/lenovo/." "$AOSP/device/lenovo/"
cp -a "$EXPORT/device/lenovo/achilles6_row_wifi/prebuilt/." "$AOSP/device/lenovo/achilles6_row_wifi/prebuilt/"
cd "$AOSP"
source build/envsetup.sh
lunch omni_achilles6_row_wifi-eng
make recoveryimage -j2
```

The 57 verified upstream-public recovery files are retained on this branch. Only the Lenovo device prebuilt input listed above is restored from the approved private export. No build or device operation was performed while creating this branch.