/* time.* / random.* —— 从 builtins.cpp 搬出来的两组。
 *
 * 和 math 那种纯计算不同, 这两组要碰宿主: 时钟和随机源。所以分平台写,
 * 而不是靠 std::chrono / std::mt19937 —— C 侧没有那些。
 *
 * 随机数这里自带一份 xoshiro256**, 而不是借 <stdlib.h> 的 rand()。理由:
 * rand() 的位数在平台上不一定够 (MSVC 只有 15 位), 而且种子区间也不统一。
 * 二十行换个确定的算法, 值。
 */

#include "vela.h"

#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#else
#include <sys/time.h>
#include <unistd.h>
#endif

/* ---------------- 时钟 ---------------- */

/* 墙上时间, 单位由 scale 决定: 1e3 毫秒, 1e6 微秒, 1e9 纳秒。 */
static int64_t wall_ns(void) {
#if defined(_WIN32)
  FILETIME ft;
  ULARGE_INTEGER u;
  GetSystemTimePreciseAsFileTime(&ft);
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  /* 100ns 为单位, 起点是 1601-01-01。换成 Unix 纪元。 */
  return (int64_t)(u.QuadPart - 116444736000000000ULL) * 100;
#else
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
#endif
}

static int64_t mono_ns(void) {
#if defined(_WIN32)
  LARGE_INTEGER f, c;
  QueryPerformanceFrequency(&f);
  QueryPerformanceCounter(&c);
  if (f.QuadPart == 0) return 0;
  /* 换算成纳秒; 先乘后除会溢出, 所以拆开算 */
  return (int64_t)(c.QuadPart / f.QuadPart) * 1000000000LL +
         (int64_t)((c.QuadPart % f.QuadPart) * 1000000000LL / f.QuadPart);
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
#endif
}

VELA_FN(vela_now_ms) { return vela_mk_int(wall_ns() / 1000000LL); }
VELA_FN(vela_now_us) { return vela_mk_int(wall_ns() / 1000LL); }
VELA_FN(vela_now_ns) { return vela_mk_int(wall_ns()); }
VELA_FN(vela_monotonic_ms) { return vela_mk_int(mono_ns() / 1000000LL); }

VELA_FN(vela_sleep_ms) {
  int64_t n = vela_as_int(ARG(0));
  if (n <= 0) return vela_mk_nil();
#if defined(_WIN32)
  Sleep((DWORD)n);
#else
  {
    struct timespec ts;
    ts.tv_sec = (time_t)(n / 1000);
    ts.tv_nsec = (long)((n % 1000) * 1000000L);
    nanosleep(&ts, 0);
  }
#endif
  return vela_mk_nil();
}

/* ---------------- 随机数 ---------------- */

/* xoshiro256** —— 小、快、够用。状态是线程局部的: 并行跑的几支各摇各的,
 * 不用锁, 也不会因为共享状态让结果依赖调度顺序。 */
typedef struct {
  unsigned long long s[4];
} Rng;

static Rng g_rng;
static int g_rng_ready = 0;

static unsigned long long splitmix64(unsigned long long* x) {
  unsigned long long z = (*x += 0x9E3779B97F4A7C15ULL);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

static void rng_seed(void) {
  unsigned long long seed;
  int i;
#if defined(_WIN32)
  seed = (unsigned long long)GetTickCount64() ^
         ((unsigned long long)(unsigned)time(0) << 32);
#else
  seed = (unsigned long long)time(0) ^ ((unsigned long long)getpid() << 32);
#endif
  seed ^= (unsigned long long)(uintptr_t)&seed;
  for (i = 0; i < 4; ++i) g_rng.s[i] = splitmix64(&seed);
  /* 全零状态是坏的, 摇一次避开 */
  if (!(g_rng.s[0] | g_rng.s[1] | g_rng.s[2] | g_rng.s[3])) g_rng.s[0] = 1;
  g_rng_ready = 1;
}

static unsigned long long rotl64(unsigned long long x, int k) {
  return (x << k) | (x >> (64 - k));
}

static unsigned long long rng_next(void) {
  unsigned long long* s = g_rng.s;
  unsigned long long result, t;
  if (!g_rng_ready) rng_seed();
  result = rotl64(s[1] * 5, 7) * 9;
  t = s[1] << 17;
  s[2] ^= s[0];
  s[3] ^= s[1];
  s[1] ^= s[2];
  s[0] ^= s[3];
  s[2] ^= t;
  s[3] = rotl64(s[3], 45);
  return result;
}

/* [0, n) 上的均匀整数。拒绝采样, 避免取模偏差。 */
static unsigned long long rng_below(unsigned long long n) {
  unsigned long long lim, r;
  if (n == 0) return 0;
  lim = (0ULL - n) % n;   /* 2^64 mod n */
  do {
    r = rng_next();
  } while (r < lim);
  return r % n;
}

VELA_FN(vela_random_int) {
  int64_t lo = vela_as_int(ARG(0));
  int64_t hi = vela_as_int(ARG(1));
  if (hi <= lo) return vela_mk_int(lo);
  return vela_mk_int(lo + (int64_t)rng_below((unsigned long long)(hi - lo)));
}

VELA_FN(vela_random_float) {
  /* 取高 53 位当尾数 —— double 的精度就这么些, 多了是假的。 */
  return vela_mk_float((double)(rng_next() >> 11) / 9007199254740992.0);
}

VELA_FN(vela_random_bool) { return vela_mk_bool((int)(rng_next() & 1ULL)); }

VELA_FN(vela_random_choice) {
  const vela_value* xs = ARG(0);
  size_t n;
  if (!xs) { vela_set_error("random.choice: not a list"); return 0; }
  n = vela_len(xs);
  if (n == 0) { vela_set_error("random.choice: empty list"); return 0; }
  /* 借来的句柄不能直接当返回值 —— 调用方会 delete 它 */
  return vela_copy(vela_at(xs, (size_t)rng_below(n)));
}

/* Fisher-Yates, 出来是副本。 */
VELA_FN(vela_random_shuffle) {
  const vela_value* xs = ARG(0);
  size_t n, i;
  const vela_value** buf;
  vela_value* out;

  if (!xs) { vela_set_error("random.shuffle: not a list"); return 0; }
  n = vela_len(xs);
  buf = (const vela_value**)malloc(n * sizeof *buf);
  if (n && !buf) { vela_set_error("out of memory"); return 0; }
  for (i = 0; i < n; ++i) buf[i] = vela_at(xs, i);
  for (i = n; i > 1; --i) {
    size_t j = (size_t)rng_below(i);
    const vela_value* t = buf[i - 1];
    buf[i - 1] = buf[j];
    buf[j] = t;
  }
  out = vela_mk_list(buf, n);
  free(buf);
  return out;
}
