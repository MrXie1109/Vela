/* fs.* 第二批: 追加、复制、改名、建目录、删目录、路径规范化、临时目录。
 *
 * 错误消息沿用内建那套 "<what>: <path> (<系统消息>)" —— 上层会把整条透给
 * 用户, 措辞一变用例就断言不上。
 *
 * 这些都有副作用, 一律同步执行, 不标 slow。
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
#define vela_mkdir(p) _mkdir(p)
#define vela_rmdir(p) _rmdir(p)
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define vela_mkdir(p) mkdir((p), 0777)
#define vela_rmdir(p) rmdir(p)
#endif

static vela_value* fail2(const char* what, const char* path) {
  char buf[512];
  snprintf(buf, sizeof buf, "%s: %s (%s)", what, path ? path : "",
           strerror(errno));
  return vela_err(buf);
}

/* ---------------- 追加 ---------------- */

VELA_FN(vela_fs_append_file) {
  const char* path = vela_as_str(ARG(0));
  const char* data = vela_as_str(ARG(1));
  size_t n = vela_str_len(ARG(1));
  FILE* f;
  if (!path || !*path) return vela_err("open failed: ");
  f = fopen(path, "ab");
  if (!f) return fail2("open failed", path);
  if (n && fwrite(data, 1, n, f) != n) {
    fclose(f);
    return fail2("write failed", path);
  }
  if (fclose(f) != 0) return fail2("close failed", path);
  return vela_ok(vela_mk_nil());
}

/* ---------------- 复制 ---------------- */

VELA_FN(vela_fs_copy) {
  const char* from = vela_as_str(ARG(0));
  const char* to = vela_as_str(ARG(1));
  FILE* in;
  FILE* out;
  char buf[64 * 1024];
  size_t got;
  char both[600];

  if (!from || !to) return vela_err("copy failed: ");
  in = fopen(from, "rb");
  if (!in) return fail2("copy failed", from);
  out = fopen(to, "wb");
  if (!out) { fclose(in); return fail2("copy failed", to); }
  while ((got = fread(buf, 1, sizeof buf, in)) > 0) {
    if (fwrite(buf, 1, got, out) != got) {
      fclose(in);
      fclose(out);
      snprintf(both, sizeof both, "%s -> %s", from, to);
      return fail2("copy failed", both);
    }
  }
  if (ferror(in)) {
    fclose(in);
    fclose(out);
    return fail2("copy failed", from);
  }
  fclose(in);
  if (fclose(out) != 0) {
    snprintf(both, sizeof both, "%s -> %s", from, to);
    return fail2("copy failed", both);
  }
  return vela_ok(vela_mk_nil());
}

/* ---------------- 改名 ---------------- */

VELA_FN(vela_fs_rename) {
  const char* from = vela_as_str(ARG(0));
  const char* to = vela_as_str(ARG(1));
  char both[600];
  if (!from || !to) return vela_err("rename failed: ");
  snprintf(both, sizeof both, "%s -> %s", from, to);
  if (rename(from, to) != 0) return fail2("rename failed", both);
  return vela_ok(vela_mk_nil());
}

/* ---------------- 目录 ---------------- */

VELA_FN(vela_fs_mkdir) {
  const char* path = vela_as_str(ARG(0));
  if (!path || !*path) return vela_err("mkdir failed: ");
  /* 已存在是 Err, 不是成功: mkdir 和 mkdir_all 的区别就在这儿 —— 前者
   * 要求"这次真的建出来了", 后者才是"确保它在"。 */
  if (vela_mkdir(path) != 0) return fail2("mkdir failed", path);
  return vela_ok(vela_mk_nil());
}

/* 逐级建。路径分隔符两种都认。 */
VELA_FN(vela_fs_mkdir_all) {
  const char* path = vela_as_str(ARG(0));
  char buf[1024];
  size_t i, n;
  if (!path || !*path) return vela_err("mkdir failed: ");
  n = strlen(path);
  if (n >= sizeof buf) return vela_err("mkdir failed: path too long");
  memcpy(buf, path, n + 1);
  for (i = 1; i <= n; ++i) {
    if (buf[i] == '/' || buf[i] == '\\' || buf[i] == 0) {
      char keep = buf[i];
      buf[i] = 0;
      if (vela_mkdir(buf) != 0 && errno != EEXIST) {
        /* Windows 上盘符 `C:` 单独 mkdir 会失败, 跳过它 */
        if (!(i == 2 && buf[1] == ':')) {
          buf[i] = keep;
          return fail2("mkdir failed", path);
        }
      }
      buf[i] = keep;
    }
  }
  return vela_ok(vela_mk_nil());
}

VELA_FN(vela_fs_remove_dir) {
  const char* path = vela_as_str(ARG(0));
  if (!path || !*path) return vela_err("remove_dir failed: ");
  if (vela_rmdir(path) != 0) return fail2("remove_dir failed", path);
  return vela_ok(vela_mk_nil());
}

/* ---------------- 路径 ---------------- */

/* 把相对路径里 `.` / `..` / 重复分隔符理掉, 不碰磁盘。 */
VELA_FN(vela_fs_canonicalize) {
  const char* path = vela_as_str(ARG(0));
  char buf[1024];
  char out[1024];
  size_t n, i = 0, o = 0;
  int abs_path;

  if (!path || !*path) return vela_err("canonicalize failed: ");
  /* 路径必须存在 —— canonicalize 的语义是"这个文件的规范路径", 不存在的
   * 东西没有规范路径可给。只在内存里理 . 和 .. 是不够的。 */
  {
    struct stat probe;
    if (stat(path, &probe) != 0) return fail2("canonicalize failed", path);
  }
  n = strlen(path);
  if (n >= sizeof buf) return vela_err("canonicalize failed: path too long");
  memcpy(buf, path, n + 1);

  abs_path = (buf[0] == '/') || (buf[0] == '\\') ||
             (n >= 2 && buf[1] == ':');   /* C: 也算绝对 */
  if (!abs_path) {
    char cwd[512];
#if defined(_WIN32)
    if (!_getcwd(cwd, sizeof cwd)) return fail2("canonicalize failed", path);
#else
    if (!getcwd(cwd, sizeof cwd)) return fail2("canonicalize failed", path);
#endif
    o = (size_t)snprintf(out, sizeof out, "%s", cwd);
    for (i = 0; out[i]; ++i)
      if (out[i] == '\\') out[i] = '/';
    i = 0;
  }

  while (buf[i]) {
    size_t start;
    while (buf[i] == '/' || buf[i] == '\\') ++i;
    start = i;
    while (buf[i] && buf[i] != '/' && buf[i] != '\\') ++i;
    if (i == start) break;
    {
      size_t len = i - start;
      if (len == 1 && buf[start] == '.') continue;
      if (len == 2 && buf[start] == '.' && buf[start + 1] == '.') {
        while (o > 0 && out[o - 1] != '/') --o;
        if (o > 0) --o;
        continue;
      }
      if (o > 0 && out[o - 1] != '/') out[o++] = '/';
      if (o + len + 1 >= sizeof out)
        return vela_err("canonicalize failed: path too long");
      memcpy(out + o, buf + start, len);
      o += len;
    }
  }
  out[o] = 0;
  if (o == 0) { out[0] = '/'; out[1] = 0; }
  /* 签名是 Ok(Str) | Err(Str), 不是裸 Str —— 忘了包这一层的话, match 会
   * 一个分支都对不上, 报的却是"没有分支匹配"。 */
  return vela_ok(vela_mk_str(out));
}

/* 在系统临时目录下建一个唯一子目录, 返回它的路径。 */
VELA_FN(vela_fs_mkdtemp) {
  const char* prefix = vela_as_str(ARG(0));
  char tmpl[1024];
  char dir[512];

#if defined(_WIN32)
  DWORD n = GetTempPathA((DWORD)sizeof dir, dir);
  if (n == 0 || n > sizeof dir) return vela_err("mkdtemp failed");
#else
  const char* t = getenv("TMPDIR");
  snprintf(dir, sizeof dir, "%s", (t && *t) ? t : "/tmp");
#endif
  {
    size_t d = strlen(dir);
    while (d > 0 && (dir[d - 1] == '/' || dir[d - 1] == '\\')) dir[--d] = 0;
  }
  snprintf(tmpl, sizeof tmpl, "%s/%sXXXXXX", dir,
           (prefix && *prefix) ? prefix : "vela");

#if defined(_WIN32)
  {
    /* Windows 没有 mkdtemp: 摇一个名字再 mkdir, 撞了就重来。 */
    /* 加一个进程内计数器: GetTickCount 只有 15.6ms 精度, 连着调两次一模一样,
     * 名字就撞了。单纯靠"撞了就重试"也不行 —— 那要靠 mkdir 失败来发现,
     * 而这里的重试循环本来就会往前推 tries, 关键在于起点必须有变化。 */
    static unsigned counter = 0;
    unsigned seed = (unsigned)GetTickCount() ^ (++counter * 2654435761u);
    int tries;
    for (tries = 0; tries < 1000; ++tries) {
      size_t len = strlen(tmpl);
      unsigned v = seed + (unsigned)tries * 40503u;
      char name[16];
      snprintf(name, sizeof name, "%08x", v);
      memcpy(tmpl + len - 6, name, 6);
      if (vela_mkdir(tmpl) == 0) goto ok;
      if (errno != EEXIST) return fail2("mkdtemp failed", tmpl);
    }
    return vela_err("mkdtemp failed: no free name");
  }
#else
  {
    char* got = mkdtemp(tmpl);
    if (!got) return fail2("mkdtemp failed", tmpl);
    goto ok;
  }
#endif
ok:
  {
    size_t k;
    for (k = 0; tmpl[k]; ++k)
      if (tmpl[k] == '\\') tmpl[k] = '/';
  }
  return vela_ok(vela_mk_str(tmpl));
}

/* ---------------- 递归删除 ---------------- */

/* 目录里的直接子项。调用方负责 free 每一项和数组本身。 */
static int list_names(const char* dir, char*** out, size_t* count) {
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
        char** bigger = (char**)realloc(names, cap * 2 * sizeof *names);
        if (!bigger) { while (n) free(names[--n]); free(names); FindClose(h); return -1; }
        names = bigger;
        cap *= 2;
      }
      names[n] = (char*)malloc(strlen(nm) + 1);
      if (!names[n]) { while (n) free(names[--n]); free(names); FindClose(h); return -1; }
      strcpy(names[n], nm);
      ++n;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    *out = names;
    *count = n;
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
        char** bigger = (char**)realloc(names, cap * 2 * sizeof *names);
        if (!bigger) { while (n) free(names[--n]); free(names); closedir(d); return -1; }
        names = bigger;
        cap *= 2;
      }
      names[n] = (char*)malloc(strlen(nm) + 1);
      if (!names[n]) { while (n) free(names[--n]); free(names); closedir(d); return -1; }
      strcpy(names[n], nm);
      ++n;
    }
    closedir(d);
    *out = names;
    *count = n;
    return 0;
  }
#endif
}

/* 递归删。返回 0 成功。 */
static int remove_tree(const char* path) {
  struct stat st;
  char** names;
  size_t n, i;

  if (stat(path, &st) != 0) return errno == ENOENT ? 0 : -1;
#if defined(_WIN32)
  if (!(st.st_mode & _S_IFDIR)) return remove(path);
#else
  if (!S_ISDIR(st.st_mode)) return remove(path);
#endif

  if (list_names(path, &names, &n) != 0) return -1;
  for (i = 0; i < n; ++i) {
    char child[1024];
    snprintf(child, sizeof child, "%s/%s", path, names[i]);
    if (remove_tree(child) != 0) {
      size_t k;
      for (k = i; k < n; ++k) free(names[k]);
      free(names);
      return -1;
    }
    free(names[i]);
  }
  free(names);
  return vela_rmdir(path);
}

VELA_FN(vela_fs_remove_dir_all) {
  const char* path = vela_as_str(ARG(0));
  if (!path || !*path) return vela_err("remove_dir_all failed: ");
  if (remove_tree(path) != 0) return fail2("remove_dir_all failed", path);
  return vela_ok(vela_mk_nil());
}
