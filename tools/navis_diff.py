#!/usr/bin/env python3
"""执行体对拍: 老二进制 vs 新二进制, 逐一比 43 个用例。

用法:
    python tools/navis_diff.py OLD_BIN NEW_BIN            # 全部
    python tools/navis_diff.py OLD_BIN NEW_BIN 05 11      # 只比前缀

判据 (两边各跑一遍, 逐字节比):
    退出码   必须相同
    stdout   必须逐字节相同
    stderr   必须逐字节相同 —— 这一条比 tools/dual.py 严格: 那边是两个引擎的
             措辞本来就有差别, 这里比的是同一份实现改前改后, 措辞也必须一样,
             否则错误行号、诊断分类都可能悄悄变了。
    不传 --explain: 那边的计数本来就是这一轮要改的东西 (分片判据换了)。

两个二进制都用**同一个工作目录、同一个文件参数**跑, 相对导入和诊断里的源码
路径才对得上。
"""

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROGRAMS = os.path.join(ROOT, "goal", "programs")
TIMEOUT = 120
os.environ.setdefault("NO_COLOR", "1")


def run(binary, path):
    try:
        r = subprocess.run([binary, path], capture_output=True, cwd=ROOT, timeout=TIMEOUT)
        return r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired:
        return None, b"", b"<timeout>"


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    old, new = sys.argv[1], sys.argv[2]
    prefixes = sys.argv[3:]

    stems = sorted(
        f[:-5] for f in os.listdir(PROGRAMS)
        if f.endswith(".vela") and re.match(r"\d\d_", f)
    )
    if prefixes:
        stems = [s for s in stems if any(s.startswith(p) for p in prefixes)]

    bad = 0
    for stem in stems:
        rel = os.path.join("goal", "programs", stem + ".vela")
        c_old, o_old, e_old = run(old, rel)
        c_new, o_new, e_new = run(new, rel)
        why = []
        if c_old != c_new:
            why.append("exit %r != %r" % (c_old, c_new))
        if o_old != o_new:
            why.append("stdout %r != %r" % (o_old[:200], o_new[:200]))
        if e_old != e_new:
            why.append("stderr %r != %r" % (e_old[:300], e_new[:300]))
        if why:
            bad += 1
            print("DIFF %-20s %s" % (stem, " | ".join(why)))
        else:
            print("SAME %-20s" % stem)

    print("\n%d same, %d diff" % (len(stems) - bad, bad))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
