"""检查文档里的相对链接是否指向真实存在的文件。

文档里的链接过时不会报错, 只会让人点开发现 404。改文件名、拆分/合并章节之后
最容易出现这个, 而且没人会逐个点。
"""

import io
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)

# [文字](目标) —— 只查相对路径, 跳过 URL 和纯锚点
LINK = re.compile(r"\[([^\]]*)\]\(([^)\s]+)\)")


def main():
    files = (glob.glob("*.md") + glob.glob("docs/*.md") +
             glob.glob("docs/**/*.md", recursive=True) + glob.glob("design/*.md"))
    bad = []
    total = 0
    for path in files:
        text = io.open(path, encoding="utf-8").read()
        # 先把 ``` 代码块整段换成等长空白（保留行号），否则代码里的
        # `fs[0](10)` 这种会被当成 [0](10) 链接。
        def blank_out(m):
            return re.sub(r"[^\n]", " ", m.group(0))
        scan = re.sub(r"```.*?```", blank_out, text, flags=re.S)
        for m in LINK.finditer(scan):
            target = m.group(2)
            if target.startswith("http://") or target.startswith("https://"):
                continue
            if target.startswith("#"):
                continue          # 同文件锚点, 不查
            target = target.split("#")[0]
            if not target:
                continue
            total += 1
            resolved = os.path.normpath(os.path.join(os.path.dirname(path), target))
            if not os.path.exists(resolved):
                line = scan[:m.start()].count("\n") + 1
                bad.append((path, line, m.group(1), target))

    print("%d 个相对链接" % total)
    if bad:
        print("死链 %d 处:" % len(bad))
        for p, ln, label, target in bad:
            print("  %s:%d  [%s](%s)" % (p, ln, label, target))
        return 1
    print("全部指向真实文件")
    return 0


if __name__ == "__main__":
    sys.exit(main())
