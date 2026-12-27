# Pad Pro TWRP recovery branch

Branch `padpro` is based on `master` and contains only Pad Pro device files and Pad Pro-only recovery deltas. The shared code, including all 57 verified upstream-public recovery files, remains on `master`.

## Required device paths

- Device tree: `device/padpro/padpro/`
- Product: `omni_padpro-eng`
- AOSP tree: `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/Recovery/build-twrp/twrp-7.1`
- Private layout: `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/AndroidBackup/PARTITION_LAYOUT.tsv`
- Approved private export: `/home/twinfinz/.hermes/workspace/repository-cleanup/padpro-recovery`
- Private prebuilts restored only from export: `device/padpro/padpro/prebuilt/kernel` and `device/padpro/padpro/prebuilt/bin/gsl-bridge`

## Build steps

The branch already contains the upstream-public recovery files. Restore only the device-specific private prebuilts from the approved export:

```sh
BRANCH=/home/twinfinz/.hermes/workspace/repository-cleanup/twrp-branches
AOSP=/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/Recovery/build-twrp/twrp-7.1
EXPORT=/home/twinfinz/.hermes/workspace/repository-cleanup/padpro-recovery
git -C "$BRANCH" checkout padpro
cp -a "$BRANCH/bootable/recovery/." "$AOSP/bootable/recovery/"
cp -a "$BRANCH/device/padpro/." "$AOSP/device/padpro/"
cp -a "$EXPORT/device/padpro/padpro/prebuilt/." "$AOSP/device/padpro/padpro/prebuilt/"
cd "$AOSP"
export PATH=/usr/local/bin:$PATH
source build/envsetup.sh
lunch omni_padpro-eng
make recoveryimage -j2
```

The 57 verified upstream-public recovery files are retained on this branch. Only the Pad Pro device prebuilt inputs listed above are restored from the approved private export. No build or device operation was performed while creating this branch.