/* fs.* 第三批: 列目录、遍历、按行读写、元数据。
 *
 * 这一批都需要读目录, 所以共用 fs2.c 里的 list_names —— 它在那边是 static,
 * 这里重新写一份会重复; 改成在头文件里暴露一个内部声明。
 */

#include "vela.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <sys/stat.h>
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

static vela_value* gfail(const char* what, const char* path) {
  char buf[512];
  snprintf(buf, sizeof buf, "%s: %s (%s)", what, path ? path : "",
           strerror(errno));
  return vela_err(buf);
}

/* 目录里的直接子项名, 已排序。调用方 free 每一项和数组。 */
static int names_in(const char* dir, char*** out, size_t* count) {
  *out = 0;
  *count = 0;
#if defined(_WIN32)
  {
    char pat[1024];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    size_t cap = 16, n = 0;
    char** names;
    snprintf(pat, sizeof pat, "%s/*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    names = (char**)malloc(cap * sizeof *names);
    if (!names) { FindClose(h); return -1; }
    do {
      const char* nm = fd.cFileName;
      if (strcmp(nm, ".") == 0 || strcmp(nm, "..") == 0) continue;
      if (n == cap) {
        char** b = (char**)realloc(names, cap * 2 * sizeof *names);
        if (!b) { while (n) free(names[--n]); free(names); FindClose(h); return -1; }
        names = b; cap *= 2;
      }
      names[n] = (char*)malloc(strlen(nm) + 1);
      if (!names[n]) { while (n) free(names[--n]); free(names); FindClose(h); return -1; }
      strcpy(names[n], nm);
      ++n;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    *out = names; *count = n;
    return 0;
  }
#else
  {
    DIR* d = opendir(dir);
    struct dirent* e;
    size_t cap = 16, n = 0;
    char** names;
    if (!d) return 0;
    names = (char**)malloc(cap * sizeof *names);
    if (!names) { closedir(d); return -1; }
    while ((e = readdir(d)) != 0) {
      const char* nm = e->d_name;
      if (strcmp(nm, ".") == 0 || strcmp(nm, "..") == 0) continue;
      if (n == cap) {
        char** b = (char**)realloc(names, cap * 2 * sizeof *names);
        if (!b) { while (n) free(names[--n]); free(names); closedir(d); return -1; }
        names = b; cap *= 2;
      }
      names[n] = (char*)malloc(strlen(nm) + 1);
      if (!names[n]) { while (n) free(names[--n]); free(names); closedir(d); return -1; }
      strcpy(names[n], nm);
      ++n;
    }
    closedir(d);
    *out = names; *count = n;
    return 0;
  }
#endif
}

static int cmp_str(const void* a, const void* b) {
  return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static int is_dir_path(const char* p) {
  struct stat st;
  if (stat(p, &st) != 0) return 0;
#if defined(_WIN32)
  return (st.st_mode & _S_IFDIR) != 0;
#else
  return S_ISDIR(st.st_mode);
#endif
}

/* ---------------- list_dir ---------------- */

VELA_FN(vela_fs_list_dir) {
  const char* path = vela_as_str(ARG(0));
  char** names;
  size_t n, i;
  const vela_value** items;
  vela_value* out;

  if (!path || !*path) return vela_err("open failed: ");
  if (!is_dir_path(path)) return gfail("open failed", path);
  if (names_in(path, &names, &n) != 0) { vela_set_error("out of memory"); return 0; }

  /* 排序: 目录顺序由文件系统决定, 不同机器上不一样, 用例没法断言。 */
  if (n > 1) qsort(names, n, sizeof *names, cmp_str);

  items = (const vela_value**)malloc(n * sizeof *items);
  if (n && !items) {
    for (i = 0; i < n; ++i) free(names[i]);
    free(names);
    vela_set_error("out of memory");
    return 0;
  }
  for (i = 0; i < n; ++i) {
    items[i] = vela_mk_str(names[i]);
    free(names[i]);
  }
  free(names);
  out = vela_ok(vela_mk_list(items, n));
  free(items);
  return out;
}

/* ---------------- walk ---------------- */

typedef struct {
  const vela_value** items;
  size_t n, cap;
  int oom;
} Acc;

static void acc_push(Acc* a, const char* s) {
  if (a->oom) return;
  if (a->n == a->cap) {
    size_t nc = a->cap ? a->cap * 2 : 32;
    const vela_value** b =
        (const vela_value**)realloc((void*)a->items, nc * sizeof *b);
    if (!b) { a->oom = 1; return; }
    a->items = b;
    a->cap = nc;
  }
  a->items[a->n++] = vela_mk_str(s);
}

/* base 是调用方传进来那个根路径; 结果去掉它, 只留相对部分 —— 调用方手里
 * 已经有根了, 每条都重复一遍前缀只是噪音。 */
static void walk_into(Acc* a, const char* dir, size_t base) {
  char** names;
  size_t n, i;
  if (a->oom) return;
  if (names_in(dir, &names, &n) != 0) { a->oom = 1; return; }
  if (n > 1) qsort(names, n, sizeof *names, cmp_str);
  for (i = 0; i < n; ++i) {
    char child[1024];
    snprintf(child, sizeof child, "%s/%s", dir, names[i]);
    /* 只列文件。目录本身不进结果 —— 调用方要的是"有哪些文件", 目录已经
     * 体现在路径里了, 再单独列一遍只会让结果里一半是重复信息。 */
    if (is_dir_path(child)) walk_into(a, child, base);
    else acc_push(a, child + base);
    free(names[i]);
  }
  free(names);
}

VELA_FN(vela_fs_walk) {
  const char* path = vela_as_str(ARG(0));
  Acc a;
  vela_value* out;

  if (!path || !*path) return vela_err("open failed: ");
  if (!is_dir_path(path)) return gfail("open failed", path);
  a.items = 0; a.n = 0; a.cap = 0; a.oom = 0;
  {
    size_t base = strlen(path);
    /* 补一个分隔符的长度, 结果里不该以 / 开头 */
    while (base > 0 && (path[base - 1] == '/' || path[base - 1] == '\\')) --base;
    walk_into(&a, path, base + 1);
  }
  if (a.oom) {
    size_t k;
    for (k = 0; k < a.n; ++k) free((void*)a.items[k]);
    free((void*)a.items);
    vela_set_error("out of memory");
    return 0;
  }
  out = vela_ok(vela_mk_list(a.items, a.n));
  free((void*)a.items);
  return out;
}

/* ---------------- 按行 ---------------- */

VELA_FN(vela_fs_read_lines) {
  const char* path = vela_as_str(ARG(0));
  FILE* f;
  char* line = 0;
  size_t cap = 0;
  ssize_t got;
  Acc a;
  vela_value* out;

  if (!path || !*path) return vela_err("open failed: ");
  f = fopen(path, "rb");
  if (!f) return gfail("open failed", path);
  a.items = 0; a.n = 0; a.cap = 0; a.oom = 0;
  for (;;) {
    char* tmp;
    size_t len;
    got = -1;
    /* 自己实现按行读: getline 不在 C11 里, Windows 上没有。 */
    {
      int ch;
      len = 0;
      for (;;) {
        ch = fgetc(f);
        if (ch == EOF) break;
        if (len + 2 > cap) {
          char* b = (char*)realloc(line, cap ? cap * 2 : 256);
          if (!b) { a.oom = 1; break; }
          line = b;
          cap = cap ? cap * 2 : 256;
        }
        if (ch == '\n') break;
        if (ch != '\r') line[len++] = (char)ch;
      }
      if (a.oom) break;
      if (ch == EOF && len == 0) { got = -1; break; }
      got = (ssize_t)len;
    }
    (void)got;
    if (!line) { line = (char*)malloc(1); if (!line) { a.oom = 1; break; } cap = 1; }
    tmp = (char*)malloc(len + 1);
    if (!tmp) { a.oom = 1; break; }
    memcpy(tmp, line, len);
    tmp[len] = 0;
    acc_push(&a, tmp);
    free(tmp);
  }
  free(line);
  fclose(f);
  if (a.oom) {
    size_t k;
    for (k = 0; k < a.n; ++k) free((void*)a.items[k]);
    free((void*)a.items);
    vela_set_error("out of memory");
    return 0;
  }
  out = vela_ok(vela_mk_list(a.items, a.n));
  free((void*)a.items);
  return out;
}

VELA_FN(vela_fs_write_lines) {
  const char* path = vela_as_str(ARG(0));
  const vela_value* xs = ARG(1);
  FILE* f;
  size_t n, i;

  if (!path || !*path) return vela_err("open failed: ");
  f = fopen(path, "wb");
  if (!f) return gfail("open failed", path);
  n = vela_len(xs);
  for (i = 0; i < n; ++i) {
    const vela_value* v = vela_at(xs, i);
    const char* s = v ? vela_str(v) : "";
    size_t len = v ? vela_str_len(v) : 0;
    if (len && fwrite(s, 1, len, f) != len) {
      fclose(f);
      return gfail("write failed", path);
    }
    if (fputc('\n', f) == EOF) {
      fclose(f);
      return gfail("write failed", path);
    }
  }
  if (fclose(f) != 0) return gfail("close failed", path);
  return vela_ok(vela_mk_nil());
}

/* ---------------- metadata ---------------- */

VELA_FN(vela_fs_metadata) {
  const char* path = vela_as_str(ARG(0));
  struct stat st;
  const char* names[4];
  const vela_value* vals[4];
  vela_value* rec;

  if (!path || !*path) return vela_err("stat failed: ");
  if (stat(path, &st) != 0) return gfail("stat failed", path);

  names[0] = "size";
  names[1] = "is_file";
  names[2] = "is_dir";
  names[3] = "mtime_ms";
#if defined(_WIN32)
  vals[0] = vela_mk_int((int64_t)st.st_size);
  vals[1] = vela_mk_bool((st.st_mode & _S_IFREG) != 0);
  vals[2] = vela_mk_bool((st.st_mode & _S_IFDIR) != 0);
#else
  vals[0] = vela_mk_int((int64_t)st.st_size);
  vals[1] = vela_mk_bool(S_ISREG(st.st_mode));
  vals[2] = vela_mk_bool(S_ISDIR(st.st_mode));
#endif
  vals[3] = vela_mk_int((int64_t)st.st_mtime * 1000);

  rec = vela_mk_record(names, vals, 4);
  return vela_ok(rec);
}
