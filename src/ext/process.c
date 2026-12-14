/* process.* —— 执行外部命令并捕获输出。
 *
 * 入口只有一个:
 *   vela_process_run(argv_list, cwd, env_map, timeout_ms)
 *     -> Ok((status, stdout, stderr)) | Err(Str)
 *
 * argv_list 是 List(Str), 第一个元素是可执行文件, 不经过 shell (要 shell 语义
 * 由 Vela 侧的 process.shell 拼 cmd /C 或 /bin/sh -c)。cwd 为空串表示继承;
 * env_map 的键值覆盖/追加在继承的环境之上; timeout_ms <= 0 表示不限时, 正数
 * 是毫秒预算, 超时会杀掉直接子进程并返回 Err("timeout after N ms")。
 *
 * 实现要点:
 *   - Windows 用 CreateProcessW + 匿名管道。父进程用 PeekNamedPipe 非阻塞地
 *     轮询 stdout/stderr, 避免子进程写满管道互相卡死。命令行为空时直接给
 *     cmd /C 用, 其它可执行文件按 Windows 引号规则转义参数。
 *   - 环境块是宽字符、按名字大小写不敏感排序, 先复制当前环境, 再被 env_map
 *     覆盖/追加。env_map 为空时传 NULL 让 CreateProcess 直接继承。
 *   - POSIX 用 fork/execvp + 两根管道, 父进程 poll 读两端, waitpid WNOHANG
 *     收尸, 超时 kill(SIGKILL)。
 *   - 超时后不再等孙子进程继承的管道, 直接关闭读端返回, 防止测试挂住。
 *   - 输出按 UTF-8 字节原样交回 Vela (不做本地代码页转换)。
 */

#include "vela.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

/* VELA_DEFINE_API() 只在 math.c 写一次, 这里和别的 ext 文件一样共用函数表。 */

/* ---------------- 小工具 ---------------- */

typedef struct {
  char* p;
  size_t n;
  size_t cap;
} buf_t;

static int buf_add(buf_t* b, const char* d, size_t n) {
  if (n == 0) return 0;
  if (b->n + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 256;
    char* np;
    while (nc < b->n + n + 1) nc *= 2;
    np = (char*)realloc(b->p, nc);
    if (!np) return -1;
    b->p = np;
    b->cap = nc;
  }
  memcpy(b->p + b->n, d, n);
  b->n += n;
  b->p[b->n] = 0;
  return 0;
}

static void buf_free(buf_t* b) {
  free(b->p);
  b->p = 0;
  b->n = 0;
  b->cap = 0;
}

static vela_value* make_result(int64_t status, const char* out, size_t on,
                               const char* err, size_t en) {
  const char* names[3];
  const vela_value* vals[3];
  names[0] = "status";
  names[1] = "stdout";
  names[2] = "stderr";
  vals[0] = vela_mk_int(status);
  vals[1] = vela_mk_str_n(out ? out : "", on);
  vals[2] = vela_mk_str_n(err ? err : "", en);
  return vela_ok(vela_mk_record(names, vals, 3));
}

static vela_value* timeout_err(int64_t ms) {
  char m[80];
  snprintf(m, sizeof m, "timeout after %lld ms", (long long)ms);
  return vela_err(m);
}

/* 取第 i 个 Str 参数; 返回 1 成功, 0 表示下标越界或类型不对。 */
static int arg_str(const vela_value** argv, size_t argc, size_t i,
                   const char** s, size_t* n) {
  const vela_value* v;
  if (i >= argc) return 0;
  v = vela_arg(argv, argc, i);
  if (!v || vela_tag_of(v) != VELA_TAG_STR) return 0;
  *s = vela_as_str(v);
  *n = vela_str_len(v);
  return 1;
}

#if defined(_WIN32)

/* ---------------- Windows ---------------- */

typedef struct {
  wchar_t* p;
  size_t n;
  size_t cap;
} wbuf_t;

static int wbuf_add(wbuf_t* b, const wchar_t* d, size_t n) {
  if (n == 0) return 0;
  if (b->n + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 128;
    wchar_t* np;
    while (nc < b->n + n + 1) nc *= 2;
    np = (wchar_t*)realloc(b->p, nc * sizeof(wchar_t));
    if (!np) return -1;
    b->p = np;
    b->cap = nc;
  }
  memcpy(b->p + b->n, d, n * sizeof(wchar_t));
  b->n += n;
  b->p[b->n] = 0;
  return 0;
}

static int wbuf_addc(wbuf_t* b, wchar_t c) { return wbuf_add(b, &c, 1); }

static int wbuf_adds(wbuf_t* b, const wchar_t* s) {
  return wbuf_add(b, s, wcslen(s));
}

static void wbuf_free(wbuf_t* b) {
  free(b->p);
  b->p = 0;
  b->n = 0;
  b->cap = 0;
}

static wchar_t* w_from_utf8(const char* s, size_t n) {
  int wn;
  wchar_t* w;
  if (n > 0x7fffffff) return 0;
  wn = MultiByteToWideChar(CP_UTF8, 0, s, (int)n, 0, 0);
  if (wn <= 0 && n > 0) return 0;
  w = (wchar_t*)malloc(((size_t)wn + 1) * sizeof(wchar_t));
  if (!w) return 0;
  if (wn > 0 && MultiByteToWideChar(CP_UTF8, 0, s, (int)n, w, wn) != wn) {
    free(w);
    return 0;
  }
  w[wn] = 0;
  return w;
}

static wchar_t* w_dup(const wchar_t* s) {
  size_t n = wcslen(s);
  wchar_t* d = (wchar_t*)malloc((n + 1) * sizeof(wchar_t));
  if (!d) return 0;
  memcpy(d, s, (n + 1) * sizeof(wchar_t));
  return d;
}

/* 按 Windows 命令行规则给一个参数加引号。 */
static int quote_arg(wbuf_t* b, const wchar_t* arg) {
  const wchar_t* p;
  int need = (*arg == 0);
  size_t bs = 0;
  for (p = arg; *p; ++p) {
    if (*p == L' ' || *p == L'\t' || *p == L'"') need = 1;
  }
  if (!need) return wbuf_adds(b, arg);
  if (wbuf_addc(b, L'"') != 0) return -1;
  for (p = arg;; ++p) {
    if (*p == L'\\') {
      bs++;
    } else if (*p == L'"') {
      size_t k;
      for (k = 0; k < 2 * bs + 1; ++k)
        if (wbuf_addc(b, L'\\') != 0) return -1;
      if (wbuf_addc(b, L'"') != 0) return -1;
      bs = 0;
    } else if (*p == 0) {
      size_t k;
      for (k = 0; k < 2 * bs; ++k)
        if (wbuf_addc(b, L'\\') != 0) return -1;
      break;
    } else {
      size_t k;
      for (k = 0; k < bs; ++k)
        if (wbuf_addc(b, L'\\') != 0) return -1;
      bs = 0;
      if (wbuf_addc(b, *p) != 0) return -1;
    }
  }
  return wbuf_addc(b, L'"');
}

static int env_cmp(const void* a, const void* b) {
  const wchar_t* sa = *(const wchar_t* const*)a;
  const wchar_t* sb = *(const wchar_t* const*)b;
  return _wcsicmp(sa, sb);
}

/* 把 Vela Map(Str, Str) 与当前进程环境合并成 CreateProcessW 要的宽字符块。
 * env 为空表时返回 NULL (让 CreateProcess 继承), 成功时 *out 由调用方 free。 */
static int build_env_block(const vela_value* env, wchar_t** out,
                           char* errbuf, size_t errcap) {
  size_t on = vela_len(env), i, cap = 0, cnt = 0, j;
  wchar_t** items = 0;
  wchar_t** ov = 0;
  wchar_t* cur = 0;
  wchar_t* block = 0;
  size_t total = 0;

  *out = 0;
  if (on == 0) return 0;

  ov = (wchar_t**)calloc(on, sizeof(wchar_t*));
  if (!ov) { snprintf(errbuf, errcap, "out of memory"); return -1; }

  for (i = 0; i < on; ++i) {
    const vela_value* kv = 0;
    const vela_value* vv = vela_map_entry(env, i, &kv);
    const char* ks;
    const char* vs;
    size_t kn, vn;
    wchar_t* wk;
    wchar_t* wv;
    wchar_t* line;
    size_t m;

    if (!kv || !vv || vela_tag_of(kv) != VELA_TAG_STR ||
        vela_tag_of(vv) != VELA_TAG_STR) {
      snprintf(errbuf, errcap, "env must be Map(Str, Str)");
      goto fail;
    }
    ks = vela_as_str(kv);
    vs = vela_as_str(vv);
    kn = vela_str_len(kv);
    vn = vela_str_len(vv);
    if (kn == 0 || memchr(ks, '=', kn) != 0) {
      snprintf(errbuf, errcap, "env: invalid variable name");
      goto fail;
    }
    wk = w_from_utf8(ks, kn);
    wv = w_from_utf8(vs, vn);
    if (!wk || !wv) {
      free(wk);
      free(wv);
      snprintf(errbuf, errcap, "env: invalid UTF-8");
      goto fail;
    }
    line = (wchar_t*)malloc((kn + 1 + vn + 1) * sizeof(wchar_t));
    if (!line) {
      free(wk);
      free(wv);
      snprintf(errbuf, errcap, "out of memory");
      goto fail;
    }
    for (m = 0; m < kn; ++m) line[m] = wk[m];
    line[kn] = L'=';
    for (m = 0; m < vn; ++m) line[kn + 1 + m] = wv[m];
    line[kn + 1 + vn] = 0;
    free(wk);
    free(wv);
    ov[cnt++] = line;
  }

  cur = GetEnvironmentStringsW();
  if (!cur) {
    snprintf(errbuf, errcap, "GetEnvironmentStringsW failed");
    goto fail;
  }

  for (i = 0; cur[i] != 0; i += wcslen(cur + i) + 1) cap++;
  items = (wchar_t**)calloc(cap + cnt + 1, sizeof(wchar_t*));
  if (!items) {
    snprintf(errbuf, errcap, "out of memory");
    goto fail;
  }
  {
    size_t kept = 0;
    for (i = 0; cur[i] != 0; i += wcslen(cur + i) + 1) {
      const wchar_t* entry = cur + i;
      const wchar_t* eq = wcschr(entry, L'=');
      size_t klen = eq ? (size_t)(eq - entry) : wcslen(entry);
      int overridden = 0;
      for (j = 0; j < cnt; ++j) {
        const wchar_t* oeq = wcschr(ov[j], L'=');
        size_t olen = oeq ? (size_t)(oeq - ov[j]) : wcslen(ov[j]);
        if (olen == klen && _wcsnicmp(entry, ov[j], klen) == 0) {
          overridden = 1;
          break;
        }
      }
      if (!overridden) {
        wchar_t* d = w_dup(entry);
        if (!d) {
          snprintf(errbuf, errcap, "out of memory");
          goto fail;
        }
        items[kept++] = d;
      }
    }
    for (j = 0; j < cnt; ++j) {
      items[kept++] = ov[j];
      ov[j] = 0;
    }
    cnt = kept;
  }

  FreeEnvironmentStringsW(cur);
  cur = 0;

  qsort(items, cnt, sizeof(wchar_t*), env_cmp);
  for (i = 0; i < cnt; ++i) total += wcslen(items[i]) + 1;
  block = (wchar_t*)calloc(total + 1, sizeof(wchar_t));
  if (!block) {
    snprintf(errbuf, errcap, "out of memory");
    goto fail;
  }
  total = 0;
  for (i = 0; i < cnt; ++i) {
    size_t len = wcslen(items[i]) + 1;
    memcpy(block + total, items[i], len * sizeof(wchar_t));
    total += len;
  }
  block[total] = 0;

  for (i = 0; i < cnt; ++i) free(items[i]);
  free(items);
  free(ov);
  *out = block;
  return 0;

fail:
  if (cur) FreeEnvironmentStringsW(cur);
  if (items) {
    for (i = 0; i < cap + (on > 0 ? on : 0); ++i) free(items[i]);
    free(items);
  }
  if (ov) {
    for (i = 0; i < on; ++i) free(ov[i]);
    free(ov);
  }
  return -1;
}

static void drain_pipe(HANDLE h, buf_t* b) {
  char tmp[4096];
  for (;;) {
    DWORD avail = 0;
    DWORD got = 0;
    DWORD want;
    if (!PeekNamedPipe(h, 0, 0, 0, &avail, 0)) break;
    if (avail == 0) break;
    want = avail > (DWORD)sizeof tmp ? (DWORD)sizeof tmp : avail;
    if (!ReadFile(h, tmp, want, &got, 0) || got == 0) break;
    if (buf_add(b, tmp, (size_t)got) != 0) break;
  }
}

static vela_value* run_windows(const vela_value** argv, size_t argc) {
  const vela_value* listv = vela_arg(argv, argc, 0);
  const vela_value* envv = vela_arg(argv, argc, 2);
  const char* cwd8 = "";
  size_t cwd8n = 0;
  int64_t timeout_ms = 0;
  size_t n, i;
  wbuf_t cmd;
  wchar_t* wcwd = 0;
  wchar_t* envblock = 0;
  char env_err[128];
  SECURITY_ATTRIBUTES sa;
  HANDLE out_r = 0, out_w = 0, err_r = 0, err_w = 0, in_h = 0;
  HANDLE hProcess = 0, hThread = 0;
  STARTUPINFOW si;
  PROCESS_INFORMATION pi;
  BOOL ok;
  DWORD create_err = 0;
  ULONGLONG start;
  int timed_out = 0;
  buf_t out, err;
  vela_value* result;
  const char* prog8 = "";

  memset(&cmd, 0, sizeof cmd);
  memset(&out, 0, sizeof out);
  memset(&err, 0, sizeof err);

  if (!listv || vela_tag_of(listv) != VELA_TAG_LIST) {
    return vela_err("process.run: argv must be a non-empty List(Str)");
  }
  n = vela_len(listv);
  if (n == 0) return vela_err("process.run: argv must be a non-empty List(Str)");
  if (!arg_str(argv, argc, 1, &cwd8, &cwd8n)) {
    return vela_err("process.run: cwd must be Str");
  }
  if (argc < 3 || !envv || vela_tag_of(envv) != VELA_TAG_MAP) {
    return vela_err("process.run: env must be Map(Str, Str)");
  }
  if (argc >= 4) {
    if (!vela_int_fits(vela_arg(argv, argc, 3), &timeout_ms)) {
      return vela_err("process.run: timeout_ms must be Int");
    }
  }

  for (i = 0; i < n; ++i) {
    const vela_value* item = vela_at(listv, i);
    const char* s;
    size_t len;
    wchar_t* ws;
    if (!item || vela_tag_of(item) != VELA_TAG_STR) {
      return vela_err("process.run: argv elements must be Str");
    }
    s = vela_str(item);
    len = vela_str_len(item);
    if (i == 0) prog8 = s;
    ws = w_from_utf8(s, len);
    if (!ws) return vela_err("process.run: invalid UTF-8 in argv");
    if (i > 0 && wbuf_addc(&cmd, L' ') != 0) {
      free(ws);
      wbuf_free(&cmd);
      return vela_err("out of memory");
    }
    if (quote_arg(&cmd, ws) != 0) {
      free(ws);
      wbuf_free(&cmd);
      return vela_err("out of memory");
    }
    free(ws);
  }

  if (cwd8n > 0) {
    wcwd = w_from_utf8(cwd8, cwd8n);
    if (!wcwd) {
      wbuf_free(&cmd);
      return vela_err("process.run: invalid UTF-8 in cwd");
    }
  }
  env_err[0] = 0;
  if (build_env_block(envv, &envblock, env_err, sizeof env_err) != 0) {
    free(wcwd);
    wbuf_free(&cmd);
    return vela_err(env_err[0] ? env_err : "process.run: env failed");
  }

  memset(&sa, 0, sizeof sa);
  sa.nLength = sizeof sa;
  sa.bInheritHandle = TRUE;
  if (!CreatePipe(&out_r, &out_w, &sa, 0) ||
      !CreatePipe(&err_r, &err_w, &sa, 0)) {
    free(wcwd);
    free(envblock);
    wbuf_free(&cmd);
    if (out_r) CloseHandle(out_r);
    if (out_w) CloseHandle(out_w);
    if (err_r) CloseHandle(err_r);
    if (err_w) CloseHandle(err_w);
    return vela_err("process.run: pipe failed");
  }
  SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);
  in_h = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                     &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (in_h == INVALID_HANDLE_VALUE) in_h = 0;

  memset(&si, 0, sizeof si);
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdInput = in_h;
  si.hStdOutput = out_w;
  si.hStdError = err_w;
  memset(&pi, 0, sizeof pi);

  ok = CreateProcessW(0, cmd.p, 0, 0, TRUE,
                      CREATE_NO_WINDOW |
                          (envblock ? CREATE_UNICODE_ENVIRONMENT : 0),
                      envblock, wcwd, &si, &pi);
  create_err = ok ? 0 : GetLastError();
  CloseHandle(out_w);
  CloseHandle(err_w);
  if (in_h) CloseHandle(in_h);
  free(wcwd);
  free(envblock);
  wbuf_free(&cmd);

  if (!ok) {
    char msg[512];
    CloseHandle(out_r);
    CloseHandle(err_r);
    snprintf(msg, sizeof msg, "spawn failed: %s (win32 error %lu)", prog8,
             (unsigned long)create_err);
    return vela_err(msg);
  }
  hProcess = pi.hProcess;
  hThread = pi.hThread;

  start = GetTickCount64();
  for (;;) {
    DWORD w;
    drain_pipe(out_r, &out);
    drain_pipe(err_r, &err);
    w = WaitForSingleObject(hProcess, 5);
    if (w == WAIT_OBJECT_0) {
      drain_pipe(out_r, &out);
      drain_pipe(err_r, &err);
      break;
    }
    if (timeout_ms > 0 &&
        (int64_t)(GetTickCount64() - start) >= timeout_ms) {
      timed_out = 1;
      TerminateProcess(hProcess, 124);
      WaitForSingleObject(hProcess, 200);
      break;
    }
  }

  CloseHandle(out_r);
  CloseHandle(err_r);
  if (timed_out) {
    CloseHandle(hThread);
    CloseHandle(hProcess);
    buf_free(&out);
    buf_free(&err);
    return timeout_err(timeout_ms);
  }
  {
    DWORD code = 0;
    GetExitCodeProcess(hProcess, &code);
    CloseHandle(hThread);
    CloseHandle(hProcess);
    result = make_result((int64_t)code, out.p, out.n, err.p, err.n);
  }
  buf_free(&out);
  buf_free(&err);
  return result;
}

#else

/* ---------------- POSIX ---------------- */

static int64_t mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

static char* dup_cstr(const char* s, size_t n) {
  char* d = (char*)malloc(n + 1);
  if (!d) return 0;
  memcpy(d, s, n);
  d[n] = 0;
  return d;
}

static void set_nonblock(int fd) {
  int fl = fcntl(fd, F_GETFL, 0);
  if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void drain_fd(int* fd, buf_t* b) {
  char tmp[4096];
  for (;;) {
    ssize_t got = read(*fd, tmp, sizeof tmp);
    if (got > 0) {
      if (buf_add(b, tmp, (size_t)got) != 0) break;
    } else if (got == 0) {
      close(*fd);
      *fd = -1;
      break;
    } else {
      if (errno == EINTR) continue;
      break;
    }
  }
}

static void free_strv(char** v, size_t n) {
  size_t i;
  if (!v) return;
  for (i = 0; i < n; ++i) free(v[i]);
  free(v);
}

static vela_value* run_posix(const vela_value** argv, size_t argc) {
  const vela_value* listv = vela_arg(argv, argc, 0);
  const vela_value* envv = vela_arg(argv, argc, 2);
  const char* cwd8 = "";
  size_t cwd8n = 0;
  int64_t timeout_ms = 0;
  size_t n, i, en = 0, en_alloc = 0;
  char** cargv = 0;
  char** ekeys = 0;
  char** evals = 0;
  int outp[2] = {-1, -1}, errp[2] = {-1, -1};
  pid_t pid = -1;
  int reaped = 0, status = 0, timed_out = 0;
  buf_t out, err;
  vela_value* result = 0;
  int64_t start;
  char errbuf[160];

  memset(&out, 0, sizeof out);
  memset(&err, 0, sizeof err);
  errbuf[0] = 0;

  if (!listv || vela_tag_of(listv) != VELA_TAG_LIST) {
    return vela_err("process.run: argv must be a non-empty List(Str)");
  }
  n = vela_len(listv);
  if (n == 0) return vela_err("process.run: argv must be a non-empty List(Str)");
  if (!arg_str(argv, argc, 1, &cwd8, &cwd8n)) {
    return vela_err("process.run: cwd must be Str");
  }
  if (argc < 3 || !envv || vela_tag_of(envv) != VELA_TAG_MAP) {
    return vela_err("process.run: env must be Map(Str, Str)");
  }
  if (argc >= 4) {
    if (!vela_int_fits(vela_arg(argv, argc, 3), &timeout_ms)) {
      return vela_err("process.run: timeout_ms must be Int");
    }
  }

  cargv = (char**)calloc(n + 1, sizeof(char*));
  if (!cargv) return vela_err("out of memory");
  for (i = 0; i < n; ++i) {
    const vela_value* item = vela_at(listv, i);
    if (!item || vela_tag_of(item) != VELA_TAG_STR) {
      snprintf(errbuf, sizeof errbuf, "process.run: argv elements must be Str");
      goto fail;
    }
    cargv[i] = dup_cstr(vela_str(item), vela_str_len(item));
    if (!cargv[i]) {
      snprintf(errbuf, sizeof errbuf, "out of memory");
      goto fail;
    }
  }

  en = vela_len(envv);
  en_alloc = en;
  if (en > 0) {
    ekeys = (char**)calloc(en, sizeof(char*));
    evals = (char**)calloc(en, sizeof(char*));
    if (!ekeys || !evals) {
      snprintf(errbuf, sizeof errbuf, "out of memory");
      goto fail;
    }
    for (i = 0; i < en; ++i) {
      const vela_value* kv = 0;
      const vela_value* vv = vela_map_entry(envv, i, &kv);
      if (!kv || !vv || vela_tag_of(kv) != VELA_TAG_STR ||
          vela_tag_of(vv) != VELA_TAG_STR) {
        snprintf(errbuf, sizeof errbuf, "env must be Map(Str, Str)");
        goto fail;
      }
      ekeys[i] = dup_cstr(vela_str(kv), vela_str_len(kv));
      evals[i] = dup_cstr(vela_str(vv), vela_str_len(vv));
      if (!ekeys[i] || !evals[i]) {
        snprintf(errbuf, sizeof errbuf, "out of memory");
        goto fail;
      }
    }
  }

  if (pipe(outp) != 0 || pipe(errp) != 0) {
    snprintf(errbuf, sizeof errbuf, "process.run: pipe failed");
    goto fail;
  }
  vela_flush_all();
  fflush(stdout);
  fflush(stderr);
  pid = fork();
  if (pid < 0) {
    snprintf(errbuf, sizeof errbuf, "process.run: fork failed");
    goto fail;
  }
  if (pid == 0) {
    if (dup2(outp[1], STDOUT_FILENO) < 0 ||
        dup2(errp[1], STDERR_FILENO) < 0) _exit(127);
    close(outp[0]);
    close(errp[0]);
    close(outp[1]);
    close(errp[1]);
    if (cwd8n > 0) {
      char* cw = dup_cstr(cwd8, cwd8n);
      if (!cw || chdir(cw) != 0) {
        fprintf(stderr, "process.run: chdir failed: %s\n", cw ? cw : "");
        fflush(stderr);
        _exit(127);
      }
      free(cw);
    }
    for (i = 0; i < en; ++i) setenv(ekeys[i], evals[i], 1);
    execvp(cargv[0], cargv);
    fprintf(stderr, "process.run: exec failed: %s\n", cargv[0]);
    fflush(stderr);
    _exit(127);
  }

  close(outp[1]);
  close(errp[1]);
  outp[1] = errp[1] = -1;
  set_nonblock(outp[0]);
  set_nonblock(errp[0]);
  start = mono_ms();

  for (;;) {
    struct pollfd fds[2];
    int nfds = 0, r;
    int oi = -1, ei = -1;
    if (outp[0] >= 0) {
      oi = nfds;
      fds[nfds].fd = outp[0];
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      nfds++;
    }
    if (errp[0] >= 0) {
      ei = nfds;
      fds[nfds].fd = errp[0];
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      nfds++;
    }
    r = poll(fds, (nfds_t)nfds, 10);
    if (r > 0) {
      if (oi >= 0 && (fds[oi].revents & (POLLIN | POLLHUP | POLLERR)))
        drain_fd(&outp[0], &out);
      if (ei >= 0 && (fds[ei].revents & (POLLIN | POLLHUP | POLLERR)))
        drain_fd(&errp[0], &err);
    }
    if (!reaped) {
      pid_t w = waitpid(pid, &status, WNOHANG);
      if (w == pid) {
        reaped = 1;
        if (outp[0] >= 0) drain_fd(&outp[0], &out);
        if (errp[0] >= 0) drain_fd(&errp[0], &err);
      }
    }
    if (reaped) break;
    if (timeout_ms > 0 && mono_ms() - start >= timeout_ms) {
      timed_out = 1;
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      reaped = 1;
      break;
    }
    (void)reaped;
  }

  if (timed_out) {
    result = timeout_err(timeout_ms);
  } else {
    int64_t code = 1;
    if (WIFEXITED(status)) code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) code = 128 + WTERMSIG(status);
    result = make_result(code, out.p, out.n, err.p, err.n);
  }
  goto done;

fail:
  result = vela_err(errbuf[0] ? errbuf : "process.run failed");

done:
  if (outp[0] >= 0) close(outp[0]);
  if (outp[1] >= 0) close(outp[1]);
  if (errp[0] >= 0) close(errp[0]);
  if (errp[1] >= 0) close(errp[1]);
  if (pid > 0 && !reaped) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  free_strv(ekeys, en_alloc);
  free_strv(evals, en_alloc);
  free_strv(cargv, n);
  buf_free(&out);
  buf_free(&err);
  return result;
}

#endif

VELA_FN(vela_process_run) {
#if defined(_WIN32)
  return run_windows(argv, argc);
#else
  return run_posix(argv, argc);
#endif
}
