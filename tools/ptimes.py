#!/usr/bin/env python3
"""进程 CPU 时间采样: 走 Win32 GetProcessTimes, 不信 bash 的 %U/%S。

为什么另起一个工具: bash 内置 time 在 MSYS 上对 Windows 子进程的 CPU 记账
可能偏小 (实测 1 nauta 的 qsort 墙钟 6.6s 而 %U+%S 只有 2.9s, 不可能 ——
单线程进程没有第二条线程替它烧 CPU)。用 GetProcessTimes 直接问内核要。

用法:
    python tools/ptimes.py --reps 5 --env VELA_NAUTA=8 -- build/vela.exe goal/navis/bench_qsort.vela

输出: real / user / sys / cpu 的 5 次原始值 + 中位数。
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import os
import statistics
import subprocess
import sys
import time

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000

k32.OpenProcess.restype = wt.HANDLE
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.GetProcessTimes.argtypes = [
    wt.HANDLE,
    ctypes.POINTER(wt.FILETIME),
    ctypes.POINTER(wt.FILETIME),
    ctypes.POINTER(wt.FILETIME),
    ctypes.POINTER(wt.FILETIME),
]
k32.CloseHandle.argtypes = [wt.HANDLE]


def ft2s(ft):
    return ((ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 1e7


def proc_times(pid):
    h = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return None
    try:
        c, e, k, u = (wt.FILETIME() for _ in range(4))
        if not k32.GetProcessTimes(h, ctypes.byref(c), ctypes.byref(e),
                                  ctypes.byref(k), ctypes.byref(u)):
            return None
        return ft2s(k), ft2s(u)
    finally:
        k32.CloseHandle(h)


def run_once(cmd, env):
    t0 = time.perf_counter()
    p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
    # 退出的瞬间句柄就没了, 所以边跑边记最后一个读数
    last = (0.0, 0.0)
    while p.poll() is None:
        t = proc_times(p.pid)
        if t:
            last = t
        time.sleep(0.002)
    real = time.perf_counter() - t0
    return real, last[0], last[1], p.returncode


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--reps", type=int, default=5)
    ap.add_argument("--env", action="append", default=[])
    ap.add_argument("cmd", nargs=argparse.REMAINDER)
    a = ap.parse_args()
    cmd = a.cmd[1:] if a.cmd and a.cmd[0] == "--" else a.cmd
    env = dict(os.environ)
    for kv in a.env:
        k, _, v = kv.partition("=")
        env[k] = v
    rows = []
    for i in range(a.reps):
        r, kern, usr, rc = run_once(cmd, env)
        if rc != 0:
            print("非零退出码 %d" % rc, file=sys.stderr)
        rows.append((r, usr, kern))
        print("  #%d real=%.2f user=%.2f sys=%.2f" % (i + 1, r, usr, kern))
    print("median real=%.2f user=%.2f sys=%.2f cpu=%.2f" % (
        statistics.median(x[0] for x in rows),
        statistics.median(x[1] for x in rows),
        statistics.median(x[2] for x in rows),
        statistics.median(x[1] + x[2] for x in rows)))


if __name__ == "__main__":
    main()
