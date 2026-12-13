/* math.* — the trig / root helpers that used to live in builtins.cpp.
 *
 * These are the easy ones: no host state, no IO, just <math.h>. They are here to
 * show the shape of a migrated module — one VELA_FN per Vela function, the symbol
 * name matching exactly what `lib/std/math.vela` binds.
 *
 * Two things worth knowing:
 *
 *   1. `sin` is taken. Vela's external symbol has to be named `sin` (the name in
 *      the Vela source is the symbol name), and C has no overloading, so libm's
 *      `sin` is renamed on the way in with a #define around the include.
 *   2. Arguments go through vela_as_float(), which also accepts an Int — `sin(1)`
 *      keeps working the way it did when this was a builtin.
 */

/* gcc 认识 libm 的名字, 看到我们把 `sin` 定义成别的签名会抱怨。这些名字是
 * Vela 的对外符号, 不是 libm 的, 关掉这条内建声明检查。 */
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wbuiltin-declaration-mismatch"
#endif

#include "vela.h"

/* 不 include <math.h>. 它的 `sin` 声明会和 Vela 的对外符号 `sin` 撞名 ——
 * C 没有重载, 两个同名不同签名的函数只能有一个。走编译器内建就够了, 它们
 * 不需要头文件。 */
#define m_sin   __builtin_sin
#define m_cos   __builtin_cos
#define m_tan   __builtin_tan
#define m_asin  __builtin_asin
#define m_acos  __builtin_acos
#define m_atan  __builtin_atan
#define m_atan2 __builtin_atan2
#define m_cbrt  __builtin_cbrt
#define m_hypot __builtin_hypot

VELA_DEFINE_API();

/* 导出名统一加 vela_ 前缀: libm 的 sin/cos/... 在进程里已经加载了, 用同一个
 * 名字会让 dlsym 拿到那个, 签名完全不同 —— 调下去就是崩溃。Vela 侧用
 * `extern "libx.so" "vela_sin"` 指定符号名。 */
#define F1(fn, expr)                        \
  VELA_FN(vela_##fn) {                      \
    double x = vela_as_float(ARG(0));       \
    return vela_mk_float(expr);             \
  }

F1(sin, m_sin(x))
F1(cos, m_cos(x))
F1(tan, m_tan(x))
F1(asin, m_asin(x))
F1(acos, m_acos(x))
F1(atan, m_atan(x))
F1(cbrt, m_cbrt(x))

VELA_FN(vela_atan2) {
  return vela_mk_float(m_atan2(vela_as_float(ARG(0)), vela_as_float(ARG(1))));
}

VELA_FN(vela_hypot) {
  return vela_mk_float(m_hypot(vela_as_float(ARG(0)), vela_as_float(ARG(1))));
}
