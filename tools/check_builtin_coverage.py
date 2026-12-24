"""内建函数有没有被用例碰到。

内建只有 21 个, 但它们是"宿主能力 + 值内部表示"那部分, 出问题最不容易发现 ——
比如 map.has 曾经因为缺一个 import 而从来没法调用, 却没有任何用例碰过它。

统计口径是"名字在 goal/programs 或 lib/std 的源码里出现过"。标准库会调用
一部分内建, 所以这个口径能覆盖到实际使用面。

只报"完全没出现过"的, 不追求每个内建都有独立用例 —— 有些(如 io.write_err)
需要外部环境。
"""

import io
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)


def builtin_names():
    src = io.open("src/runtime/builtins.cpp", encoding="utf-8").read()
    # 只认 builtin_table 的表体: 文件其它位置也有 {"...", ...} 形状的字面量
    # (后缀 "th"、类型名列表等), 扫全文会把它们误算成内建。
    m = re.search(r"static const std::vector<BuiltinEntry> table = \{(.*?)\n  \};",
                  src, re.S)
    body = m.group(1) if m else src
    # 表里的条目形如 {"name", arity, fn, cost, effect, sig}
    return sorted(set(re.findall(r'\{"([A-Za-z_.][A-Za-z0-9_.]*)"\s*,\s*-?\d+\s*,', body)))


def main():
    names = builtin_names()
    corpus = ""
    for pat in ["goal/groups/*.vela", "goal/programs/*.vela", "lib/std/*.vela"]:
        for f in glob.glob(pat):
            corpus += io.open(f, encoding="utf-8").read()

    missing = [n for n in names if n not in corpus]
    print("内建 %d 个, 没被任何用例或标准库提到的 %d 个" % (len(names), len(missing)))
    if missing:
        for n in missing:
            print("  " + n)
        return 1
    print("每一个都至少被用到过一次")
    return 0


if __name__ == "__main__":
    sys.exit(main())
