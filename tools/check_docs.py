#!/usr/bin/env python3
"""检查规范文档的两件事：

1. 「见 X.Y」的交叉引用能不能对上真实的条款编号
2. 头文件里的公开函数声明有没有 Doxygen 注释

用法:
    python tools/check_docs.py

退出码: 0 没问题, 1 有问题。CI 里可以直接用。
"""

import io
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)

# ---------- 1. 条款引用 ----------

def check_refs():
    files = sorted(glob.glob("docs/spec/*.md"))
    defined = set()
    for p in files:
        s = io.open(p, encoding="utf-8").read()
        for m in re.finditer(r'^#*\s*(\d+(?:\.\d+)?[a-z]?(?:\.\d+)*)\s', s, re.M):
            defined.add(m.group(1))

    REF = re.compile(r'见\s*(\d+(?:\.\d+)?[a-z]?(?:\.\d+)*)')
    bad = []
    for p in files:
        for i, line in enumerate(io.open(p, encoding="utf-8").read().split("\n"), 1):
            for m in REF.finditer(line):
                ref = m.group(1).rstrip(".")
                if ref in defined:
                    continue
                if any(d.startswith(ref + ".") for d in defined):
                    continue
                bad.append((p, i, ref))
    return bad


# ---------- 2. 头文件注释 ----------

DECL = re.compile(r'^(?:VP|void|bool|int|int64_t|double|size_t|const char\*|'
                  r'std::[a-z_:<>]+|EnvP|BcEvalResult|VelaWaitFn|BuiltinEntry|'
                  r'struct \w+)\s+\w+\s*\(')


def check_doxy():
    bad = []
    for path in sorted(glob.glob("src/*/*.h")):
        lines = io.open(path, encoding="utf-8").read().split("\n")
        for i, line in enumerate(lines):
            if not DECL.match(line):
                continue
            j = i - 1
            while j >= 0 and lines[j].strip() == "":
                j -= 1
            if j < 0:
                continue
            prev = lines[j].strip()
            if prev.startswith("///") or prev.endswith("*/") or prev.startswith("*"):
                continue
            bad.append((path, i + 1, line.strip()[:60]))
    return bad


def main():
    rc = 0

    bad_refs = check_refs()
    if bad_refs:
        rc = 1
        print("悬空的条款引用 %d 处:" % len(bad_refs))
        for p, ln, ref in bad_refs[:20]:
            print("  %s:%d  见 %s" % (p, ln, ref))
    else:
        print("条款引用: 全部对得上")

    bad_doxy = check_doxy()
    if bad_doxy:
        # 组注释会被误报（一个 /// 带多个声明）, 所以这条只提示不判失败
        print("提示: %d 处公开声明上方没有紧邻的注释（可能被组注释覆盖）" % len(bad_doxy))
        for p, ln, txt in bad_doxy[:10]:
            print("  %s:%d  %s" % (p, ln, txt))
    else:
        print("头文件注释: 全部覆盖")

    return rc


if __name__ == "__main__":
    sys.exit(main())
