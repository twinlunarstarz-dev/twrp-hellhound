/*
 * validate_img.cpp - implementation of the structural validators. Geometry
 * anchors are the frozen values of spec section 4.2.1 (BoardConfig.mk:34-40
 * lineage: base 0x40000000, kernel off 0x8000, ramdisk off 0x04000000,
 * second off 0xf00000, tags off 0xe00000, page size 2048). Field layout
 * follows android boot_img_hdr v0 (mkbootimg convention). Pure byte-level
 * logic so host unit tests exercise the identical code path. Sparse-format
 * handling lives in sparse_convert.cpp against the live tree's
 * system/core/libsparse/sparse_format.h structs.
 */
#include "validate_img.hpp"

#include <cstring>

namespace lab {

static unsigned int RdBE32(const unsigned char* d) {
    return ((unsigned int)d[0] << 24) | ((unsigned int)d[1] << 16) |
           ((unsigned int)d[2] << 8) | (unsigned int)d[3];
}

static unsigned short RdLE16(const unsigned char* d) {
    return (unsigned short)(((unsigned int)d[1] << 8) | (unsigned int)d[0]);
}

static unsigned int RdLE32(const unsigned char* d) {
    return ((unsigned int)d[3] << 24) | ((unsigned int)d[2] << 16) |
           ((unsigned int)d[1] << 8) | (unsigned int)d[0];
}

unsigned int Crc32IEEE(const unsigned char* d, size_t n, unsigned int crc) {
    static unsigned int table[256];
    static bool table_ready = false;
    if (!table_ready) {
        for (unsigned int i = 0; i < 256; i++) {
            unsigned int c = i;
            for (int k = 0; k < 8; k++) {
                c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        table_ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc = table[(crc ^ d[i]) & 0xff] ^ (crc >> 8);
    }
    return ~crc;
}

bool ValidateBootGeometryBytes(const unsigned char* d, size_t n, long long part_size,
                               std::string& err) {
    if (n < kBootHeaderMinLen) {
        err = "image smaller than boot header minimum";
        return false;
    }
    if (memcmp(d + kBootMagicOff, "ANDROID!", 8) != 0) {
        err = "missing ANDROID! magic";
        return false;
    }
    unsigned int page_size = RdBE32(d + kBootPageSizeOff);
    if (page_size != kBootPageSize) {
        err = "page_size not 2048 (BoardConfig anchor)";
        return false;
    }
    unsigned long long kernel_addr = RdBE32(d + kBootKernelAddrOff);
    unsigned long long ramdisk_addr = RdBE32(d + kBootRamdiskAddrOff);
    unsigned long long second_addr = RdBE32(d + kBootSecondAddrOff);
    unsigned long long tags_addr = RdBE32(d + kBootTagsAddrOff);
    if (kernel_addr < kBootBaseAddr || kernel_addr - kBootBaseAddr != kBootKernelOff) {
        err = "kernel_addr inconsistent with kernel_offset 0x8000 / base 0x40000000";
        return false;
    }
    if (ramdisk_addr < kBootBaseAddr || ramdisk_addr - kBootBaseAddr != kBootRamdiskOff) {
        err = "ramdisk_addr inconsistent with ramdisk_offset 0x04000000";
        return false;
    }
    if (second_addr < kBootBaseAddr || second_addr - kBootBaseAddr != kBootSecondOff) {
        err = "second_addr inconsistent with second_offset 0xf00000";
        return false;
    }
    if (tags_addr < kBootBaseAddr || tags_addr - kBootBaseAddr != kBootTagsOff) {
        err = "tags_addr inconsistent with tags_offset 0xe00000";
        return false;
    }
    unsigned long long kernel_size = RdBE32(d + kBootKernelSizeOff);
    unsigned long long ramdisk_size = RdBE32(d + kBootRamdiskSizeOff);
    unsigned long long second_size = RdBE32(d + kBootSecondSizeOff);
    if (kernel_size == 0 || ramdisk_size == 0) {
        err = "empty kernel or ramdisk blob (sizes not sane)";
        return false;
    }
    unsigned long long span = kernel_size + ramdisk_size + second_size;
    if ((long long)span > part_size) {
        err = "declared blob span exceeds partition size";
        return false;
    }
    return true;
}

bool FindAppendedDtb(const unsigned char* d, size_t n, size_t& dtb_off_out,
                     long long& totalsize_out, std::string& err) {
    /* FDT magic 0xd00dfeed big-endian; sanity gate: totalsize plausible,
     * fully contained, 4-byte multiple, version field 16 or 17 (current dtc
     * outputs). The scan covers the whole staged image deliberately: the
     * file-space kernel offset depends on builder padding and this gate only
     * needs to prove a plausible appended DTB exists somewhere in the blob
     * region (G22 class rejection otherwise). */
    if (n < 64) {
        err = "image too small to contain appended DTB";
        return false;
    }
    for (size_t i = 0; i + 40 <= n; i += 4) {
        if (RdBE32(d + i) != 0xd00dfeedu) continue;
        unsigned long long ts = RdBE32(d + i + 4);
        unsigned int version = RdBE32(d + i + 8);
        if (ts < 256 || ts > (unsigned long long)n || (ts % 4) != 0) continue;
        if (i + (size_t)ts > n) continue;
        if (version != 16 && version != 17) continue;
        dtb_off_out = i;
        totalsize_out = (long long)ts;
        return true;
    }
    err = "no plausible appended DTB found (FDT magic/totalsize/version gate)";
    return false;
}

bool CheckExtentFit(long long extent_len, long long part_size, std::string& err) {
    if (extent_len <= 0) {
        err = "extent length must be positive";
        return false;
    }
    if (extent_len > part_size) {
        err = "staged extent exceeds target partition size";
        return false;
    }
    return true;
}

bool ElfIsArmStaticBytes(const unsigned char* d, size_t n, std::string& err) {
    if (n < 52) {
        err = "file smaller than ELF32 header minimum";
        return false;
    }
    if (!(d[0] == 0x7f && d[1] == 'E' && d[2] == 'L' && d[3] == 'F')) {
        err = "not an ELF file";
        return false;
    }
    if (d[4] != 1) {
        err = "not ELF32 (armeabi-v7a lineage requires 32-bit)";
        return false;
    }
    unsigned short e_type = RdLE16(d + 16);
    unsigned short e_machine = RdLE16(d + 18);
    if (e_machine != 0x28) {
        err = "e_machine not EM_ARM (0x28)";
        return false;
    }
    if (e_type != 2) {
        err = "only static ET_EXEC binaries accepted";
        return false;
    }
    unsigned int e_phoff = RdLE32(d + 28);
    unsigned short e_phentsize = RdLE16(d + 42);
    unsigned short e_phnum = RdLE16(d + 44);
    if (e_phnum > 0) {
        if (e_phentsize != 32) {
            err = "unexpected program header size";
            return false;
        }
        unsigned long long ph_span = (unsigned long long)e_phnum * 32;
        if ((unsigned long long)e_phoff + ph_span > n) {
            err = "program headers exceed file bounds";
            return false;
        }
        for (unsigned short i = 0; i < e_phnum; i++) {
            const unsigned char* ph = d + e_phoff + (size_t)i * 32;
            unsigned int p_type = RdLE32(ph);
            if (p_type == 3) { /* PT_INTERP: dynamic linking unsupported in ramdisk */
                err = "dynamic binary (PT_INTERP present) refused - ramdisk has no linker contract";
                return false;
            }
        }
    }
    return true;
}

}  // namespace lab
