/* An example external library for Vela.
 *
 * Build it (no Node, no Vela objects — only the header):
 *
 *     gcc -std=c11 -shared -Iinclude -o build/libdemo.so examples/ffi/demo.c
 *
 * Use it:
 *
 *     add(a: Int, b: Int) -> Int = extern "build/libdemo.so"
 *     main() = print(Str(add(2, 3)))
 *
 * Every function has the same shape, so the C side never repeats a typed
 * signature: unwrap what you need with vela_* , build the result with vela_mk_* .
 */

#include "vela.h"

VELA_DEFINE_API();

VELA_FN(add) {
  int64_t a, b;
  if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
    vela_set_error("add: arguments must fit in int64");
    return NULL;
  }
  return vela_mk_int(a + b);
}

VELA_FN(greet) {
  return vela_mk_str(vela_as_str(ARG(0)));
}

/* 无损读大整数: 拿十进制文本, 加个 0 再还回去 */
VELA_FN(echo_big) {
  char* d = vela_int_digits(ARG(0));
  if (!d) { vela_set_error("echo_big: not an integer"); return NULL; }
  vela_value* out = vela_mk_int_digits(d);
  vela_str_free(d);
  return out;
}
