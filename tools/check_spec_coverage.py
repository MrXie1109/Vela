"""用例对规范的覆盖：每章有几条规范条款被用例明确引用。

用例头部常写「(8.5.3)」这种引用，说明它守的是哪一条。这个脚本统计一下，
看哪些章**完全没有**用例引用 —— 那些章要么不需要测试（前言、术语），
要么就是漏了。

不追求"每章都有"，只把沉默的章列出来让人看一眼。
"""

import io
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)

# 只看用例文件里的**注释行**，避免把数字字面量当成条款号
REF = re.compile(r"(?<![\w.])(\d{1,2})\.(\d{1,2})(?:\.(\d{1,2}))?(?![\w.])")

chapter_refs = {}   # 章号 -> set(完整条款号)
for path in sorted(glob.glob("goal/programs/*.vela")):
    text = io.open(path, encoding="utf-8").read()
    for line in text.split("\n"):
        stripped = line.strip()
        if not stripped.startswith("#"):
            continue
        for m in REF.finditer(stripped):
            ch = int(m.group(1))
            if ch > 17:
                continue
            key = m.group(0)
            chapter_refs.setdefault(ch, set()).add(key)

# 规范里实际有哪几章
chapters = {}
for p in sorted(glob.glob("docs/spec/*.md")):
    base = os.path.basename(p)
    m = re.match(r"(\d+)-(.+)\.md", base)
    if not m:
        continue
    chapters[int(m.group(1))] = m.group(2)

print("规范共 %d 章" % len(chapters))
print()
covered = sorted(chapter_refs)
silent = [c for c in sorted(chapters) if c not in chapter_refs and chapter_refs.get(c)]

for c in sorted(chapters):
    refs = chapter_refs.get(c)
    name = chapters[c]
    if refs:
        print("  %2d %-28s %2d 条被引用" % (c, name, len(refs)))
    else:
        print("  %2d %-28s —— 没有用例引用" % (c, name))

no_ref = [c for c in sorted(chapters) if not chapter_refs.get(c)]
print()
if no_ref:
    print("没有任何条款被引用的章: %s" % " ".join(str(c) for c in no_ref))
    print("(前言/术语/记法这类章不需要, 其余的值得看一眼)")
else:
    print("每一章都至少有一条条款被用例引用")
