"""编译 examples/ffi 里的示例库, 再拿 Vela 调一遍。

`extern "path"` 能不能用取决于三件事, 这个脚本一次验完:

  1. include/vela.h 能编 —— 用它编一个 .so, 一个警告都不留;
  2. 库不链接解释器 —— 编的时候不给任何 Vela 的 .o/.a, 只给头文件;
  3. 真能调通 —— 标量、字符串、大整数(无损) 、错误传播。

跑法:
    python tools/check_ffi.py
需要 gcc 或 cc 在 PATH 上。找不到编译器就跳过(不算失败), 因为不是每个
构建环境都装了编译器 —— 但装了就必须过。
"""

import io
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VELA = os.path.join(ROOT, "build2", "vela.exe")
if not os.path.exists(VELA):
    VELA = os.path.join(ROOT, "build", "vela.exe")

DEMO_C = r'''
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

VELA_FN(greet) { return vela_mk_str(vela_as_str(ARG(0))); }

/* 无损读大整数: 拿十进制文本, 原样还回去。 */
VELA_FN(echo_big) {
  char* d = vela_int_digits(ARG(0));
  if (!d) { vela_set_error("echo_big: not an integer"); return NULL; }
  vela_value* out = vela_mk_int_digits(d);
  vela_str_free(d);
  return out;
}

/* 故意失败: 让 Vela 侧看到 vela_set_error 的效果。 */
VELA_FN(boom) {
  vela_set_error("boom: as requested");
  return NULL;
}

/* 按住 CPU, 每轮问一次"该收尾了吗"。问出 1 就调 vela_yield() 交还剩下的
 * 时间片, 返回 1; 跑完都不该到期才返回 0。 */
VELA_FN(burn) {
  long i;
  for (i = 0; i < 20000000L; ++i) {
    if (vela_should_yield()) {
      vela_yield();
      return vela_mk_int(1);
    }
  }
  return vela_mk_int(0);
}

/* 长函数要完全不霸占 nauta, 由宿主把整条调用扔到工作线程 —— 那里没有执行体
 * 可让, 两个原语退化成空操作。 */
VELA_FN(burn_on_worker) {
  long i;
  for (i = 0; i < 20000000L; ++i) {
    if (vela_should_yield()) {
      vela_yield();
      return vela_mk_int(1);
    }
  }
  return vela_mk_int(0);
}
'''

PROGRAM = '''add(a: Int, b: Int) -> Int = extern "{lib}"
greet(s: Str) -> Str = extern "{lib}"
echo_big(x: Int) -> Int = extern "{lib}"
boom() -> Int = extern "{lib}"
burn() -> Int = extern "{lib}"
burn_slow() -> Int = extern "{lib}" "burn_on_worker" slow

main() =
  print(Str(add(2, 3)))
  print(greet("hello"))
  print(Str(echo_big(99999999999999999999999999)))
  print(Str(burn()))
  print(Str(burn_slow()))
'''


def find_cc():
    for name in ("gcc", "cc", "clang"):
        p = shutil.which(name)
        if p:
            return p
    return None


def main():
    cc = find_cc()
    if not cc:
        print("跳过: PATH 上没有 C 编译器")
        return 0
    if not os.path.exists(VELA):
        print("跳过: 没找到 vela 可执行文件")
        return 0

    tmp = tempfile.mkdtemp(prefix="velaffi")
    try:
        src = os.path.join(tmp, "demo.c")
        io.open(src, "w", encoding="utf-8", newline="\n").write(DEMO_C)
        lib = os.path.join(tmp, "libdemo.so")
        inc = os.path.join(ROOT, "include")
        r = subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-shared",
                            "-I" + inc, "-o", lib, src],
                           capture_output=True, text=True)
        if r.returncode != 0:
            print("FAIL  示例库编不过:")
            print(r.stderr.strip()[:800])
            return 1
        if r.stderr.strip():
            print("FAIL  编过了但有警告:")
            print(r.stderr.strip()[:800])
            return 1
        print("ok    示例库编译干净 (不链接任何 Vela 目标文件)")

        prog = os.path.join(tmp, "t.vela")
        io.open(prog, "w", encoding="utf-8", newline="\n").write(
            PROGRAM.format(lib=lib.replace("\\", "/")))
        p = subprocess.run([VELA, "--no-cache", prog], capture_output=True,
                           text=True, timeout=120, cwd=ROOT)
        want = "5\nhello\n99999999999999999999999999\n1\n0\n"
        if p.returncode != 0 or p.stdout != want:
            print("FAIL  调用结果不对:")
            print("  stdout:", repr(p.stdout))
            print("  stderr:", (p.stderr or "").strip()[:400])
            return 1
        print("ok    标量 / 字符串 / 大整数(无损) 都对得上")

        # 错误路径: 库调 vela_set_error 再返回 NULL, 要变成诊断
        prog2 = os.path.join(tmp, "t2.vela")
        io.open(prog2, "w", encoding="utf-8", newline="\n").write(
            'boom() -> Int = extern "%s"\nmain() = print(Str(boom()))\n'
            % lib.replace("\\", "/"))
        p2 = subprocess.run([VELA, "--no-cache", prog2], capture_output=True,
                            text=True, timeout=120, cwd=ROOT)
        if p2.returncode == 0 or "boom: as requested" not in (p2.stderr or ""):
            print("FAIL  vela_set_error 没变成诊断:")
            print("  rc:", p2.returncode, "stderr:", (p2.stderr or "").strip()[:400])
            return 1
        print("ok    外部函数失败会带着库写的消息报出来")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
