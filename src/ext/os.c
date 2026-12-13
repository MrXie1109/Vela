/* os.* —— 进程与宿主环境。除了 args 都在这儿。
 *
 * os.args 留在内建里: 它读的是**解释器启动时**的 argv, 外部库看不到那份数据,
 * 除非再由 Vela 注入一遍 —— 那还不如留着。
 *
 * exit 会终止进程。它和别的函数不一样: 调用之后什么都不该再发生, 所以它同步
 * 执行, 绝不标 slow。
 */

#include "vela.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#define vela_getcwd _getcwd
#define vela_chdir  _chdir
#else
#include <sys/wait.h>
#include <unistd.h>
#define vela_getcwd getcwd
#define vela_chdir  chdir
#endif

VELA_FN(vela_os_env) {
  const char* name = vela_as_str(ARG(0));
  const char* v;
  if (!name || !*name) return vela_err("env: empty name");
  v = getenv(name);
  if (!v) return vela_err("not set: ");
  return vela_ok(vela_mk_str(v));
}

VELA_FN(vela_os_set_env) {
  const char* name = vela_as_str(ARG(0));
  const char* val = vela_as_str(ARG(1));
  if (!name || !*name) return vela_err("set_env: empty name");
#if defined(_WIN32)
  if (_putenv_s(name, val ? val : "") != 0) return vela_err("set_env failed");
#else
  if (setenv(name, val ? val : "", 1) != 0) return vela_err("set_env failed");
#endif
  return vela_ok(vela_mk_nil());
}

VELA_FN(vela_os_platform) {
#if defined(_WIN32)
  return vela_mk_str("windows");
#elif defined(__APPLE__)
  return vela_mk_str("macos");
#else
  return vela_mk_str("linux");
#endif
}

VELA_FN(vela_os_hostname) {
  char buf[256];
#if defined(_WIN32)
  DWORD n = (DWORD)sizeof buf;
  if (!GetComputerNameA(buf, &n)) return vela_err("hostname failed");
  buf[n] = 0;
#else
  if (gethostname(buf, sizeof buf) != 0) return vela_err("hostname failed");
  buf[sizeof buf - 1] = 0;
#endif
  return vela_ok(vela_mk_str(buf));
}

VELA_FN(vela_os_pid) {
#if defined(_WIN32)
  return vela_mk_int((int64_t)GetCurrentProcessId());
#else
  return vela_mk_int((int64_t)getpid());
#endif
}

VELA_FN(vela_os_cwd) {
  char buf[4096];
  size_t i;
  if (!vela_getcwd(buf, sizeof buf)) return vela_err("cwd failed");
  /* 统一成 / —— 语言里只有一种分隔符。 */
  for (i = 0; buf[i]; ++i)
    if (buf[i] == '\\') buf[i] = '/';
  return vela_mk_str(buf);
}

VELA_FN(vela_os_chdir) {
  const char* p = vela_as_str(ARG(0));
  if (!p || !*p) return vela_err("chdir failed");
  if (vela_chdir(p) != 0) return vela_err("chdir failed");
  return vela_ok(vela_mk_nil());
}

VELA_FN(vela_os_exit) {
  int64_t code = vela_as_int(ARG(0));
  /* 两件事都要做, 而且顺序不能反:
   *   1. vela_flush_all() 排空宿主的输出队列 (print 是异步的)
   *   2. fflush 把 C 自己的缓冲吐出去
   * 只做第 2 步的话, 队列里还没执行的 print 会跟着进程一起消失。 */
  vela_flush_all();
  fflush(stdout);
  fflush(stderr);
  exit((int)code);
  return vela_mk_nil();   /* 到不了 */
}

VELA_FN(vela_os_system) {
  const char* cmd = vela_as_str(ARG(0));
  int rc;
  if (!cmd || !*cmd) return vela_err("system: empty command");
  vela_flush_all();
  fflush(stdout);
  fflush(stderr);
#if defined(_WIN32)
  {
    char* line = (char*)malloc(strlen(cmd) + 8);
    if (!line) { vela_set_error("out of memory"); return 0; }
    strcpy(line, "cmd /c ");
    strcat(line, cmd);
    rc = system(line);
    free(line);
  }
#else
  rc = system(cmd);
#endif
  if (rc == -1) return vela_err("system failed");
#if defined(_WIN32)
  return vela_ok(vela_mk_int((int64_t)rc));
#else
  /* POSIX 返回的是 wait 状态, 取真正的退出码 */
  if (WIFEXITED(rc)) return vela_ok(vela_mk_int((int64_t)WEXITSTATUS(rc)));
  return vela_ok(vela_mk_int((int64_t)128 + (int64_t)WTERMSIG(rc)));
#endif
}
