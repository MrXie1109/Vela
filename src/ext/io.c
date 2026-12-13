/* io.* —— 标准流。
 *
 * 内建版把 write 走 io_ordered (有序通道, 保证 print 的先后不被打乱)。
 * 外部函数在这里是同步的, 反而更简单: 调用返回时字节已经写出去了, 顺序
 * 天然正确。代价是它占住调用者, 不再和别的输出重叠 —— 这本来也不该重叠。
 *
 * read_line 用 fgets 加一个可增长缓冲, 而不是 getline(3) —— 后者不在 C11 里,
 * Windows 上也没有。
 */

#include "vela.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

VELA_FN(vela_io_write) {
  const char* s = vela_as_str(ARG(0));
  size_t n = vela_str_len(ARG(0));
  if (n && fwrite(s, 1, n, stdout) != n) {
    vela_set_error("write failed");
    return 0;
  }
  return vela_mk_nil();
}

VELA_FN(vela_io_write_err) {
  const char* s = vela_as_str(ARG(0));
  size_t n = vela_str_len(ARG(0));
  if (n && fwrite(s, 1, n, stderr) != n) {
    vela_set_error("write failed");
    return 0;
  }
  return vela_mk_nil();
}

VELA_FN(vela_io_flush) {
  fflush(stdout);
  fflush(stderr);
  return vela_mk_nil();
}

/* 读一行, 去掉结尾的换行。EOF 给 Err("eof") —— 和 getline 那个版本一致:
 * 读到东西但没换行也算成功, 空读到才叫 eof。 */
VELA_FN(vela_io_read_line) {
  char* buf;
  size_t cap = 256, len = 0;
  int ch = EOF;
  vela_value* out;

  buf = (char*)malloc(cap);
  if (!buf) { vela_set_error("out of memory"); return 0; }

  for (;;) {
    ch = fgetc(stdin);
    if (ch == EOF) break;
    if (len + 1 >= cap) {
      char* bigger = (char*)realloc(buf, cap * 2);
      if (!bigger) { free(buf); vela_set_error("out of memory"); return 0; }
      buf = bigger;
      cap *= 2;
    }
    if (ch == '\n') break;
    if (ch != '\r') buf[len++] = (char)ch;   /* CRLF 也只留 \n 的语义 */
  }
  if (ch == EOF && len == 0) {
    free(buf);
    return vela_err("eof");
  }
  out = vela_ok(vela_mk_str_n(buf, len));
  free(buf);
  return out;
}

VELA_FN(vela_io_read_all) {
  char* buf;
  size_t cap = 64 * 1024, len = 0;
  vela_value* out;

  buf = (char*)malloc(cap);
  if (!buf) { vela_set_error("out of memory"); return 0; }
  for (;;) {
    size_t got;
    if (len == cap) {
      char* bigger = (char*)realloc(buf, cap * 2);
      if (!bigger) { free(buf); vela_set_error("out of memory"); return 0; }
      buf = bigger;
      cap *= 2;
    }
    got = fread(buf + len, 1, cap - len, stdin);
    len += got;
    if (got == 0) break;
  }
  if (ferror(stdin)) {
    free(buf);
    return vela_err("read failed");
  }
  if (len == 0) {
    free(buf);
    return vela_err("eof");
  }
  out = vela_ok(vela_mk_str_n(buf, len));
  free(buf);
  return out;
}
