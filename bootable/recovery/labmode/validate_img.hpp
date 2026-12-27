/*
 * validate_img.hpp - structural image validators (spec section 4.2). This is
 * the layer that would have caught the testkit-v1/v2 packaging bug class
 * BEFORE any flash: boot-image geometry against the frozen BoardConfig
 * anchors (base 0x40000000, kernel off 0x8000, ramdisk off 0x04000000,
 * second off 0xf00000, tags off 0xe00000, page size 2048 - spec G16 /
 * BoardConfig.mk:34-40), appended-DTB presence with sane totalsize (G22),
 * sparse detection/conversion (magic 0xed26ff3a per
 * system/core/libsparse/sparse_format.h:35), extent fit gate (section 4.2.5)
 * and the ARM-static ELF gate for bin-class payloads (ELF32 e_machine 0x28;
 * dynamic PT_INTERP refused - ramdisk has no linker path contract).
 * Pure byte logic: identical code path on-device and in host unit tests.
 */
#ifndef _LAB_MODE_VALIDATE_IMG_HPP
#define _LAB_MODE_VALIDATE_IMG_HPP

#include <cstddef>
#include <string>

namespace lab {

/* Android boot_img_hdr v0 field offsets (big-endian u32 unless noted). */
enum {
    kBootMagicOff = 0,        /* "ANDROID!" 8 bytes */
    kBootKernelSizeOff = 8,
    kBootKernelAddrOff = 12,
    kBootRamdiskSizeOff = 16,
    kBootRamdiskAddrOff = 20,
    kBootSecondSizeOff = 24,
    kBootSecondAddrOff = 28,
    kBootTagsAddrOff = 32,
    kBootPageSizeOff = 36,
    kBootHeaderMinLen = 40,
};

/* Frozen BoardConfig anchor values (spec section 4.2.1, G16). */
enum {
    kBootBaseAddr = 0x40000000u,
    kBootKernelOff = 0x8000u,
    kBootRamdiskOff = 0x04000000u,
    kBootSecondOff = 0x00f00000u,
    kBootTagsOff = 0x00e00000u,
    kBootPageSize = 2048u,
};

bool ValidateBootGeometryBytes(const unsigned char* d, size_t n, long long part_size,
                               std::string& err);
bool FindAppendedDtb(const unsigned char* d, size_t n, size_t& dtb_off_out,
                     long long& totalsize_out, std::string& err);
bool CheckExtentFit(long long extent_len, long long part_size, std::string& err);
bool ElfIsArmStaticBytes(const unsigned char* d, size_t n, std::string& err);
unsigned int Crc32IEEE(const unsigned char* d, size_t n, unsigned int crc);

}  // namespace lab

#endif  // _LAB_MODE_VALIDATE_IMG_HPP
