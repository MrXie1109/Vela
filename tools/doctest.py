"""文档里的示例, 是 `doctest/` 下文件跑出来的真实 REPL 会话。

文档里看起来就是一段终端截图:

    ```console
    vela> print("hello")
    hello
    vela> 1 + 1
    = 2
    ```

`doctest/` 里只放纯代码 —— `vela> ` 和结果都是脚本生成的, 不手写:

    print("hello")
    1 + 1

**文档里不放任何标记。** 第 k 个 console 块对应 `doctest/<文档路径>/<k>.vela`:
`docs/language.md` 的第 3 段是 `doctest/language/03.vela`, `docs/stdlib/list.md`
的第 7 段是 `doctest/stdlib/list/07.vela`。中英两版共用同一份 —— 段落顺序相同,
编号就相同。

`doctest/xx/NN.vela` 首行写 `# expect-error` 表示"这段该报错", 有 stderr 才算过。
这类片段文档里显示成 `TypeError: ...`, 读者看不到那个标记。

加一段: 写一个 console 块 + 建编号文件, 跑一遍就填好。
删一段: 两处一起删, 后面的编号重排, 再跑一遍。

    python tools/doctest.py                    # 全部文档
    python tools/doctest.py docs/language.md   # 只修一份
"""

import io
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VELA = os.path.join(ROOT, "build2", "vela.exe")
if not os.path.exists(VELA):
    VELA = os.path.join(ROOT, "build", "vela.exe")

# 一个 console 块就是这个文档里的一段示例。
# 段前允许一行 `[//]: # (doctest/language/07)` 这样的隐藏标记。有标记就按
# 标记走, 没有才退回按位置编号 —— 标记写在文档里, 加减段落永远不会把后面的
# 示例挤错位。(`[//]: # (...)` 是 Markdown 的链接引用定义, 渲染后不显示。)
MARK = re.compile(r"^\[//\]: # \((?P<name>[\w./-]+)\)\n", re.M)
SEG = re.compile(
    r"(?:\[//\]: # \((?P<name>[\w./-]+)\)\n)?```console\n(?P<body>(?:(?!```).)*?)```\n",
    re.S)


def slug_of(md):
    rel = os.path.relpath(md, os.path.join(ROOT, "docs")).replace("\\", "/")
    if rel.endswith(".md"):
        rel = rel[:-3]
    if rel.endswith(".zh"):
        rel = rel[:-3]
    return rel


_CACHE = {}


def repl_session(path):
    """跑一段代码, 返回它作为 REPL 会话的完整文本（含 `vela> ` 提示符）。

    结果按文件缓存: 中英两版共用同一份 .vela, 每份都跑一遍是白花一倍时间。
    """
    key = os.path.abspath(path)
    if key in _CACHE:
        return _CACHE[key]
    src = io.open(path, encoding="utf-8").read()
    want_error = src.startswith("# expect-error")
    if want_error:
        src = src.split("\n", 1)[1]
    src = src.rstrip("\n") + "\n"
    try:
        p = subprocess.run([VELA], input=src, capture_output=True, text=True,
                           timeout=120, cwd=ROOT)
    except subprocess.TimeoutExpired:
        return None, "超时"
    lines = []
    for raw in (p.stdout or "").split("\n"):
        line = raw.rstrip("\r")
        if line.rstrip() == "  ...":
            continue          # 多行输入的结束符不回显给读者
        if line.rstrip() == "vela>":
            continue          # 空提交（片段里的空行）留一行空提示符没意义
        lines.append(line)
    while lines and lines[-1] == "":
        lines.pop()
    err = (p.stderr or "").rstrip("\n")
    if want_error:
        if not err:
            return None, "期望报错但没有"
        lines.append(err)
    elif p.returncode != 0 or err:
        if err:
            lines.append(err)
        return "\n".join(lines).strip(), err.split("\n")[0][:80]
    while lines and lines[-1] == "":
        lines.pop()
    _CACHE[key] = ("\n".join(lines), None)
    return _CACHE[key]


def fill(md_path):
    text = io.open(md_path, encoding="utf-8").read()
    segs = list(SEG.finditer(text))
    if not segs:
        return 0, 0, []
    slug = slug_of(md_path)
    bad = []
    out_text = text
    for k in range(len(segs) - 1, -1, -1):
        marked = segs[k].group("name")
        rel = marked if marked else "%s/%02d.vela" % (slug, k + 1)
        if not rel.endswith(".vela"):
            rel += ".vela"
        path = os.path.join(ROOT, "doctest", rel)
        if not os.path.exists(path):
            bad.append((rel, "缺少文件 doctest/" + rel))
            continue
        sess, problem = repl_session(path)
        if problem:
            bad.append((rel, problem))
        if sess is None:
            continue
        head = "[//]: # (%s)\n" % rel if marked else ""
        out_text = (out_text[:segs[k].start()] + head + "```console\n" + sess
                    + "\n```\n" + out_text[segs[k].end():])
    io.open(md_path, "w", encoding="utf-8", newline="").write(out_text)
    return len(segs), len(segs) - len(bad), bad


def main(argv):
    if len(argv) > 1:
        targets = argv[1:]
    else:
        targets = []
        for base, _dirs, files in os.walk(os.path.join(ROOT, "docs")):
            for f in sorted(files):
                if f.endswith(".md"):
                    targets.append(os.path.join(base, f))
        targets.sort()

    total = ok = 0
    problems = []
    for path in targets:
        rel = os.path.relpath(path, ROOT)
        n, good, bad = fill(path)
        if not n:
            continue
        total += n
        ok += good
        print("%-44s %3d 段, %3d 通过" % (rel, n, good))
        for name, why in bad:
            problems.append((rel, name, why))
            print("    FAIL  %-26s %s" % (name, why))

    print()
    print("共 %d 段, %d 通过" % (total, ok))
    if problems:
        print("失败 %d 处:" % len(problems))
        for rel, name, why in problems:
            print("  %s  %s" % (rel, name))
            print("      %s" % why)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
