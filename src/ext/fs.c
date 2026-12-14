/* fs.* —— 文件系统。第一批: 读、写、删、存在性、两个路径查询。
 *
 * 和内建版本的差别只有一处: 内建把 read_file 扔到 io_parallel 上跑 (异步,
 * 大文件不占调度器), 外部函数是同步的, 会占住。结果一样, 只是慢一点。
 *
 * write_file / remove_file 有副作用。它们**不标 slow** —— 标了就会扔到 worker
 * 线程, 两个写的先后顺序就没了。有副作用的调用必须留在原地同步跑。
 */

#include "vela.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <sys/stat.h>
#include <windows.h>
#define vela_getcwd _getcwd
#else
#include <sys/stat.h>
#include <unistd.h>
#define vela_getcwd getcwd
#endif

/* 错误消息的写法和内建版一字不差: "<what> failed: <path>"。
 * 不去拼 strerror —— 用户看到的是路径够不够, 不需要先翻译一遍 "No such file
 * or directory"; 而且那条消息在各平台的措辞还不一样, 会让用例没法断言。 */
static vela_value* io_err(const char* what, const char* path) {
  char buf[512];
  snprintf(buf, sizeof buf, "%s failed: %s", what, (path && *path) ? path : "");
  return vela_err(buf);
}

VELA_FN(vela_fs_exists) {
  const char* path = vela_as_str(ARG(0));
  struct stat st;
  if (!path || !*path) return vela_mk_bool(0);
  return vela_mk_bool(stat(path, &st) == 0);
}

VELA_FN(vela_fs_read_file) {
  const char* path = vela_as_str(ARG(0));
  FILE* f;
  char* buf;
  size_t cap, len;
  vela_value* out;

  if (!path || !*path) return vela_err("open failed: ");

  f = fopen(path, "rb");
  if (!f) return io_err("open", path);

  cap = 64 * 1024;
  len = 0;
  buf = (char*)malloc(cap);
  if (!buf) { fclose(f); return vela_err("out of memory"); }
  for (;;) {
    size_t got;
    if (len == cap) {
      char* bigger = (char*)realloc(buf, cap * 2);
      if (!bigger) { free(buf); fclose(f); return vela_err("out of memory"); }
      buf = bigger;
      cap *= 2;
    }
    got = fread(buf + len, 1, cap - len, f);
    len += got;
    if (got == 0) break;
  }
  if (ferror(f)) {
    free(buf);
    fclose(f);
    return io_err("read", path);
  }
  fclose(f);
  out = vela_ok(vela_mk_str_n(buf, len));
  free(buf);
  return out;
}

VELA_FN(vela_fs_write_file) {
  const char* path = vela_as_str(ARG(0));
  size_t n = vela_str_len(ARG(1));
  const char* data = vela_as_str(ARG(1));
  FILE* f;

  if (!path || !*path) return vela_err("open failed: ");
  f = fopen(path, "wb");
  if (!f) return io_err("open", path);
  if (n && fwrite(data, 1, n, f) != n) {
    fclose(f);
    return io_err("write", path);
  }
  if (fclose(f) != 0) return io_err("close", path);
  return vela_ok(vela_mk_nil());
}

VELA_FN(vela_fs_remove_file) {
  const char* path = vela_as_str(ARG(0));
  if (!path || !*path) return vela_err("remove failed: ");
  if (remove(path) != 0) return io_err("remove", path);
  return vela_ok(vela_mk_nil());
}

VELA_FN(vela_fs_cwd) {
  char buf[4096];
  size_t i;
  if (!vela_getcwd(buf, sizeof buf)) return vela_mk_str("");
  /* 统一成 / —— 语言里只有一种分隔符, 用户拿它去拼路径不用想平台。 */
  for (i = 0; buf[i]; ++i)
    if (buf[i] == '\\') buf[i] = '/';
  return vela_mk_str(buf);
}

VELA_FN(vela_fs_temp_dir) {
#if defined(_WIN32)
  char buf[MAX_PATH + 1];
  DWORD n = GetTempPathA((DWORD)sizeof buf, buf);
  if (n == 0 || n > sizeof buf) return vela_mk_str("");
  if (n > 0 && (buf[n - 1] == '\\' || buf[n - 1] == '/')) buf[n - 1] = 0;
  {
    size_t i;
    for (i = 0; buf[i]; ++i)
      if (buf[i] == '\\') buf[i] = '/';
  }
  return vela_mk_str(buf);
#else
  const char* t = getenv("TMPDIR");
  if (t && *t) return vela_mk_str(t);
  return vela_mk_str("/tmp");
#endif
}

/* ---------------- Bytes 版本: 二进制读写 ---------------- */

VELA_FN(vela_fs_read_bytes) {
  const char* path = vela_as_str(ARG(0));
  FILE* f;
  char* buf;
  size_t cap, len;
  vela_value* out;

  if (!path || !*path) return vela_err("open failed: ");
  f = fopen(path, "rb");
  if (!f) return io_err("open", path);

  cap = 64 * 1024;
  len = 0;
  buf = (char*)malloc(cap);
  if (!buf) { fclose(f); return vela_err("out of memory"); }
  for (;;) {
    size_t got;
    if (len == cap) {
      char* bigger = (char*)realloc(buf, cap * 2);
      if (!bigger) { free(buf); fclose(f); return vela_err("out of memory"); }
      buf = bigger;
      cap *= 2;
    }
    got = fread(buf + len, 1, cap - len, f);
    len += got;
    if (got == 0) break;
  }
  if (ferror(f)) {
    free(buf);
    fclose(f);
    return io_err("read", path);
  }
  fclose(f);
  out = vela_ok(vela_mk_bytes(buf, len));
  free(buf);
  return out;
}

VELA_FN(vela_fs_write_bytes) {
  const char* path = vela_as_str(ARG(0));
  const vela_value* b = ARG(1);
  const char* data;
  size_t n;
  FILE* f;

  if (!path || !*path) return vela_err("open failed: ");
  if (vela_tag_of(b) != VELA_TAG_BYTES)
    return vela_err("write_bytes expects Bytes");
  data = vela_bytes_data(b);
  n = vela_bytes_len(b);
  f = fopen(path, "wb");
  if (!f) return io_err("open", path);
  if (n && fwrite(data, 1, n, f) != n) {
    fclose(f);
    return io_err("write", path);
  }
  if (fclose(f) != 0) return io_err("close", path);
  return vela_ok(vela_mk_nil());
}

VELA_FN(vela_fs_append_bytes) {
  const char* path = vela_as_str(ARG(0));
  const vela_value* b = ARG(1);
  const char* data;
  size_t n;
  FILE* f;

  if (!path || !*path) return vela_err("open failed: ");
  if (vela_tag_of(b) != VELA_TAG_BYTES)
    return vela_err("append_bytes expects Bytes");
  data = vela_bytes_data(b);
  n = vela_bytes_len(b);
  f = fopen(path, "ab");
  if (!f) return io_err("open", path);
  if (n && fwrite(data, 1, n, f) != n) {
    fclose(f);
    return io_err("write", path);
  }
  if (fclose(f) != 0) return io_err("close", path);
  return vela_ok(vela_mk_nil());
}
