#!/usr/bin/env python3
"""进程级基准表: 用真实进程 CPU 时间量工作量。

**为什么不信程序内计时器**: `x = <慢表达式>` 是 AsyncBind, 绑定本身不阻塞 ——
主 nauta 下一句就去读时钟, 而那段计算还在别的 navis 上跑。于是程序内计时器
测到的是"提交花了多久"而不是"算完花了多久"。实测 1M 次空循环体: 程序内
100ms, 进程 real 470ms / CPU 250ms。所以一切以进程时间为准。

口径:
  real = 墙钟 (并行度体现在这里)
  cpu  = user + sys (总工作量, 并行不摊薄)
  ns/元素 = cpu / 元素数

用法:
    python bench/ptime.py BASE_BIN NEW_BIN [--reps 5] [--only 名字片段]
"""

import argparse
import os
import re
import statistics
import subprocess

# (文件, 元素数, 说明)
CASES = [
    ("bench/decomp/a_body.vela", 1000000, "空循环体"),
    ("bench/decomp/b_plus1.vela", 1000000, "体里 acc+1"),
    ("bench/decomp/c_plusi.vela", 1000000, "体里 acc+i"),
    ("bench/decomp/d_arith.vela", 1000000, "体里五则运算"),
    ("bench/decomp/e_guard.vela", 1000000, "带 when 守卫"),
    ("bench/decomp/f_guard_i.vela", 1000000, "守卫 + acc+i"),
    ("bench/b1_arith.vela", 1000000, "串行算术循环"),
    ("bench/b2_call.vela", 500000, "每次两层函数调用"),
    ("bench/b3_list.vela", 3000000, "map+filter+fold 各 1M"),
    ("bench/b4_closure.vela", 900000, "内建 map/filter 回调"),
    ("bench/b5_str.vela", 224000, "取字符 204k + 串长 4000"),
]

TIMEFMT = "__T %R %U %S"


def run_once(binary, path):
    """返回 (real_ms, cpu_ms, 最后一行输出)。用 bash 的 time 拿子进程 CPU。"""
    cmd = "TIMEFORMAT='%s'; time %s %s" % (TIMEFMT, binary, path)
    r = subprocess.run(["bash", "-c", cmd], capture_output=True, text=True, timeout=1800)
    # bash 把 time 的输出写到 stderr
    m = re.search(r"__T ([\d.]+) ([\d.]+) ([\d.]+)", r.stderr or "")
    if not m:
        return None
    real = float(m.group(1)) * 1000.0
    cpu = (float(m.group(2)) + float(m.group(3))) * 1000.0
    last = (r.stdout or "").strip().splitlines()
    return real, cpu, (last[-1] if last else "")


def measure_pair(base, new, path, reps):
    """交错跑 base/new, 每轮各一次 —— 这台机器负载会漂, 分段跑会把漂移
    算成优化效果 (实测同一份代码两次基线差 40%)。"""
    rb, cb, rn, cn, last = [], [], [], [], ""
    for _ in range(reps):
        gb = run_once(base, path)
        gn = run_once(new, path)
        if not gb or not gn:
            return None
        rb.append(gb[0]); cb.append(gb[1])
        rn.append(gn[0]); cn.append(gn[1])
        last = gn[2]
    return (statistics.median(rb), statistics.median(cb),
            statistics.median(rn), statistics.median(cn), last)


def measure(binary, path, reps):
    reals, cpus, last = [], [], ""
    for _ in range(reps):
        got = run_once(binary, path)
        if not got:
            return None
        reals.append(got[0])
        cpus.append(got[1])
        last = got[2]
    return statistics.median(reals), statistics.median(cpus), last


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base")
    ap.add_argument("new")
    ap.add_argument("--reps", type=int, default=5)
    ap.add_argument("--only", default="")
    args = ap.parse_args()

    print("%-22s %8s %11s %11s %8s %11s %8s  %s" % (
        "case", "elems", "base_cpu", "new_cpu", "cpu_sp", "ns/el(new)", "real_sp", "note"))
    for path, n, note in CASES:
        if args.only and args.only not in path:
            continue
        if not os.path.exists(path):
            print("  missing " + path)
            continue
        b = measure_pair(args.base, args.new, path, args.reps)
        if not b:
            print("%-22s  run failed" % os.path.basename(path))
            continue
        _, base_cpu, new_real, new_cpu, last = b
        c = (new_real, new_cpu, last)
        base_real = b[0]
        sp = base_cpu / new_cpu if new_cpu else 0
        rsp = base_real / new_real if new_real else 0
        flag = ""
        if sp < 0.95:
            flag = "  退化"
        elif sp > 1.05:
            flag = "  改善"
        print("%-22s %8d %10.0fms %10.0fms %7.2fx %11.0f %7.2fx  %s%s" % (
            os.path.basename(path), n, b[1], c[1], sp, c[1] * 1e6 / n, rsp, note, flag))


if __name__ == "__main__":
    main()
