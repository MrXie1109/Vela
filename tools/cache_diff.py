#!/usr/bin/env python3
"""缓存对拍: 同一个程序, 走缓存 vs 不走缓存, 结果必须逐字节一致。

用法:
    python tools/cache_diff.py              # 跑 goal/programs 下所有 NN_*.vela
    python tools/cache_diff.py 05           # 只跑名字以 05 开头的
    python tools/cache_diff.py 05 11        # 也可以给多个前缀

VELA 环境变量指向解释器, 默认找 build/vela.exe, 再退到 PATH 里的 `vela`。

判据 (每种跑法各跑两遍, 逐项比):
    退出码        必须相同
    stdout        必须逐字节相同
    stderr        必须相同(去掉耗时的那些数字行)

为什么是这个对拍: 编译缓存是"同一个源文件第二次跑得更快"的机制, 它最大的
风险是**命中缓存和没命中给不同结果** —— 那种 bug 只在冷跑热跑的差别里出现,
最难查。之前用双引擎对拍, 树遍历引擎已经删了, 那个脚本后来只是拿两个错误码
互相比, 一直显示绿。
"""

import os
import re
import subprocess
import sys
import glob

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROGRAMS = os.path.join(ROOT, "goal", "programs")

# 计时/统计行每次都不一样, 比它们没有意义
VOLATILE = re.compile(r"^\s*(wall|load|slice|navis|nauta|cache|deps|live):", re.M)


def find_vela():
    env = os.environ.get("VELA")
    if env and os.path.exists(env):
        return env
    for cand in ("build/vela.exe", "build/vela"):
        p = os.path.join(ROOT, cand)
        if os.path.exists(p):
            return p
    return "vela"


def norm(text):
    """去掉每跑一次都不一样的统计行。"""
    return VOLATILE.sub("", text)


def run(vela, path, extra):
    try:
        p = subprocess.run([vela, path] + extra, capture_output=True, timeout=300,
                           cwd=ROOT)
        return p.returncode, p.stdout, norm(p.stderr.decode("utf-8", "replace"))
    except subprocess.TimeoutExpired:
        return "timeout", b"", ""


def main():
    vela = find_vela()
    if not os.path.exists(vela) and "/" in vela:
        print("找不到解释器: " + vela)
        return 2

    prefixes = sys.argv[1:]
    files = sorted(glob.glob(os.path.join(PROGRAMS, "*.vela")))
    if prefixes:
        files = [f for f in files if any(os.path.basename(f).startswith(p) for p in prefixes)]

    same = diff = skip = 0
    for path in files:
        name = os.path.basename(path)[:-len(".vela")]
        if name.endswith("_bad") or not name[:2].isdigit():
            skip += 1
            continue

        # 第一遍: 正常走缓存 (可能写也可能命中)
        rc1, out1, err1 = run(vela, path, [])
        # 第二遍: 不走缓存, 现场编译
        rc2, out2, err2 = run(vela, path, ["--no-cache"])

        ok = rc1 == rc2 and out1 == out2 and err1 == err2
        if ok:
            same += 1
            print("same   %-22s exit=%s" % (name, rc1))
        else:
            diff += 1
            print("DIFF   %-22s exit=%s vs %s" % (name, rc1, rc2))
            if out1 != out2:
                print("       stdout: %r" % (out1[:300],))
                print("           vs: %r" % (out2[:300],))
            if err1 != err2:
                print("       stderr: %r" % (err1[:300],))
                print("           vs: %r" % (err2[:300],))

    print()
    print("%d same, %d diff, %d skip (共 %d 个用例)" % (same, diff, skip, len(files)))
    return 1 if diff else 0


if __name__ == "__main__":
    sys.exit(main())
