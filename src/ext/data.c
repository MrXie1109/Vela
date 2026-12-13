/* 带点内建里不需要回调 Vela 函数的那几个。
 *
 * 这一批的共同点: 给的是什么就还回什么, 整个过程不用再进 VM。需要回调
 * (list.filter / list.sort_by) 或者要碰 HAMT (map.set) 的留在内建里 ——
 * C 侧调不动闭包, 那是下一步要解决的。
 */

#include "vela.h"

#include <errno.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- list ---------------- */

VELA_FN(zip) {
  const vela_value* xs = ARG(0);
  const vela_value* ys = ARG(1);
  size_t nx = vela_len(xs), ny = vela_len(ys);
  size_t n = nx < ny ? nx : ny;
  const vela_value** pairs;
  vela_value* out;
  size_t i;

  if (!xs || !ys) { vela_set_error("list.zip: arguments must be lists"); return 0; }
  pairs = (const vela_value**)malloc(n * sizeof *pairs);
  if (n && !pairs) { vela_set_error("out of memory"); return 0; }
  for (i = 0; i < n; ++i) {
    const vela_value* two[2];
    two[0] = vela_at(xs, i);
    two[1] = vela_at(ys, i);
    pairs[i] = vela_mk_tuple(two, 2);
  }
  out = vela_mk_list(pairs, n);
  free(pairs);
  return out;
}

VELA_FN(take) {
  const vela_value* xs = ARG(0);
  int64_t want;
  size_t n, i;
  const vela_value** keep;
  vela_value* out;

  if (!xs) { vela_set_error("list.take: first argument must be a list"); return 0; }
  want = vela_as_int(ARG(1));
  if (want < 0) want = 0;
  n = vela_len(xs);
  if ((size_t)want < n) n = (size_t)want;
  keep = (const vela_value**)malloc(n * sizeof *keep);
  if (n && !keep) { vela_set_error("out of memory"); return 0; }
  for (i = 0; i < n; ++i) keep[i] = vela_at(xs, i);
  out = vela_mk_list(keep, n);
  free(keep);
  return out;
}

/* ---------------- record ---------------- */

VELA_FN(entries) {
  const vela_value* r = ARG(0);
  size_t n, i;
  const vela_value** kv;
  vela_value* out;

  if (!r || vela_tag_of(r) != VELA_TAG_RECORD) {
    vela_set_error("record.entries: argument must be a Record");
    return 0;
  }
  n = vela_len(r);
  kv = (const vela_value**)malloc(n * sizeof *kv);
  if (n && !kv) { vela_set_error("out of memory"); return 0; }
  for (i = 0; i < n; ++i) {
    const char* name = 0;
    const vela_value* two[2];
    /* field_at 顺手把名字写进 name, 所以先取一次再建字符串 */
    const vela_value* val = vela_field_at(r, i, &name);
    two[0] = vela_mk_str(name ? name : "");
    two[1] = val ? val : vela_mk_nil();
    kv[i] = vela_mk_tuple(two, 2);
  }
  out = vela_mk_list(kv, n);
  free(kv);
  return out;
}

/* ---------------- string ---------------- */

VELA_FN(lower) {
  const char* s = vela_as_str(ARG(0));
  size_t n = vela_str_len(ARG(0));
  char* buf;
  size_t i;
  vela_value* out;

  if (!s) { vela_set_error("string.lower: not a string"); return 0; }
  buf = (char*)malloc(n + 1);
  if (!buf) { vela_set_error("out of memory"); return 0; }
  for (i = 0; i < n; ++i) {
    unsigned char c = (unsigned char)s[i];
    /* 只折叠 ASCII。UTF-8 的多字节部分原样留着 —— 按字节改会切坏码点。 */
    buf[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : (char)c;
  }
  buf[n] = 0;
  out = vela_mk_str_own(buf, n);
  return out;
}

/* 错误消息带上原文 —— 上层 json 会把这条消息直接透给用户, 只说 "not a number"
 * 的话看不出是哪一个字段坏了。 */
VELA_FN(parse_float) {
  const char* s = vela_as_str(ARG(0));
  char* end = 0;
  double v;
  size_t n;

  if (!s) { vela_set_error("not a string"); return 0; }
  n = vela_str_len(ARG(0));
  if (n == 0) return vela_err("empty string");

  /* strtod 走宿主的最短往返解析, 不会有"有效数字乘 10^k"那种双舍入。 */
  errno = 0;
  v = strtod(s, &end);
  if (end == s) {
    /* 带上原文: 上层 json 把这条消息直接透给用户, 只说 "not a number" 的话
     * 看不出是哪个字段坏了。 */
    char buf[256];
    snprintf(buf, sizeof buf, "not a number: \"%s\"", s);
    return vela_err(buf);
  }
  while (end && *end == ' ') ++end;
  if (end && *end != 0) {
    char buf[256];
    snprintf(buf, sizeof buf, "trailing characters: \"%s\"", end);
    return vela_err(buf);
  }
  /* 1e400 这类: strtod 给 HUGE_VAL 并置 ERANGE。不查的话会当成成功的 inf。 */
  if (errno == ERANGE && (v == HUGE_VAL || v == -HUGE_VAL))
    return vela_err("number out of double range");
  return vela_ok(vela_mk_float(v));
}
