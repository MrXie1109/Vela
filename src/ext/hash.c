/* hash.* — sha256 / md5 / crc32, moved out of builtins.cpp.
 *
 * The algorithms are the same standard ones the interpreter used; what changed is
 * the container. The C++ version returned std::vector<uint8_t>; here the digest
 * lands in a fixed array, which is what a C caller wants anyway.
 *
 * sha256_file reads the file itself. It used to run on the IO thread pool
 * (mk_pending + io_parallel) so a big file would not stall the scheduler; an
 * external call is synchronous, so it does stall now. That is a performance
 * difference, not a semantic one — the result is the same.
 */

#pragma GCC diagnostic ignored "-Wunused-parameter"

#include "vela.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* VELA_DEFINE_API() 只能有一个文件写 —— 它定义 vela_api_table 本身。
 * 别的文件什么都不用写: 头里已经有 extern 声明了。 */

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

static u32 rotr32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }

/* ---------------- SHA-256 (FIPS 180-4) ---------------- */

static const u32 kSha256K[64] = {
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

static void sha256_block(u32 h[8], const u8* p) {
  u32 w[64];
  int i;
  for (i = 0; i < 16; ++i) {
    w[i] = ((u32)p[i * 4] << 24) | ((u32)p[i * 4 + 1] << 16) |
           ((u32)p[i * 4 + 2] << 8) | (u32)p[i * 4 + 3];
  }
  for (i = 16; i < 64; ++i) {
    u32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
    u32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }

  {
    u32 a = h[0], b = h[1], c = h[2], d = h[3];
    u32 e = h[4], f = h[5], g = h[6], k = h[7];
    for (i = 0; i < 64; ++i) {
      u32 s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
      u32 ch = (e & f) ^ (~e & g);
      u32 t1 = k + s1 + ch + kSha256K[i] + w[i];
      u32 s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
      u32 mj = (a & b) ^ (a & c) ^ (b & c);
      u32 t2 = s0 + mj;
      k = g; g = f; f = e; e = d + t1;
      d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += k;
  }
}

static void sha256_digest(const u8* data, size_t len, u8 out[32]) {
  u32 h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
              0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
  const size_t full = len / 64 * 64;
  size_t off, rest, n, pad_to;
  u8 tail[128];
  u64 bits;
  int i;

  for (off = 0; off < full; off += 64) sha256_block(h, data + off);

  /* 尾部: 0x80, 补零到 56 (mod 64), 再放 64 位比特长度 (大端)。 */
  rest = len - full;
  n = rest;
  for (off = 0; off < rest; ++off) tail[off] = data[full + off];
  tail[n++] = 0x80;
  pad_to = (rest + 1 + 8 <= 64) ? 64 : 128;
  while (n < pad_to - 8) tail[n++] = 0;
  bits = (u64)len * 8;
  for (i = 0; i < 8; ++i) tail[n++] = (u8)(bits >> (56 - i * 8));
  for (off = 0; off < n; off += 64) sha256_block(h, tail + off);

  for (i = 0; i < 8; ++i) {
    out[i * 4]     = (u8)(h[i] >> 24);
    out[i * 4 + 1] = (u8)(h[i] >> 16);
    out[i * 4 + 2] = (u8)(h[i] >> 8);
    out[i * 4 + 3] = (u8)h[i];
  }
}

/* ---------------- MD5 (RFC 1321) ---------------- */

/* T[i] = floor(2^32 * abs(sin(i + 1))), 直接写常量表 —— 现算要拉 <math.h>,
 * 还会把「这张表是标准的」这件事藏进浮点舍入里。 */
static const u32 kMd5T[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au,
    0xa8304613u, 0xfd469501u, 0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u, 0xf61e2562u, 0xc040b340u,
    0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u,
    0x676f02d9u, 0x8d2a4c8au, 0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u, 0x289b7ec6u, 0xeaa127fau,
    0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u,
    0xffeff47du, 0x85845dd1u, 0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u};

static const int kMd5S[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                              5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                              4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                              6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

static u32 rotl32(u32 x, int n) { return (x << n) | (x >> (32 - n)); }

static void md5_block(u32 st[4], const u8* p) {
  u32 m[16];
  u32 a, b, c, d;
  int i;
  for (i = 0; i < 16; ++i) {
    m[i] = (u32)p[i * 4] | ((u32)p[i * 4 + 1] << 8) |
           ((u32)p[i * 4 + 2] << 16) | ((u32)p[i * 4 + 3] << 24);
  }
  a = st[0]; b = st[1]; c = st[2]; d = st[3];
  for (i = 0; i < 64; ++i) {
    u32 f;
    int g;
    if (i < 16) {
      f = (b & c) | (~b & d);
      g = i;
    } else if (i < 32) {
      f = (d & b) | (~d & c);
      g = (5 * i + 1) % 16;
    } else if (i < 48) {
      f = b ^ c ^ d;
      g = (3 * i + 5) % 16;
    } else {
      f = c ^ (b | ~d);
      g = (7 * i) % 16;
    }
    {
      u32 tmp = d;
      d = c;
      c = b;
      b = b + rotl32(a + f + kMd5T[i] + m[g], kMd5S[i]);
      a = tmp;
    }
  }
  st[0] += a; st[1] += b; st[2] += c; st[3] += d;
}

static void md5_digest(const u8* data, size_t len, u8 out[16]) {
  u32 st[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
  const size_t full = len / 64 * 64;
  size_t off, rest, n, pad_to;
  u8 tail[128];
  u64 bits;
  int i;

  for (off = 0; off < full; off += 64) md5_block(st, data + off);

  rest = len - full;
  n = rest;
  for (off = 0; off < rest; ++off) tail[off] = data[full + off];
  tail[n++] = 0x80;
  pad_to = (rest + 1 + 8 <= 64) ? 64 : 128;
  while (n < pad_to - 8) tail[n++] = 0;
  bits = (u64)len * 8;
  for (i = 0; i < 8; ++i) tail[n++] = (u8)(bits >> (i * 8)); /* MD5 是小端 */
  for (off = 0; off < n; off += 64) md5_block(st, tail + off);

  for (i = 0; i < 4; ++i) {
    out[i * 4]     = (u8)st[i];
    out[i * 4 + 1] = (u8)(st[i] >> 8);
    out[i * 4 + 2] = (u8)(st[i] >> 16);
    out[i * 4 + 3] = (u8)(st[i] >> 24);
  }
}

/* ---------------- CRC-32 ---------------- */

static u32 crc32_of(const u8* data, size_t len) {
  u32 crc = 0xFFFFFFFFu;
  size_t i;
  int k;
  for (i = 0; i < len; ++i) {
    crc ^= (u32)data[i];
    for (k = 0; k < 8; ++k)
      crc = (crc >> 1) ^ (0xEDB88320u & (u32)(-(int)(crc & 1u)));
  }
  return crc ^ 0xFFFFFFFFu;
}

/* ---------------- helpers ---------------- */

static vela_value* hex_of(const u8* b, size_t n) {
  static const char kHex[] = "0123456789abcdef";
  /* 32 字节摘要 = 64 个十六进制字符 + 结尾 NUL, 所以是 65 不是 64。差这一格
   * 的后果是 sha256 静默返回 NULL —— 调用的地方只看到"外部函数失败了"。 */
  char buf[65];
  size_t i;
  if (n * 2 + 1 > sizeof buf) return 0;
  for (i = 0; i < n; ++i) {
    buf[i * 2] = kHex[b[i] >> 4];
    buf[i * 2 + 1] = kHex[b[i] & 0xF];
  }
  buf[n * 2] = 0;
  return vela_mk_str(buf);
}

/* 第 i 个参数是 Str。二进制内容是允许的 —— vela_str_len 给的是字节数,
 * 不是码点数。
 *
 * 不写成 `text_of(&n)` 那种只有 ARG(0) 的辅助函数: ARG 展开成
 * vela_arg(argv, argc, i), 靠的是**函数自己**的 argv/argc, 所以在别处展开
 * 会直接编译不过。传进来。 */
static const u8* text_of(const vela_value** argv, size_t argc, size_t i,
                         size_t* n) {
  const vela_value* v = vela_arg(argv, argc, i);
  if (!v) { *n = 0; return 0; }
  *n = vela_str_len(v);
  return (const u8*)vela_str(v);
}

/* ---------------- the Vela functions ---------------- */

VELA_FN(sha256) {
  size_t n;
  const u8* data = text_of(argv, argc, 0, &n);
  u8 out[32];
  if (!data) { vela_set_error("sha256: not a string"); return 0; }
  sha256_digest(data, n, out);
  return hex_of(out, 32);
}

VELA_FN(md5) {
  size_t n;
  const u8* data = text_of(argv, argc, 0, &n);
  u8 out[16];
  if (!data) { vela_set_error("md5: not a string"); return 0; }
  md5_digest(data, n, out);
  return hex_of(out, 16);
}

VELA_FN(crc32) {
  size_t n;
  const u8* data = text_of(argv, argc, 0, &n);
  if (!data) { vela_set_error("crc32: not a string"); return 0; }
  return vela_mk_int((int64_t)crc32_of(data, n));
}

VELA_FN(sha256_file) {
  const char* path = vela_as_str(ARG(0));
  u8* data = 0;
  size_t cap = 0, len = 0;
  FILE* f;
  u8 out[32];

  if (!path || !*path) return vela_err("open failed: ");

  f = fopen(path, "rb");
  if (!f) return vela_err("open failed: ");

  /* 读整份再算 —— 和原来的行为一致: 一次摘要, 不分块喂。 */
  cap = 64 * 1024;
  data = (u8*)malloc(cap);
  if (!data) { fclose(f); return vela_err("out of memory"); }
  for (;;) {
    size_t got;
    if (len == cap) {
      u8* bigger = (u8*)realloc(data, cap * 2);
      if (!bigger) { free(data); fclose(f); return vela_err("out of memory"); }
      data = bigger;
      cap *= 2;
    }
    got = fread(data + len, 1, cap - len, f);
    len += got;
    if (got == 0) break;
  }
  if (ferror(f)) {
    free(data);
    fclose(f);
    return vela_err("read failed: ");
  }
  fclose(f);

  sha256_digest(data, len, out);
  free(data);
  {
    vela_value* hex = hex_of(out, 32);
    return vela_ok(hex);
  }
}
