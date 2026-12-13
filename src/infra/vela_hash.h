#pragma once
/**
 * \file infra/vela_hash.h
 * \brief 编译缓存用的哈希和校验, 头文件形式, 不依赖项目里任何别的东西。
 * 三个用途分开, 别混:
 * sha256   缓存键里的内容哈希 —— 内容相同就命中, 内容变一个字就失效。
 * 不能用 mtime: mtime 会骗人 (checkout / 拷贝 / touch 都会变,
 * 而内容没变)。64 位哈希够用但不值得为省这点代码去赌碰撞。
 * crc32    文件自校验 —— 识别截断和位翻转。这是"损坏检测", 不是"防篡改",
 * 所以用便宜的那个。
 * fnv1a64  短名字/调试输出里的稳定标识。
 * 全部是 inline: 这些函数只在 bc_cache.cpp 用, 但也方便写个独立小程序验算。
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace vhash {

/// ---------------- FNV-1a 64 ----------------

inline uint64_t fnv1a64(const void* data, size_t n, uint64_t seed = 0xcbf29ce484222325ull) {
  const unsigned char* p = static_cast<const unsigned char*>(data);
  uint64_t h = seed;
  for (size_t i = 0; i < n; ++i) {
    h ^= (uint64_t)p[i];
    h *= 0x100000001b3ull;
  }
  return h;
}

/// ---------------- CRC-32 (IEEE 802.3, 反射多项式 0xEDB88320) ----------------

namespace detail {

inline const uint32_t* crc_table() {
  static const uint32_t* tab = [] {
    static uint32_t t[256];
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      t[i] = c;
    }
    return t;
  }();
  return tab;
}

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

inline const uint32_t* sha_k() {
  static const uint32_t k[64] = {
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
      0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
  return k;
}

}  // namespace detail

inline uint32_t crc32(const void* data, size_t n, uint32_t crc = 0) {
  const uint32_t* tab = detail::crc_table();
  const unsigned char* p = static_cast<const unsigned char*>(data);
  uint32_t c = ~crc;
  for (size_t i = 0; i < n; ++i) c = tab[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
  return ~c;
}

/// ---------------- SHA-256 ----------------

class Sha256 {
 public:
  Sha256() { reset(); }

  void reset() {
    h_[0] = 0x6a09e667u; h_[1] = 0xbb67ae85u; h_[2] = 0x3c6ef372u; h_[3] = 0xa54ff53au;
    h_[4] = 0x510e527fu; h_[5] = 0x9b05688cu; h_[6] = 0x1f83d9abu; h_[7] = 0x5be0cd19u;
    total_ = 0;
    fill_ = 0;
  }

  void update(const void* data, size_t n) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    total_ += (uint64_t)n;
    while (n > 0) {
      size_t take = 64 - fill_;
      if (take > n) take = n;
      std::memcpy(buf_ + fill_, p, take);
      fill_ += take;
      p += take;
      n -= take;
      if (fill_ == 64) {
        block(buf_);
        fill_ = 0;
      }
    }
  }

  // 32 字节摘要。可以重复调 finish() 之后再 reset()。
  void finish(unsigned char out[32]) {
    const uint64_t bits = total_ * 8u;
    unsigned char pad = 0x80;
    update(&pad, 1);
    unsigned char zero = 0;
    while (fill_ != 56) update(&zero, 1);
    unsigned char len[8];
    for (int i = 0; i < 8; ++i) len[i] = (unsigned char)((bits >> (56 - 8 * i)) & 0xFFu);
    // 直接写块, 别再过 update (那会把长度算进 total_)
    std::memcpy(buf_ + 56, len, 8);
    block(buf_);
    fill_ = 0;
    for (int i = 0; i < 8; ++i) {
      out[4 * i + 0] = (unsigned char)((h_[i] >> 24) & 0xFFu);
      out[4 * i + 1] = (unsigned char)((h_[i] >> 16) & 0xFFu);
      out[4 * i + 2] = (unsigned char)((h_[i] >> 8) & 0xFFu);
      out[4 * i + 3] = (unsigned char)(h_[i] & 0xFFu);
    }
  }

 private:
  void block(const unsigned char* p) {
    const uint32_t* k = detail::sha_k();
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
      w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) |
             ((uint32_t)p[4 * i + 2] << 8) | (uint32_t)p[4 * i + 3];
    for (int i = 16; i < 64; ++i) {
      uint32_t s0 = detail::rotr(w[i - 15], 7) ^ detail::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = detail::rotr(w[i - 2], 17) ^ detail::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
    uint32_t e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
    for (int i = 0; i < 64; ++i) {
      uint32_t s1 = detail::rotr(e, 6) ^ detail::rotr(e, 11) ^ detail::rotr(e, 25);
      uint32_t ch = (e & f) ^ (~e & g);
      uint32_t t1 = hh + s1 + ch + k[i] + w[i];
      uint32_t s0 = detail::rotr(a, 2) ^ detail::rotr(a, 13) ^ detail::rotr(a, 22);
      uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      uint32_t t2 = s0 + maj;
      hh = g; g = f; f = e; e = d + t1;
      d = c; c = b; b = a; a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
    h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
  }

  uint32_t h_[8];
  uint64_t total_;
  unsigned char buf_[64];
  size_t fill_;
};

inline std::string to_hex(const unsigned char* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string out;
  out.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) {
    out.push_back(d[(p[i] >> 4) & 0xFu]);
    out.push_back(d[p[i] & 0xFu]);
  }
  return out;
}

inline void sha256_digest(const void* data, size_t n, unsigned char out[32]) {
  Sha256 s;
  s.update(data, n);
  s.finish(out);
}

inline std::string sha256_hex(const std::string& s) {
  unsigned char d[32];
  sha256_digest(s.data(), s.size(), d);
  return to_hex(d, 32);
}

}  // namespace vhash
