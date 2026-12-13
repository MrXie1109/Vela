#pragma once
/**
 * \file runtime/bigint.h
 * \brief 任意精度整数的最小实现。
 *
 * 为什么需要: `Int` 原来是 int64, 超过范围就是诊断(规范 8.2.3)。但用户写
 * 阶乘、幂、大数运算时, 溢出是"结果太大"而不是"程序错了" —— 报错会让这门
 * 语言在这些场景下不能用。所以现在是**自动提升**: 小整数留在 int64 里零成本,
 * 一旦溢出就转到 BigInt, 用户看不见这个切换。
 *
 * 表示: 十进制字符串, 可带负号。选它不是因为快, 是因为**只在溢出时用到** ——
 * 99.9% 的整数运算走 int64 快路径, BigInt 只负责"别丢精度"。
 *
 * 每个数还缓存一个 `small` 区间: 值落在 int64 范围内时同时记下来, 这样
 * 大数运算的结果能自动降级回 int64(比如 10^20 / 10^10)。没有这个, 一个大数
 * 会永远是大数, 累加几次就慢得离谱。
 */

#include <cstdint>
#include <string>

namespace vela {

/// 十进制字符串形式的任意精度整数。
struct BigInt {
  /// 十进制表示, 可带前导 '-'。规范形式: 没有前导零, 没有 "+", 0 就是 "0"。
  std::string dec;

  /// 是否落在 int64 范围内。在范围内时 `small` 有效, 调用方应当降级成 Int。
  bool     fits_i64 = false;
  int64_t  small = 0;

  BigInt() : dec("0"), fits_i64(true), small(0) {}
  explicit BigInt(const std::string& s);
  explicit BigInt(int64_t v);

  bool is_zero() const { return dec == "0"; }
  bool negative() const { return !dec.empty() && dec[0] == '-'; }
  /// 绝对值比较: -1 / 0 / 1
  int cmp_abs(const BigInt& o) const;
  /// 带符号比较
  int cmp(const BigInt& o) const;
};

/// 规范化: 去前导零、去 "-0"、更新 fits_i64/small。
void big_normalize(BigInt& x);

std::string big_to_string(const BigInt& x);
/// 转 double。超出 double 范围给 ±inf(和 IEEE 的转换语义一致)。
double      big_to_double(const BigInt& x);

BigInt big_add(const BigInt& a, const BigInt& b);
BigInt big_sub(const BigInt& a, const BigInt& b);
BigInt big_mul(const BigInt& a, const BigInt& b);

/// 带余除法: a = q*b + r, r 与 a 同号, |r| < |b|。b 为零时返回 false。
bool big_divmod(const BigInt& a, const BigInt& b, BigInt& q, BigInt& r);

/// 按位异或。
///
/// 大整数内部是十进制串, 没有二进制表示, 所以要先换成字节再看位:
/// 反复除以 256 拆成小端字节, 逐字节异或, 再乘 256 加回去。
/// 负数不接受 —— 补码表示要先决定宽度, 而"多宽"没有正确答案。
/// 需要异或的场合(哈希、混淆)本来也只用非负数。
BigInt big_xor(const BigInt& a, const BigInt& b);
/// 位与 / 位或。两边都非负; 负数由调用方拦掉(和异或一样)。
BigInt big_and(const BigInt& a, const BigInt& b);
BigInt big_or(const BigInt& a, const BigInt& b);
/// 左移 / 右移 n 位。右移是"除以 2^n 向下取整"。
BigInt big_shl(const BigInt& a, size_t n);
BigInt big_shr(const BigInt& a, size_t n);

/// 乘法在两边都不小于这个位数时切到 Karatsuba。竖式在小 n 上常数更小,
/// 60 位是个平台。
extern const size_t kKaratsubaThreshold;

/// 从十进制字符串解析。失败返回 false(不认识的字符、空串、只有负号)。
bool big_parse(const std::string& s, BigInt& out);

}  // namespace vela
