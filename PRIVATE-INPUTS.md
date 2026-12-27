# Private build inputs

These files are intentionally absent from the source-only branches. They remain in the approved private exports or existing local build trees.

## Shared recovery inputs

- Recovery prebuilt directory: `bootable/recovery/prebuilt/` in each approved recovery export.
- Static libpng: `bootable/recovery/fb2png/libpng/lib/libpng.a` in each approved recovery export.
- Theme fonts: `bootable/recovery/gui/theme/common/fonts/` and `bootable/recovery/gui/theme/extra-languages/fonts/` in each approved recovery export.

## Pad Pro inputs

- `device/padpro/padpro/prebuilt/kernel`
- `device/padpro/padpro/prebuilt/bin/gsl-bridge`
- `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/AndroidBackup/PARTITION_LAYOUT.tsv`

## Lenovo inputs

- `device/lenovo/achilles6_row_wifi/prebuilt/x606f_zImage`
- `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/AndroidBackup/PARTITION_LAYOUT.tsv`

The test-data directory and `pigz/pigz.pdf` are also excluded. They are not required by the documented `recoveryimage` recipes and must not be published without a separate license decision.
