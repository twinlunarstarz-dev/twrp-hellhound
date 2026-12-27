/*
 * sha256.cpp - FIPS 180-4 SHA-256 streaming implementation.
 * Verified against standard test vectors ("", "abc") in host unit tests.
 */
#include "sha256.hpp"

#include <cstdio>
#include <cstring>

namespace lab {

static const unsigned int K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
    0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
    0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
    0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline unsigned int RoTr32(unsigned int x, unsigned int n) {
    return (x >> n) | (x << (32 - n));
}

Sha256::Sha256() {
    m_buf_len = 0;
    m_bits = 0;
    m_state[0] = 0x6a09e667u; m_state[1] = 0xbb67ae85u;
    m_state[2] = 0x3c6ef372u; m_state[3] = 0xa54ff53au;
    m_state[4] = 0x510e527fu; m_state[5] = 0x9b05688cu;
    m_state[6] = 0x1f83d9abu; m_state[7] = 0x5be0cd19u;
}

void Sha256::Transform(const unsigned char block[64]) {
    unsigned int w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((unsigned int)block[i * 4] << 24) | ((unsigned int)block[i * 4 + 1] << 16) |
               ((unsigned int)block[i * 4 + 2] << 8) | ((unsigned int)block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; i++) {
        unsigned int s0 = RoTr32(w[i - 15], 7) ^ RoTr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        unsigned int s1 = RoTr32(w[i - 2], 17) ^ RoTr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    unsigned int a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];
    unsigned int e = m_state[4], f = m_state[5], g = m_state[6], h = m_state[7];
    for (int i = 0; i < 64; i++) {
        unsigned int s1 = RoTr32(e, 6) ^ RoTr32(e, 11) ^ RoTr32(e, 25);
        unsigned int ch = (e & f) ^ ((~e) & g);
        unsigned int t1 = h + s1 + ch + K[i] + w[i];
        unsigned int s0 = RoTr32(a, 2) ^ RoTr32(a, 13) ^ RoTr32(a, 22);
        unsigned int maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned int t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    m_state[0] += a; m_state[1] += b; m_state[2] += c; m_state[3] += d;
    m_state[4] += e; m_state[5] += f; m_state[6] += g; m_state[7] += h;
}

void Sha256::Update(const void* data, size_t len) {
    const unsigned char* p = (const unsigned char*)data;
    m_bits += (uint64_t)len * 8;
    while (len > 0) {
        size_t take = 64 - m_buf_len;
        if (take > len) take = len;
        memcpy(m_buf + m_buf_len, p, take);
        m_buf_len += take;
        p += take;
        len -= take;
        if (m_buf_len == 64) {
            Transform(m_buf);
            m_buf_len = 0;
        }
    }
}

void Sha256::Final(unsigned char digest[32]) {
    uint64_t total_bits = m_bits;
    m_buf[m_buf_len++] = 0x80;
    if (m_buf_len > 56) {
        memset(m_buf + m_buf_len, 0, 64 - m_buf_len);
        Transform(m_buf);
        m_buf_len = 0;
    }
    memset(m_buf + m_buf_len, 0, 56 - m_buf_len);
    for (int i = 0; i < 8; i++) {
        m_buf[56 + i] = (unsigned char)(total_bits >> (56 - 8 * i));
    }
    Transform(m_buf);
    for (int i = 0; i < 8; i++) {
        digest[i * 4] = (unsigned char)(m_state[i] >> 24);
        digest[i * 4 + 1] = (unsigned char)(m_state[i] >> 16);
        digest[i * 4 + 2] = (unsigned char)(m_state[i] >> 8);
        digest[i * 4 + 3] = (unsigned char)m_state[i];
    }
    m_buf_len = 0;
    m_bits = 0;
}

std::string Sha256::HexDigestString(const unsigned char digest[32]) {
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (int i = 0; i < 32; i++) {
        out.push_back(hex[digest[i] >> 4]);
        out.push_back(hex[digest[i] & 0xf]);
    }
    return out;
}

bool Sha256::HexFileSha256(const std::string& path, std::string& hex_out, std::string& err) {
    FILE* fp = fopen(path.c_str(), "rb");
    if (fp == NULL) {
        err = "open failed: " + path;
        return false;
    }
    Sha256 ctx;
    static unsigned char buf[65536];
    size_t n;
    bool read_err = false;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        ctx.Update(buf, n);
        if (ferror(fp)) { read_err = true; break; }
    }
    if (fclose(fp) != 0 || read_err) {
        err = "read failed: " + path;
        return false;
    }
    unsigned char digest[32];
    ctx.Final(digest);
    hex_out = HexDigestString(digest);
    return true;
}

bool HexIsSha256(const std::string& s) {
    if (s.size() != 64) return false;
    for (size_t i = 0; i < 64; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

}  // namespace lab
