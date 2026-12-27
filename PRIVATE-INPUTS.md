# Private build inputs

Only the three non-upstream device prebuilt files below are intentionally absent from the branch payload. They remain in the approved private exports.

## Pad Pro inputs

- `device/padpro/padpro/prebuilt/kernel`
- `device/padpro/padpro/prebuilt/bin/gsl-bridge`

## Lenovo inputs

- `device/lenovo/achilles6_row_wifi/prebuilt/x606f_zImage`

The approved exports are the source for these three device prebuilts only. Recovery prebuilts, static libpng, theme fonts, test data, and the six upstream test fixtures are retained in the branches after the upstream verification.

## External local build prerequisites

These files are not repository payload and are not part of the three-file exclusion set:

- `/mnt/seagate-2tb/General_Data/Documents/Android/MediaTek-MT6735/AndroidBackup/PARTITION_LAYOUT.tsv`
- `/mnt/seagate-2tb/General_Data/Documents/Android/Lenovo-M10FHD-MT6765/AndroidBackup/PARTITION_LAYOUT.tsv`
