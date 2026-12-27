# TWRP Hellhound shared recovery source

This repository is a local branch split of the approved Pad Pro UI5 and Lenovo UI6 TWRP recovery exports. It retains the verified upstream-public recovery files and has no remote and no push, Soong build, flash, reboot, ADB, or device operation was performed.

## Branches

- `master`: shared TWRP recovery code and shared UI/lab-mode changes only. It contains no `device/padpro` or `device/lenovo` payload.
- `padpro`: `master` plus the Pad Pro device tree and Pad Pro-only recovery deltas.
- `lenovo`: `master` plus the Lenovo device tree and Lenovo-only recovery deltas.

The shared recovery checkpoint is TeamWin baseline `90e5d9559065cfa8b2b9a5dbb1c5cb7a88f034fa` plus the verified shared seed `fc4debc5e05643e777410afc65d543a44b1d1713`. Each device branch applies its approved final delta on top of that shared checkpoint.

## Publication and private-input policy

The 57 recovery files verified against TeamWin commit `90e5d9559065cfa8b2b9a5dbb1c5cb7a88f034fa` are retained on every branch: 51 paths byte-identical to approved export content and six baseline-only test fixtures restored from upstream. Only the three non-upstream device prebuilt paths listed in `LICENSE-REVIEW.md` remain private.

The approved cleaned exports remain the private source of those three device prebuilt inputs. `PRIVATE-INPUTS.md` gives their exact local locations. The upstream test fixtures, including `recovery.img` and `testkey_v*.pk8`, are retained as upstream-public content; no device private keys or device kernels are included.

## Repository layout

- `bootable/recovery/`: shared recovery source and device-branch recovery deltas.
- `device/padpro/padpro/`: present only on `padpro`.
- `device/lenovo/achilles6_row_wifi/`: present only on `lenovo`.
- `SHA256SUMS`: SHA-256 manifest for every tracked regular file except the manifest itself.

## Pad Pro build instructions

Required device source path: `device/padpro/padpro/` (`PRODUCT_DEVICE=padpro`, product `omni_padpro-eng`).

Use the existing AOSP 7.1 tree at `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/Recovery/build-twrp/twrp-7.1`. Verify the private partition layout at `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/AndroidBackup/PARTITION_LAYOUT.tsv`.

From this repository, checkout `padpro`, overlay it into that AOSP tree, and restore only the Pad Pro device prebuilt inputs from the approved Pad Pro export:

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

The `PATH` prerequisite is required by the recorded AOSP 7.1 Python-2 build tools. `make recovery` alone does not pack `recovery.img`; use `make recoveryimage`.

## Lenovo build instructions

Required device source path: `device/lenovo/achilles6_row_wifi/` (`PRODUCT_DEVICE=achilles6_row_wifi`, product `omni_achilles6_row_wifi-eng`).

Use the existing AOSP 7.1 tree at `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/Recovery/build-twrp/twrp-7.1`. Verify the private partition layout at `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/AndroidBackup/PARTITION_LAYOUT.tsv`.

From this repository, checkout `lenovo`, overlay it into that AOSP tree, and restore only the Lenovo device prebuilt inputs from the approved Lenovo export:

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

## Local verification

Run from the repository root on the branch being checked:

```sh
sha256sum -c SHA256SUMS
git status --short --branch
git diff --name-only master..padpro
git diff --name-only master..lenovo
```

The device diffs are expected to contain only that device's recovery deltas, device tree, and branch README. No Soong build is part of this repository verification.