/**
 * \file runtime/bigint.cpp
 * \brief 任意精度整数的实现: 十进制字符串上的竖式加减乘。
 *
 * 正确性优先于速度。这条路径只在 int64 溢出后走, 所以"能算对"比"算得快"
 * 重要得多 —— 一个算错的 BigInt 比报溢出更糟。
 */

#include "runtime/bigint.h"

#include <algorithm>
#include <vector>
#include <cstdlib>
#include <cerrno>
#include <cstdlib>
#include <limits>

namespace vela {

namespace {

// 去符号取数字部分
std::string digits_of(const std::string& dec) {
  return (!dec.empty() && dec[0] == '-') ? dec.substr(1) : dec;
}

// 无符号竖式加: 从低位往高位, 结果反过来存
std::string add_abs(const std::string& a, const std::string& b) {
  std::string out;
  int carry = 0;
  int i = (int)a.size() - 1, j = (int)b.size() - 1;
  while (i >= 0 || j >= 0 || carry) {
    int d = carry;
    if (i >= 0) d += a[i--] - '0';
    if (j >= 0) d += b[j--] - '0';
    out.push_back((char)('0' + d % 10));
    carry = d / 10;
  }
  std::reverse(out.begin(), out.end());
  return out;
}

// 无符号竖式减: 要求 a >= b
std::string sub_abs(const std::string& a, const std::string& b) {
  std::string out;
  int borrow = 0;
  int i = (int)a.size() - 1, j = (int)b.size() - 1;
  while (i >= 0) {
    int d = (a[i--] - '0') - borrow;
    if (j >= 0) d -= b[j--] - '0';
    if (d < 0) { d += 10; borrow = 1; } else { borrow = 0; }
    out.push_back((char)('0' + d));
  }
  while (out.size() > 1 && out.back() == '0') out.pop_back();
  std::reverse(out.begin(), out.end());
  return out;
}

// 无符号竖式乘
std::string mul_abs(const std::string& a, const std::string& b) {
  if (a == "0" || b == "0") return "0";
  std::vector<int> acc(a.size() + b.size(), 0);
  for (int i = (int)a.size() - 1; i >= 0; --i) {
    for (int j = (int)b.size() - 1; j >= 0; --j) {
      int prod = (a[i] - '0') * (b[j] - '0');
      int p1 = i + j, p2 = i + j + 1;
      int sum = prod + acc[p2];
      acc[p2] = sum % 10;
      acc[p1] += sum / 10;
    }
  }
  std::string out;
  size_t k = 0;
  while (k + 1 < acc.size() && acc[k] == 0) ++k;
  for (; k < acc.size(); ++k) out.push_back((char)('0' + acc[k]));
  return out;
}

// 无符号比较: -1 / 0 / 1
int cmp_digits(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
  if (a == b) return 0;
  return a < b ? -1 : 1;
}

// 无符号长除法: 逐位试商。q/r 都是无符号。
//
// 复杂度 O(n*m), 够用 —— 大数除法本来就少见, 而正确性比速度重要得多。
// 一个算错的商比"不支持"糟得多。
void divmod_digits(const std::string& a, const std::string& b,
                   std::string& q, std::string& r) {
  q.clear();
  r = "0";
  for (char ch : a) {
    // 余数左移一位, 接上当前位
    if (r == "0") r = std::string(1, ch);
    else r += ch;
    // 去掉前导零
    size_t k = 0;
    while (k + 1 < r.size() && r[k] == '0') ++k;
    r = r.substr(k);
    // 试商: 从 9 往下找, 找到 d 使 d*b <= r
    int d = 0;
    for (int t = 9; t >= 1; --t) {
      std::string prod = mul_abs(b, std::string(1, (char)('0' + t)));
      if (cmp_digits(prod, r) <= 0) { d = t; r = sub_abs(r, prod); break; }
    }
    q.push_back((char)('0' + d));
  }
  size_t k = 0;
  while (k + 1 < q.size() && q[k] == '0') ++k;
  q = q.substr(k);
  if (q.empty()) q = "0";
}

// Karatsuba: a*b 用三次子乘法代替四次。
//
// 门槛以下用竖式 —— O(n^2) 在小 n 上常数更小。60 位是量出来的平台。
std::string mul_karatsuba(const std::string& a, const std::string& b) {
  const size_t n = std::max(a.size(), b.size());
  if (n < 60) return mul_abs(a, b);

  const size_t half = n / 2;
  // 从右往左切: 低位 half 位, 高位剩余
  std::string a0 = a.size() > half ? a.substr(a.size() - half) : a;
  std::string a1 = a.size() > half ? a.substr(0, a.size() - half) : "0";
  std::string b0 = b.size() > half ? b.substr(b.size() - half) : b;
  std::string b1 = b.size() > half ? b.substr(0, b.size() - half) : "0";

  std::string z0 = mul_karatsuba(a0, b0);
  std::string z2 = mul_karatsuba(a1, b1);
  std::string sa = add_abs(a0, a1);
  std::string sb = add_abs(b0, b1);
  std::string z1 = mul_karatsuba(sa, sb);

  // z1 = z1 - z0 - z2
  z1 = sub_abs(z1, z0);
  z1 = sub_abs(z1, z2);

  // 结果 = z2 * 10^(2*half) + z1 * 10^half + z0
  std::string out = z0;
  std::string mid = z1 + std::string(half, '0');
  out = add_abs(out, mid);
  std::string hi = z2 + std::string(2 * half, '0');
  out = add_abs(out, hi);
  // 去前导零
  size_t k = 0;
  while (k + 1 < out.size() && out[k] == '0') ++k;
  return out.substr(k);
}

}  // namespace

const size_t kKaratsubaThreshold = 60;

BigInt::BigInt(const std::string& s) : dec(s) { big_normalize(*this); }
BigInt::BigInt(int64_t v) : dec(std::to_string(v)) { big_normalize(*this); }

void big_normalize(BigInt& x) {
  bool neg = x.negative();
  std::string d = digits_of(x.dec);
  size_t k = 0;
  while (k + 1 < d.size() && d[k] == '0') ++k;
  d = d.substr(k);
  if (d.empty()) d = "0";
  if (d == "0") neg = false;
  x.dec = (neg ? "-" : "") + d;

  // 顺手算一下 int64 范围: 落在里面就记下 small, 让调用方降级回去
  x.fits_i64 = false;
  x.small = 0;
  if (d.size() <= 19) {
    errno = 0;
    char* end = nullptr;
    long long v = std::strtoll(x.dec.c_str(), &end, 10);
    if (errno == 0 && end && *end == '\0') {
      x.fits_i64 = true;
      x.small = (int64_t)v;
    }
  }
  // "9223372036854775808" 这类刚好越界的, strtoll 会设 ERANGE, 上面就留 false
}

int BigInt::cmp_abs(const BigInt& o) const {
  std::string a = digits_of(dec), b = digits_of(o.dec);
  if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
  if (a == b) return 0;
  return a < b ? -1 : 1;
}

int BigInt::cmp(const BigInt& o) const {
  bool na = negative(), nb = o.negative();
  if (na != nb) return na ? -1 : 1;
  int c = cmp_abs(o);
  return na ? -c : c;
}

std::string big_to_string(const BigInt& x) { return x.dec; }

double big_to_double(const BigInt& x) {
  // 先用 strtod 试一次: 它在范围内给出（可能不精确但正确的舍入）结果,
  // 超出范围给 ±HUGE_VAL, 正好是我们要的 IEEE 语义。
  return std::strtod(x.dec.c_str(), nullptr);
}

BigInt big_add(const BigInt& a, const BigInt& b) {
  bool na = a.negative(), nb = b.negative();
  std::string da = digits_of(a.dec), db = digits_of(b.dec);
  BigInt r;
  if (na == nb) {
    r.dec = (na ? "-" : "") + add_abs(da, db);
  } else if (a.cmp_abs(b) >= 0) {
    r.dec = (na ? "-" : "") + sub_abs(da, db);
  } else {
    r.dec = (nb ? "-" : "") + sub_abs(db, da);
  }
  big_normalize(r);
  return r;
}

BigInt big_sub(const BigInt& a, const BigInt& b) {
  BigInt nb = b;
  if (nb.dec == "0") { /* 0 没有符号 */ }
  else if (nb.negative()) nb.dec = nb.dec.substr(1);
  else nb.dec = "-" + nb.dec;
  return big_add(a, nb);
}

BigInt big_mul(const BigInt& a, const BigInt& b) {
  bool neg = a.negative() != b.negative();
  std::string da = digits_of(a.dec), db = digits_of(b.dec);
  std::string d = (std::max(da.size(), db.size()) >= kKaratsubaThreshold)
                      ? mul_karatsuba(da, db)
                      : mul_abs(da, db);
  BigInt r;
  r.dec = (neg && d != "0" ? "-" : "") + d;
  big_normalize(r);
  return r;
}

bool big_divmod(const BigInt& a, const BigInt& b, BigInt& q, BigInt& r) {
  if (b.is_zero()) return false;

  std::string da = digits_of(a.dec), db = digits_of(b.dec);
  std::string qd, rd;
  divmod_digits(da, db, qd, rd);

  // 商的符号: 异号则负。余数的符号**跟着被除数** —— 这是"截断除法"的约定,
  // 和 C / Vela 的 `/` `%` 一致: -7 / 2 = -3 余 -1。
  bool qneg = a.negative() != b.negative();
  q.dec = (qneg && qd != "0" ? "-" : "") + qd;
  r.dec = (a.negative() && rd != "0" ? "-" : "") + rd;
  big_normalize(q);
  big_normalize(r);
  return true;
}

bool big_parse(const std::string& s, BigInt& out) {
  if (s.empty()) return false;
  size_t i = 0;
  bool neg = false;
  if (s[0] == '+' || s[0] == '-') {
    neg = (s[0] == '-');
    i = 1;
  }
  if (i >= s.size()) return false;
  for (size_t k = i; k < s.size(); ++k)
    if (s[k] < '0' || s[k] > '9') return false;
  out.dec = (neg ? "-" : "") + s.substr(i);
  big_normalize(out);
  return true;
}

}  // namespace vela

namespace vela {

// ---------------- 按位异或 ----------------
//
// 拆成字节 -> 逐字节异或 -> 拼回去。两条辅助都是"除以 256 / 乘 256"的
// 循环, 用的是现成的 divmod / mul / add, 不碰内部表示。

namespace {

// big_parse 是"填进 out 并返回是否成功"的老签名, 这里要的是一串表达式,
// 包一层方便写。
BigInt mk_big(const std::string& s) {
  BigInt b;
  big_parse(s, b);
  return b;
}

// 十进制大整数 -> 小端字节数组。零给空数组(后续按 0 字节补)。
std::vector<unsigned char> to_bytes(const vela::BigInt& a) {
  std::vector<unsigned char> out;
  vela::BigInt cur = a;
  vela::BigInt base = mk_big("256");
  vela::BigInt q, r;
  while (!cur.dec.empty() && cur.dec != "0") {
    if (!vela::big_divmod(cur, base, q, r)) break;
    // r 一定落在 [0, 255], 直接用十进制串转
    unsigned long byte = 0;
    for (char c : r.dec)
      if (c >= '0' && c <= '9') byte = byte * 10 + (unsigned long)(c - '0');
    out.push_back((unsigned char)(byte & 0xFF));
    cur = q;
  }
  return out;
}

// 小端字节数组 -> 十进制大整数。
vela::BigInt from_bytes(const std::vector<unsigned char>& v) {
  vela::BigInt acc = mk_big("0");
  vela::BigInt base = mk_big("256");
  for (size_t k = v.size(); k-- > 0;) {
    acc = vela::big_mul(acc, base);
    vela::BigInt add = mk_big(std::to_string((unsigned)v[k]));
    acc = vela::big_add(acc, add);
  }
  return acc;
}

}  // namespace

BigInt big_xor(const BigInt& a, const BigInt& b) {
  // 两个都装得进 int64 时不必拆字节 —— 这是绝大多数调用走的路。
  if (a.fits_i64 && b.fits_i64) {
    long long x = a.small, y = b.small;
    if (x >= 0 && y >= 0) return mk_big(std::to_string(x ^ y));
  }
  std::vector<unsigned char> xa = to_bytes(a);
  std::vector<unsigned char> xb = to_bytes(b);
  size_t n = xa.size() > xb.size() ? xa.size() : xb.size();
  std::vector<unsigned char> out(n, 0);
  for (size_t k = 0; k < n; ++k) {
    unsigned char u = k < xa.size() ? xa[k] : 0;
    unsigned char v = k < xb.size() ? xb[k] : 0;
    out[k] = (unsigned char)(u ^ v);
  }
  return from_bytes(out);
}

// 2^n。按字节直接造: 第 n/8 个字节里放 1<<(n%8), 比循环乘 2 快得多。
static BigInt pow2(size_t n) {
  std::vector<unsigned char> b(n / 8 + 1, 0);
  b[n / 8] = (unsigned char)(1u << (n % 8));
  return from_bytes(b);
}

BigInt big_and(const BigInt& a, const BigInt& b) {
  if (a.fits_i64 && b.fits_i64) {
    long long x = a.small, y = b.small;
    if (x >= 0 && y >= 0) return mk_big(std::to_string(x & y));
  }
  std::vector<unsigned char> xa = to_bytes(a);
  std::vector<unsigned char> xb = to_bytes(b);
  size_t n = xa.size() < xb.size() ? xa.size() : xb.size();
  std::vector<unsigned char> out(n, 0);
  for (size_t k = 0; k < n; ++k) out[k] = (unsigned char)(xa[k] & xb[k]);
  return from_bytes(out);
}

BigInt big_or(const BigInt& a, const BigInt& b) {
  if (a.fits_i64 && b.fits_i64) {
    long long x = a.small, y = b.small;
    if (x >= 0 && y >= 0) return mk_big(std::to_string(x | y));
  }
  std::vector<unsigned char> xa = to_bytes(a);
  std::vector<unsigned char> xb = to_bytes(b);
  size_t n = xa.size() > xb.size() ? xa.size() : xb.size();
  std::vector<unsigned char> out(n, 0);
  for (size_t k = 0; k < n; ++k) {
    unsigned char u = k < xa.size() ? xa[k] : 0;
    unsigned char v = k < xb.size() ? xb[k] : 0;
    out[k] = (unsigned char)(u | v);
  }
  return from_bytes(out);
}

// 左移 = 乘 2^n。走 big_mul, 结果是大是小都能落地。
BigInt big_shl(const BigInt& a, size_t n) {
  if (n == 0) return a;
  return big_mul(a, pow2(n));
}

// 右移 = 除以 2^n 取整。丢掉低位就是"除以二的幂向下取整", 和非负数的
// 移位语义一致。
BigInt big_shr(const BigInt& a, size_t n) {
  if (n == 0) return a;
  BigInt q, r;
  if (!big_divmod(a, pow2(n), q, r)) return mk_big("0");
  return q;
}

}  // namespace vela
