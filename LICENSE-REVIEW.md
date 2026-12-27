# License and redistribution review

Status: local upstream-public recovery restoration; external publication is not authorized by this repository.

Independent comparison against TeamWin commit `90e5d9559065cfa8b2b9a5dbb1c5cb7a88f034fa` verified that the 51 recovery paths previously excluded were present upstream without the erroneous `bootable/recovery/` prefix and byte-identical to at least one approved export. Six additional baseline-only test files are also upstream. All 57 are restored to `master`, `padpro`, and `lenovo`.

## Private device prebuilt paths

Only these non-upstream device prebuilt paths remain private and are intentionally absent from all three branches:

- `device/lenovo/achilles6_row_wifi/prebuilt/x606f_zImage`
- `device/padpro/padpro/prebuilt/bin/gsl-bridge`
- `device/padpro/padpro/prebuilt/kernel`

No recovery path is excluded by this review.

## Upstream-public recovery restoration

- The 51 restored paths match the approved Pad Pro export and upstream blob for blob, including executable modes.
- The six additional fixtures are `bootable/recovery/tests/testdata/recovery.img` and `bootable/recovery/tests/testdata/testkey_v1.pk8` through `testkey_v5.pk8`; `testkey_v3.pk8` and `testkey_v4.pk8` remain symlinks to their upstream targets.
- The six fixtures are retained from the verified upstream baseline because the cleaned exports do not contain them.
- Upstream TWRP source and its `NOTICE` are retained.
- PNG UI assets are retained as source artwork. `bootable/recovery/HELLHOUND_ASSETS.md` and `gui/theme/common/images/hellhound-manifest.json` record user-supplied and original-project provenance; they do not claim CC0 for the supplied references.
- Text scripts, makefiles, XML, and source files are retained.
- The upstream test fixtures are upstream-public content, not device private keys or device recovery images. The three device prebuilts are the only private payload exclusions.
- The approved cleaned exports remain unchanged and are the private source for the three device prebuilt inputs. `PRIVATE-INPUTS.md` gives their exact local locations.
- No push has been performed. External publication remains a separate owner approval gate.
