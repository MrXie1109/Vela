#!/usr/bin/env python3
"""对比跑分器。

同一个 .vela 用两个二进制各跑 REPS 次, 从每行里抠出 `名字 ms=数字` 的键值,
按 (文件, 名字) 汇总中位数, 打一张 base/new/倍数 的对照表。

用法:
    python bench/cmp.py BASE_VELA NEW_VELA [--reps 5] [--files a.vela b.vela]
"""

import argparse
import os
import re
import subprocess
import sys

DEFAULT_FILES = [
    "bench/d1_split.vela",
    "bench/b1_arith.vela",
    "bench/b2_call.vela",
    "bench/b3_list.vela",
    "bench/b4_closure.vela",
    "bench/b5_str.vela",
    "goal/navis/bench_qsort.vela",
    "goal/navis/bench_fork.vela",
]

# `empty    ms=113  ns/el=113` 和 `qsort 200000 elements in 11420 ms` 两种都要认
KV = re.compile(r"([A-Za-z_][\w ]*?)\s+ms=(\d+)")
QSORT = re.compile(r"qsort \d+ elements in (\d+) ms")


def run_once(binary, path, env):
    try:
        r = subprocess.run([binary, path], capture_output=True, text=True, timeout=600,
                           env=env)
    except subprocess.TimeoutExpired:
        return None
    out = r.stdout.strip().splitlines()
    got = {}
    for line in out:
        m = QSORT.search(line)
        if m:
            got["qsort"] = int(m.group(1))
            continue
        for name, val in KV.findall(line):
            got[name.strip()] = int(val)
    return got


def median(xs):
    xs = sorted(xs)
    return xs[len(xs) // 2] if xs else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base")
    ap.add_argument("new")
    ap.add_argument("--reps", type=int, default=5)
    ap.add_argument("--files", nargs="*", default=None)
    ap.add_argument("--env", default="", help="额外环境变量, 如 VELA_NAUTA=1")
    args = ap.parse_args()

    env = dict(os.environ)
    if args.env:
        for kv in args.env.split():
            k, _, v = kv.partition("=")
            env[k] = v

    files = args.files or DEFAULT_FILES
    print("%-24s %-10s %10s %10s %8s   %s" % ("file", "bench", "base_ms", "new_ms", "speedup", "range(new)"))
    for f in files:
        if not os.path.exists(f):
            print("  (missing) " + f)
            continue
        per = {}
        for who, binary in (("base", args.base), ("new", args.new)):
            got = {}
            for _ in range(args.reps):
                one = run_once(binary, f, env)
                if not one:
                    got = None
                    break
                for k, v in one.items():
                    got.setdefault(k, []).append(v)
            per[who] = got
        if not per["base"] or not per["new"]:
            print("%-24s   (run failed)" % os.path.basename(f))
            continue
        for k in per["base"]:
            if k not in per["new"]:
                continue
            b = median(per["base"][k])
            n = median(per["new"][k])
            rng = "%d-%d" % (min(per["new"][k]), max(per["new"][k]))
            sp = ("%.2fx" % (b / n)) if n else "-"
            flag = ""
            if b and n and n > b * 1.05:
                flag = "  <-- 退化"
            elif b and n and n < b * 0.95:
                flag = "  <-- 改善"
            print("%-24s %-10s %10d %10d %8s   %s%s" % (os.path.basename(f), k, b, n, sp, rng, flag))


if __name__ == "__main__":
    sys.exit(main())
