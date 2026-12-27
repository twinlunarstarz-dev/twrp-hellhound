# Pad Pro TWRP recovery branch

Branch `padpro` is based on `master` and contains only Pad Pro device files and Pad Pro-only recovery deltas. The shared code remains on `master`.

## Required device paths

- Device tree: `device/padpro/padpro/`
- Product: `omni_padpro-eng`
- AOSP tree: `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/Recovery/build-twrp/twrp-7.1`
- Private layout: `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/AndroidBackup/PARTITION_LAYOUT.tsv`
- Approved private export: `/home/twinfinz/.hermes/workspace/repository-cleanup/padpro-recovery`

## Build steps

```sh
BRANCH=/home/twinfinz/.hermes/workspace/repository-cleanup/twrp-branches
AOSP=/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/Recovery/build-twrp/twrp-7.1
EXPORT=/home/twinfinz/.hermes/workspace/repository-cleanup/padpro-recovery
git -C "$BRANCH" checkout padpro
cp -a "$BRANCH/bootable/recovery/." "$AOSP/bootable/recovery/"
cp -a "$BRANCH/device/padpro/." "$AOSP/device/padpro/"
cp -a "$EXPORT/bootable/recovery/prebuilt/." "$AOSP/bootable/recovery/prebuilt/"
cp -a "$EXPORT/bootable/recovery/fb2png/libpng/lib/libpng.a" "$AOSP/bootable/recovery/fb2png/libpng/lib/"
cp -a "$EXPORT/bootable/recovery/gui/theme/common/fonts/." "$AOSP/bootable/recovery/gui/theme/common/fonts/"
cp -a "$EXPORT/bootable/recovery/gui/theme/extra-languages/fonts/." "$AOSP/bootable/recovery/gui/theme/extra-languages/fonts/"
cp -a "$EXPORT/device/padpro/padpro/prebuilt/." "$AOSP/device/padpro/padpro/prebuilt/"
cd "$AOSP"
export PATH=/usr/local/bin:$PATH
source build/envsetup.sh
lunch omni_padpro-eng
make recoveryimage -j2
```

The source-only branch intentionally omits prebuilt binaries, kernels, fonts, test images, and key material. Restore only the listed build inputs from the approved private export. No build or device operation was performed while creating this branch.
