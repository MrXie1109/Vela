#!/usr/bin/env python3
"""检查规范文档的三件事：

1. 「见 X.Y」的交叉引用能不能对上真实的条款编号
2. 头文件里的公开函数声明有没有 Doxygen 注释
3. 关键字表、内建函数表有没有和实现脱节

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


# ---------- 3. 关键字表 / 内建函数表 ----------

def check_tables():
    """文档里的表是手写的，必须和 lexer / builtin_table 对得上。

    这张检查只比对「名字集合 + 数量」：新增/删除关键字或内建时忘了改文档会
    直接失败；表格内部的分组和排版仍可自由调整。
    """
    bad = []

    lex = io.open("src/frontend/lexer.cpp", encoding="utf-8").read()
    m = re.search(r"const char\* const kKeywords\[\] = \{(.*?)\};", lex, re.S)
    want_kw = set(re.findall(r'"([^"]+)"', m.group(1))) if m else set()
    if not want_kw:
        bad.append(("src/frontend/lexer.cpp", "找不到 kKeywords"))
    for path in ("docs/spec/05-lexical.zh.md", "docs/spec/05-lexical.md"):
        s = io.open(path, encoding="utf-8").read()
        try:
            sec = s[s.index("5.3.1"):s.index("5.3.2")]
        except ValueError:
            bad.append((path, "找不到 5.3.1 关键字表"))
            continue
        got = set(re.findall(r"`([^`]+)`", sec))
        if got != want_kw:
            bad.append((path, "关键字表不一致: 缺 %s, 多 %s" %
                        (sorted(want_kw - got), sorted(got - want_kw))))
        want_ctx = {
            "then", "else", "in", "with", "as", "from", "requires", "ensures",
            "extern", "import", "export", "retval", "this", "slow", "main",
        }
        try:
            ctx = s[s.index("5.3.3"):s.index("5.3.4")]
        except ValueError:
            bad.append((path, "找不到 5.3.3 上下文关键字表"))
            continue
        missing_ctx = sorted(w for w in want_ctx if ("`" + w + "`") not in ctx)
        if missing_ctx:
            bad.append((path, "上下文关键字表缺少: %s" % missing_ctx))

    src = io.open("src/runtime/builtins.cpp", encoding="utf-8").read()
    m = re.search(r"static const std::vector<BuiltinEntry> table = \{(.*?)\n  \};",
                  src, re.S)
    want_b = set(re.findall(r'\{"([A-Za-z_.][A-Za-z0-9_.]*)"\s*,\s*-?\d+\s*,',
                            m.group(1))) if m else set()
    if not want_b:
        bad.append(("src/runtime/builtins.cpp", "找不到 builtin_table"))
    for path in ("docs/spec/16-stdlib.zh.md", "docs/spec/16-stdlib.md"):
        s = io.open(path, encoding="utf-8").read()
        try:
            start = s.index("**Global functions" if ".zh." not in path else "**全局函数")
            sec = s[start:s.index("16.2.2", start)]
        except ValueError:
            bad.append((path, "找不到 16.2 内建函数表"))
            continue
        got = set()
        module_labels = {"index", "list", "map", "os", "set", "time"}
        for line in sec.splitlines():
            if not line.startswith("|"):
                continue
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            for cell in cells[:2]:
                if cell.startswith("`") and cell.endswith("`"):
                    name = cell[1:-1]
                    # 全局表名在第一列; 模块表第一列是模块标签, 第二列才是名。
                    if name not in module_labels:
                        got.add(name)
        if got != want_b:
            bad.append((path, "内建函数表不一致: 缺 %s, 多 %s" %
                        (sorted(want_b - got), sorted(got - want_b))))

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

    bad_tables = check_tables()
    if bad_tables:
        rc = 1
        print("关键字表 / 内建函数表不一致 %d 处:" % len(bad_tables))
        for p, msg in bad_tables:
            print("  %s  %s" % (p, msg))
    else:
        print("关键字表与内建函数表: 全部和实现一致")

    return rc


if __name__ == "__main__":
    sys.exit(main())
