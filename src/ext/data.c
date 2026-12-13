/* record.entries 和 string.parse_float。
 *
 * zip / take / lower 本来也在这儿, 后来搬回 Vela 源码了 —— 它们是纯数据搬运,
 * 写在库里反而丢了 'T 的对应关系 (C 侧的返回类型只能是 Any)。留在这里的
 * 这两个各有一个非它不可的理由:
 *
 *   entries   要按索引读 Record 的字段名, 语言层没有这个操作
 *   parse_float 要用宿主的 strtod —— 手写的十进制解析做不出正确的舍入
 */

#include "vela.h"

#include <errno.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- list ---------------- */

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
