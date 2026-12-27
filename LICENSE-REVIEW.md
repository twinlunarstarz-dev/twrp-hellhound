# License and redistribution review

Status: source-only local preparation; external publication is not authorized by this repository.

The project notes do not record redistribution approval for the excluded prebuilt executables, libraries, kernels, APKs, test images, fonts, PDF, or key material. The source-only fallback therefore excludes every path below. No recovery image, boot image, private `.pk8` file, or device prebuilt kernel is included.

## Excluded paths

- `bootable/recovery/fb2png/libpng/lib/libpng.a`
- `bootable/recovery/gui/theme/common/fonts/DroidSansMono.ttf`
- `bootable/recovery/gui/theme/common/fonts/RobotoCondensed-Regular.ttf`
- `bootable/recovery/gui/theme/extra-languages/fonts/DroidSansFallback.ttf`
- `bootable/recovery/gui/theme/extra-languages/fonts/NotoSansCJKjp-Regular.ttf`
- `bootable/recovery/pigz/pigz.pdf`
- `bootable/recovery/prebuilt/HTCDumlock.apk`
- `bootable/recovery/prebuilt/dump_imagesys`
- `bootable/recovery/prebuilt/flash_imagesys`
- `bootable/recovery/prebuilt/htcdumlock`
- `bootable/recovery/prebuilt/htcdumlocksys`
- `bootable/recovery/prebuilt/libbmlutils.so`
- `bootable/recovery/prebuilt/libflashutils.so`
- `bootable/recovery/prebuilt/libmmcutils.so`
- `bootable/recovery/prebuilt/libmtdutils.so`
- `bootable/recovery/prebuilt/me.twrp.twrpapp.apk`
- `bootable/recovery/prebuilt/parted`
- `bootable/recovery/prebuilt/sgdisk_static`
- `bootable/recovery/prebuilt/teamwin`
- `bootable/recovery/prebuilt/vdc_pie-arm`
- `bootable/recovery/prebuilt/vdc_pie-arm64`
- `bootable/recovery/tests/testdata/bonus.file`
- `bootable/recovery/tests/testdata/boot.img`
- `bootable/recovery/tests/testdata/deflate_src.zip`
- `bootable/recovery/tests/testdata/deflate_tgt.zip`
- `bootable/recovery/tests/testdata/fake-eocd.zip`
- `bootable/recovery/tests/testdata/jarsigned.zip`
- `bootable/recovery/tests/testdata/new.file`
- `bootable/recovery/tests/testdata/old.file`
- `bootable/recovery/tests/testdata/otasigned_v1.zip`
- `bootable/recovery/tests/testdata/otasigned_v2.zip`
- `bootable/recovery/tests/testdata/otasigned_v3.zip`
- `bootable/recovery/tests/testdata/otasigned_v4.zip`
- `bootable/recovery/tests/testdata/otasigned_v5.zip`
- `bootable/recovery/tests/testdata/patch.bsdiff`
- `bootable/recovery/tests/testdata/random.zip`
- `bootable/recovery/tests/testdata/recovery-from-boot-with-bonus.p`
- `bootable/recovery/tests/testdata/recovery-from-boot.p`
- `bootable/recovery/tests/testdata/testkey_v1.txt`
- `bootable/recovery/tests/testdata/testkey_v1.x509.pem`
- `bootable/recovery/tests/testdata/testkey_v2.txt`
- `bootable/recovery/tests/testdata/testkey_v2.x509.pem`
- `bootable/recovery/tests/testdata/testkey_v3.txt`
- `bootable/recovery/tests/testdata/testkey_v3.x509.pem`
- `bootable/recovery/tests/testdata/testkey_v4.txt`
- `bootable/recovery/tests/testdata/testkey_v4.x509.pem`
- `bootable/recovery/tests/testdata/testkey_v5.txt`
- `bootable/recovery/tests/testdata/testkey_v5.x509.pem`
- `bootable/recovery/tests/testdata/unsigned.zip`
- `bootable/recovery/tests/testdata/ziptest_dummy-update.zip`
- `bootable/recovery/tests/testdata/ziptest_valid.zip`
- `device/lenovo/achilles6_row_wifi/prebuilt/x606f_zImage`
- `device/padpro/padpro/prebuilt/bin/gsl-bridge`
- `device/padpro/padpro/prebuilt/kernel`

## Retained material and review notes

- Upstream TWRP source and its `NOTICE` are retained.
- PNG UI assets are retained as source artwork. `bootable/recovery/HELLHOUND_ASSETS.md` and `gui/theme/common/images/hellhound-manifest.json` record user-supplied and original-project provenance; they do not claim CC0 for the supplied references.
- Text scripts, makefiles, XML, and source files are retained.
- The export secret scan found no private-key PEM, token, or private-host-path content hits. The new documentation intentionally names local input paths; payload files are scanned separately.
- Before any public push, the owner must approve redistribution of any retained asset and must approve the private-input restoration policy separately. No push has been performed.
