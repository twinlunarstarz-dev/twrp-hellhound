#include "sparse_convert.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "validate_img.hpp"

namespace lab {

static unsigned int RdLE32b(const unsigned char* d) {
    return ((unsigned int)d[3] << 24) | ((unsigned int)d[2] << 16) |
           ((unsigned int)d[1] << 8) | (unsigned int)d[0];
}

static unsigned int RdLE16b(const unsigned char* d) {
    return (unsigned int)d[1] << 8 | (unsigned int)d[0];
}

bool ImgIsSparse(const unsigned char* d, size_t n) {
    return n >= 4 && d[0] == 0x3a && d[1] == 0xff && d[2] == 0x26 && d[3] == 0xed;
}

static bool ReadAt(int fd, void* buf, size_t len, unsigned long long off, std::string& err) {
    if (off > (unsigned long long)INT64_MAX || len > (size_t)(INT64_MAX - (long long)off)) {
        err = "sparse input offset overflow";
        return false;
    }
    size_t done = 0;
    while (done < len) {
        ssize_t got = pread(fd, static_cast<unsigned char*>(buf) + done, len - done,
                            (off_t)(off + done));
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) {
            err = "sparse input truncated or unreadable";
            return false;
        }
        done += (size_t)got;
    }
    return true;
}

static bool WriteAt(int fd, const unsigned char* buf, size_t len, unsigned long long off,
                    std::string& err) {
    if (off > (unsigned long long)INT64_MAX || len > (size_t)(INT64_MAX - (long long)off)) {
        err = "sparse output offset overflow";
        return false;
    }
    size_t done = 0;
    while (done < len) {
        ssize_t put = pwrite(fd, buf + done, len - done, (off_t)(off + done));
        if (put < 0 && errno == EINTR) continue;
        if (put <= 0) {
            err = "sparse destination write failed";
            return false;
        }
        done += (size_t)put;
    }
    return true;
}

bool SparseToRawFile(const std::string& src_path, const std::string& dst_path, std::string& err) {
    err.clear();
    int sfd = open(src_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (sfd < 0) {
        err = "sparse source open failed";
        return false;
    }
    unsigned char hdr[28];
    if (!ReadAt(sfd, hdr, sizeof(hdr), 0, err)) {
        close(sfd);
        return false;
    }
    if (RdLE32b(hdr) != 0xed26ff3au) {
        err = "sparse magic mismatch";
        close(sfd);
        return false;
    }
    unsigned int major_v = RdLE16b(hdr + 4);
    unsigned int file_hdr_sz = RdLE16b(hdr + 8);
    unsigned int chunk_hdr_sz = RdLE16b(hdr + 10);
    unsigned int blk_sz = RdLE32b(hdr + 12);
    unsigned int total_blks = RdLE32b(hdr + 16);
    unsigned int total_chunks = RdLE32b(hdr + 20);
    unsigned int image_checksum = RdLE32b(hdr + 24);
    if (major_v != 1) {
        err = "sparse major version unsupported (v1 accepts 1 only)";
        close(sfd);
        return false;
    }
    if (file_hdr_sz < 28 || chunk_hdr_sz < 12) {
        err = "sparse header sizes below minimum";
        close(sfd);
        return false;
    }
    if (blk_sz == 0 || blk_sz % 4 != 0) {
        err = "sparse block size out of bounds";
        close(sfd);
        return false;
    }
    unsigned long long total_out = (unsigned long long)total_blks * blk_sz;
    if (total_out > (unsigned long long)INT64_MAX) {
        err = "sparse total output overflow";
        close(sfd);
        return false;
    }

    std::string tmp = dst_path + ".tmpXXXXXX";
    std::vector<char> tmpname(tmp.begin(), tmp.end());
    tmpname.push_back('\0');
    int dfd = mkstemp(tmpname.data());
    if (dfd < 0) {
        err = "sparse destination open failed";
        close(sfd);
        return false;
    }
    tmp = tmpname.data();
    fcntl(dfd, F_SETFD, FD_CLOEXEC);

    bool ok = true;
    unsigned int crc = 0;
    unsigned long long in_pos = file_hdr_sz;
    unsigned long long out_pos = 0;
    unsigned int cur_blocks = 0;
    std::vector<unsigned char> buffer(65536);
    std::vector<unsigned char> zeros(65536, 0);

    for (unsigned int ci = 0; ci < total_chunks && ok; ++ci) {
        unsigned char chdr[12];
        if (!ReadAt(sfd, chdr, sizeof(chdr), in_pos, err)) {
            ok = false;
            break;
        }
        unsigned int ctype = RdLE16b(chdr);
        unsigned int blocks = RdLE32b(chdr + 4);
        unsigned int total_sz = RdLE32b(chdr + 8);
        if (total_sz < chunk_hdr_sz) {
            err = "sparse chunk size below header size";
            ok = false;
            break;
        }
        unsigned long long data_sz = (unsigned long long)total_sz - chunk_hdr_sz;
        unsigned long long data_pos = in_pos + chunk_hdr_sz;
        if (data_pos < in_pos || data_pos + data_sz < data_pos) {
            err = "sparse chunk offset overflow";
            ok = false;
            break;
        }
        unsigned long long next_pos = data_pos + data_sz;
        unsigned long long chunk_bytes = (unsigned long long)blocks * blk_sz;
        if (chunk_bytes / blk_sz != blocks || out_pos + chunk_bytes < out_pos ||
            out_pos + chunk_bytes > total_out || cur_blocks + blocks < cur_blocks ||
            cur_blocks + blocks > total_blks) {
            err = "sparse chunk exceeds declared total";
            ok = false;
            break;
        }

        if (ctype == 0xcac1u) {
            if (data_sz != chunk_bytes) {
                err = "sparse raw chunk size mismatch";
                ok = false;
                break;
            }
            unsigned long long done = 0;
            while (done < chunk_bytes) {
                size_t want = (size_t)(chunk_bytes - done);
                if (want > buffer.size()) want = buffer.size();
                if (!ReadAt(sfd, buffer.data(), want, data_pos + done, err) ||
                    !WriteAt(dfd, buffer.data(), want, out_pos + done, err)) {
                    ok = false;
                    break;
                }
                crc = Crc32IEEE(buffer.data(), want, crc);
                done += want;
            }
            if (!ok) break;
        } else if (ctype == 0xcac2u) {
            if (data_sz != 4) {
                err = "sparse fill chunk size mismatch";
                ok = false;
                break;
            }
            unsigned char pattern[4];
            if (!ReadAt(sfd, pattern, 4, data_pos, err)) {
                ok = false;
                break;
            }
            for (size_t i = 0; i < buffer.size(); i += 4) {
                memcpy(buffer.data() + i, pattern, 4);
            }
            unsigned long long done = 0;
            while (done < chunk_bytes) {
                size_t want = (size_t)(chunk_bytes - done);
                if (want > buffer.size()) want = buffer.size();
                if (!WriteAt(dfd, buffer.data(), want, out_pos + done, err)) {
                    ok = false;
                    break;
                }
                crc = Crc32IEEE(buffer.data(), want, crc);
                done += want;
            }
            if (!ok) break;
        } else if (ctype == 0xcac3u) {
            if (data_sz != 0) {
                err = "sparse dont-care chunk has payload";
                ok = false;
                break;
            }
            unsigned long long done = 0;
            while (done < chunk_bytes) {
                size_t want = (size_t)(chunk_bytes - done);
                if (want > zeros.size()) want = zeros.size();
                crc = Crc32IEEE(zeros.data(), want, crc);
                done += want;
            }
        } else if (ctype == 0xcac4u) {
            if (data_sz != 4) {
                err = "sparse crc chunk size mismatch";
                ok = false;
                break;
            }
            unsigned char expected[4];
            if (!ReadAt(sfd, expected, 4, data_pos, err)) {
                ok = false;
                break;
            }
            if (RdLE32b(expected) != crc) {
                err = "sparse chunk CRC32 mismatch";
                ok = false;
                break;
            }
            in_pos = next_pos;
            continue;
        } else {
            err = "unknown sparse chunk type refused";
            ok = false;
            break;
        }
        in_pos = next_pos;
        out_pos += chunk_bytes;
        cur_blocks += blocks;
    }

    if (ok && (cur_blocks != total_blks || out_pos != total_out)) {
        err = "sparse output length mismatch vs declared total";
        ok = false;
    }
    if (ok && image_checksum != 0 && crc != image_checksum) {
        err = "sparse CRC32 mismatch vs image_checksum";
        ok = false;
    }
    if (ok) {
        unsigned char probe[1];
        ssize_t extra = pread(sfd, probe, 1, (off_t)in_pos);
        if (extra > 0) {
            err = "trailing data after last sparse chunk refused";
            ok = false;
        } else if (extra < 0 && errno != EINTR) {
            err = "sparse input trailing check failed";
            ok = false;
        }
    }
    if (ok && ftruncate(dfd, (off_t)total_out) != 0) {
        err = "sparse destination resize failed";
        ok = false;
    }
    if (ok && fsync(dfd) != 0) {
        err = "sparse destination sync failed";
        ok = false;
    }
    close(sfd);
    if (close(dfd) != 0 && ok) {
        err = "sparse destination close failed";
        ok = false;
    }
    if (ok && rename(tmp.c_str(), dst_path.c_str()) != 0) {
        err = "sparse destination rename failed";
        ok = false;
    }
    if (!ok) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

}
