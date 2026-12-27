/*
 * sha256.hpp - streaming SHA-256 (FIPS 180-4) for staging hash gates,
 * chunk readback verification and journal sha256s arrays. Self-contained so
 * it compiles identically on-device (bionic) and in host unit tests.
 */
#ifndef _LAB_MODE_SHA256_HPP
#define _LAB_MODE_SHA256_HPP

#include <cstddef>
#include <cstdint>
#include <string>

namespace lab {

class Sha256 {
public:
    Sha256();
    void Update(const void* data, size_t len);
    void Final(unsigned char digest[32]);
    static std::string HexDigestString(const unsigned char digest[32]);
    static bool HexFileSha256(const std::string& path, std::string& hex_out, std::string& err);
private:
    void Transform(const unsigned char block[64]);
    unsigned char m_buf[64];
    size_t m_buf_len;
    uint64_t m_bits;
    unsigned int m_state[8];
};

bool HexIsSha256(const std::string& s);

}  // namespace lab

#endif  // _LAB_MODE_SHA256_HPP
