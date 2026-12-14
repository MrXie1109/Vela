/* crypto.* — sha512 / hmac_sha256 / constant_time_eq / random_bytes.
 *
 * 摘要和 HMAC 都是自包含实现: 不链接外部密码库, 换平台也不用补依赖。
 * random_bytes 走宿主的安全随机源 (Windows: BCryptGenRandom; 其他: /dev/urandom)。
 *
 * 约定:
 *   - sha512 / hmac_sha256 的参数收 Str 或 Bytes, 返回小写十六进制 Str
 *   - constant_time_eq 比较 Str 或 Bytes, 先比长度再看内容 (长度不等直接 false)
 *   - random_bytes 返回 Ok(Bytes) | Err(Str)
 */

#include "vela.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;

static const char kHex[] = "0123456789abcdef";

/* ---------------- 参数读取 ---------------- */

/* 收 Str 或 Bytes, 交出字节指针和字节长度; 类型不对返回 0。 */
static int arg_bytes(const vela_value** argv, size_t argc, size_t i,
                     const u8** data, size_t* len) {
  const vela_value* v = vela_arg(argv, argc, i);
  if (!v) return 0;
  vela_tag t = vela_tag_of(v);
  if (t == VELA_TAG_STR) {
    *data = (const u8*)vela_as_str(v);
    *len = vela_str_len(v);
    return 1;
  }
  if (t == VELA_TAG_BYTES) {
    *data = (const u8*)vela_bytes_data(v);
    *len = vela_bytes_len(v);
    return 1;
  }
  return 0;
}

static vela_value* hex_value(const u8* d, size_t n) {
  char buf[2 * 128 + 1];
  size_t i;
  if (n * 2 > sizeof buf - 1) return 0;
  for (i = 0; i < n; ++i) {
    buf[i * 2] = kHex[d[i] >> 4];
    buf[i * 2 + 1] = kHex[d[i] & 15];
  }
  buf[n * 2] = 0;
  return vela_mk_str(buf);
}

/* ---------------- SHA-256 ---------------- */

static u32 rotr32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }

static const u32 kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
    0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
    0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
    0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
    0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
    0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
    0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
    0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

static void sha256_block(u32 h[8], const u8* p) {
  u32 w[64];
  u32 a, b, c, d, e, f, g, kk;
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
  a = h[0]; b = h[1]; c = h[2]; d = h[3];
  e = h[4]; f = h[5]; g = h[6]; kk = h[7];
  for (i = 0; i < 64; ++i) {
    u32 s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
    u32 ch = (e & f) ^ (~e & g);
    u32 t1 = kk + s1 + ch + kSha256K[i] + w[i];
    u32 s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
    u32 mj = (a & b) ^ (a & c) ^ (b & c);
    u32 t2 = s0 + mj;
    kk = g; g = f; f = e; e = d + t1;
    d = c; c = b; b = a; a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d;
  h[4] += e; h[5] += f; h[6] += g; h[7] += kk;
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
    out[i * 4] = (u8)(h[i] >> 24);
    out[i * 4 + 1] = (u8)(h[i] >> 16);
    out[i * 4 + 2] = (u8)(h[i] >> 8);
    out[i * 4 + 3] = (u8)h[i];
  }
}

/* ---------------- SHA-512 (FIPS 180-4) ---------------- */

static u64 rotr64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }

static const u64 kSha512K[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL,
    0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
    0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL,
    0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL,
    0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
    0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL,
    0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL,
    0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
    0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL,
    0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL,
    0x92722c851482353bULL, 0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
    0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL,
    0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL,
    0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
    0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL,
    0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL,
    0xc67178f2e372532bULL, 0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
    0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL,
    0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL,
    0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
    0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};

static void sha512_block(u64 h[8], const u8* p) {
  u64 w[80];
  u64 a, b, c, d, e, f, g, kk;
  int i;
  for (i = 0; i < 16; ++i) {
    u64 v = 0;
    int j;
    for (j = 0; j < 8; ++j) v = (v << 8) | (u64)p[i * 8 + j];
    w[i] = v;
  }
  for (i = 16; i < 80; ++i) {
    u64 s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^ (w[i - 15] >> 7);
    u64 s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^ (w[i - 2] >> 6);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  a = h[0]; b = h[1]; c = h[2]; d = h[3];
  e = h[4]; f = h[5]; g = h[6]; kk = h[7];
  for (i = 0; i < 80; ++i) {
    u64 s1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
    u64 ch = (e & f) ^ (~e & g);
    u64 t1 = kk + s1 + ch + kSha512K[i] + w[i];
    u64 s0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
    u64 mj = (a & b) ^ (a & c) ^ (b & c);
    u64 t2 = s0 + mj;
    kk = g; g = f; f = e; e = d + t1;
    d = c; c = b; b = a; a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d;
  h[4] += e; h[5] += f; h[6] += g; h[7] += kk;
}

static void sha512_digest(const u8* data, size_t len, u8 out[64]) {
  u64 h[8] = {0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
              0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
              0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
              0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
  const size_t full = len / 128 * 128;
  size_t off, rest, n, pad_to;
  u8 tail[256];
  u64 hi, lo;
  int i;

  for (off = 0; off < full; off += 128) sha512_block(h, data + off);

  rest = len - full;
  n = rest;
  for (off = 0; off < rest; ++off) tail[off] = data[full + off];
  tail[n++] = 0x80;
  pad_to = (rest + 1 + 16 <= 128) ? 128 : 256;
  while (n < pad_to - 16) tail[n++] = 0;
  hi = (u64)len >> 61;
  lo = (u64)len << 3;
  for (i = 0; i < 8; ++i) tail[n++] = (u8)(hi >> (56 - i * 8));
  for (i = 0; i < 8; ++i) tail[n++] = (u8)(lo >> (56 - i * 8));
  for (off = 0; off < n; off += 128) sha512_block(h, tail + off);

  for (i = 0; i < 8; ++i) {
    int j;
    for (j = 0; j < 8; ++j) out[i * 8 + j] = (u8)(h[i] >> (56 - j * 8));
  }
}

/* ---------------- HMAC-SHA256 (RFC 2104) ---------------- */

static void hmac_sha256_digest(const u8* key, size_t key_len, const u8* msg,
                               size_t msg_len, u8 out[32]) {
  u8 k[64];
  u8 pad[64];
  u8 inner[32];
  u8* buf;
  size_t i;

  if (key_len > 64) {
    sha256_digest(key, key_len, k);
    memset(k + 32, 0, 32);
  } else {
    memset(k, 0, sizeof k);
    if (key_len) memcpy(k, key, key_len);
  }

  buf = (u8*)malloc(64 + msg_len);
  if (!buf) {
    memset(out, 0, 32);
    return;
  }
  for (i = 0; i < 64; ++i) pad[i] = (u8)(k[i] ^ 0x36);
  memcpy(buf, pad, 64);
  if (msg_len) memcpy(buf + 64, msg, msg_len);
  sha256_digest(buf, 64 + msg_len, inner);

  free(buf);
  for (i = 0; i < 64; ++i) pad[i] = (u8)(k[i] ^ 0x5c);
  buf = (u8*)malloc(64 + 32);
  if (!buf) {
    memset(out, 0, 32);
    return;
  }
  memcpy(buf, pad, 64);
  memcpy(buf + 64, inner, 32);
  sha256_digest(buf, 96, out);
  free(buf);
}

/* ---------------- the Vela functions ---------------- */

VELA_FN(vela_crypto_sha512) {
  const u8* data = 0;
  size_t len = 0;
  u8 out[64];
  if (!arg_bytes(argv, argc, 0, &data, &len)) {
    vela_set_error("crypto.sha512: expected Str or Bytes");
    return 0;
  }
  sha512_digest(data, len, out);
  return hex_value(out, 64);
}

VELA_FN(vela_crypto_hmac_sha256) {
  const u8* key = 0;
  const u8* msg = 0;
  size_t key_len = 0, msg_len = 0;
  u8 out[32];
  if (!arg_bytes(argv, argc, 0, &key, &key_len) ||
      !arg_bytes(argv, argc, 1, &msg, &msg_len)) {
    vela_set_error("crypto.hmac_sha256: expected Str or Bytes arguments");
    return 0;
  }
  hmac_sha256_digest(key, key_len, msg, msg_len, out);
  return hex_value(out, 32);
}

VELA_FN(vela_crypto_constant_time_eq) {
  const u8* a = 0;
  const u8* b = 0;
  size_t an = 0, bn = 0;
  size_t i;
  u8 diff = 0;

  if (!arg_bytes(argv, argc, 0, &a, &an) ||
      !arg_bytes(argv, argc, 1, &b, &bn)) {
    vela_set_error("crypto.constant_time_eq: expected Str or Bytes arguments");
    return 0;
  }
  if (an != bn) return vela_mk_bool(0);
  for (i = 0; i < an; ++i) diff |= (u8)(a[i] ^ b[i]);
  return vela_mk_bool(diff == 0);
}

VELA_FN(vela_crypto_random_bytes) {
  const vela_value* arg = ARG(0);
  int64_t n64 = 0;
  size_t n, got;
  char* buf;
  const int64_t kMax = 64 * 1024 * 1024;

  if (!arg || !vela_is_int(arg)) return vela_err("random_bytes: length must be an Int");
  if (!vela_int_fits(arg, &n64)) return vela_err("random_bytes: length out of range");
  if (n64 < 0) return vela_err("random_bytes: length must be non-negative");
  if (n64 > kMax) return vela_err("random_bytes: length exceeds 64 MiB limit");
  n = (size_t)n64;

  if (n == 0) return vela_ok(vela_mk_bytes("", 0));
  buf = (char*)malloc(n);
  if (!buf) return vela_err("random_bytes: out of memory");

#ifdef _WIN32
  got = 0;
  while (got < n) {
    ULONG chunk = (ULONG)((n - got) > 0x7fffffffu ? 0x7fffffffu : (n - got));
    NTSTATUS st = BCryptGenRandom(NULL, (PUCHAR)(buf + got), chunk,
                                  BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (st != 0) {
      free(buf);
      return vela_err("random_bytes: BCryptGenRandom failed");
    }
    got += chunk;
  }
#else
  {
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) {
      free(buf);
      return vela_err("random_bytes: cannot open /dev/urandom");
    }
    got = fread(buf, 1, n, f);
    fclose(f);
    if (got != n) {
      free(buf);
      return vela_err("random_bytes: short read from /dev/urandom");
    }
  }
#endif

  {
    vela_value* out = vela_ok(vela_mk_bytes(buf, n));
    free(buf);
    return out;
  }
}
