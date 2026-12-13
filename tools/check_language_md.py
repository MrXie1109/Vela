"""把 docs/language.md 里的代码块当 REPL doctest 跑。

块里 `vela> ` 开头的是输入，其余行是期望输出：

    vela> add(a, b) = a + b
    add = fn(Any, Any) -> Any
    vela> add(1, 2)
    = 5

用 REPL 而不是「抽出来写成文件 + 找 main()」，是因为这样**片段也能验证** ——
`1 + 1` 这种单独一行没有 main，以前只能跳过、靠人眼看。现在每一行输入都有
一个期望，对不上就是文档错了。

期望行里出现 `Error` 或 `Traceback` 的块，当作错误示例：比对 stderr。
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


def blocks_of(path):
    text = io.open(path, encoding="utf-8").read()
    return re.findall(r"```vela\n(.*?)```", text, re.S)


def split_block(block):
    """块 -> (喂给 REPL 的行, 期望输出的行)。

    `vela> x` 是输入; `  ... x` 是多行输入的续行; 单独一个 `  ...` 是结束
    多行块的那个空行。剩下的非空行都是期望输出。
    """
    feed, want = [], []
    for raw in block.split("\n"):
        line = raw.rstrip("\r")
        if line.startswith("vela> "):
            feed.append(line[6:])
        elif line.startswith("  ... "):
            feed.append(line[6:])
        elif line.rstrip() == "  ...":
            feed.append("")
        elif line.strip() == "":
            continue
        else:
            want.append(line.rstrip())
    return feed, want


def repl_output(feed):
    """跑一遍 REPL, 剥掉它自己的提示回显, 返回 (stdout 行, stderr 全文)。"""
    p = subprocess.run(
        [VELA],
        input="\n".join(feed) + "\n",
        capture_output=True,
        text=True,
        timeout=120,
        cwd=ROOT,
    )
    out = []
    for raw in p.stdout.split("\n"):
        line = raw.rstrip("\r")
        if line.startswith("vela> ") or line.startswith("  ... "):
            continue          # 回显的输入
        if line.rstrip() == "  ...":
            continue
        out.append(line.rstrip())
    while out and out[-1] == "":
        out.pop()
    return out, p.stderr or ""


def main():
    path = os.path.join(ROOT, "docs", "language.md")
    blocks = blocks_of(path)
    checked = skipped = 0
    fails = []

    for i, block in enumerate(blocks):
        feed, want = split_block(block)
        if not feed:
            skipped += 1
            continue
        got, err = repl_output(feed)
        checked += 1

        # 错误示例: 期望里出现异常名, 比对 stderr。
        # 一个块里可能既有正常输入也有报错的输入: 含异常名的期望行去 stderr
        # 里找, 其余照常和 stdout 比。
        err_lines = [w for w in want if "Error" in w or "Traceback" in w]
        ok_lines = [w for w in want if w not in err_lines]
        if err_lines:
            missing = [w for w in err_lines if w not in err]
            if missing:
                fails.append((i, "stderr 里没有", missing[0]))
                print("FAIL     b%02d  错误示例" % i)
                continue
            want = ok_lines
        if got != want:
            # 找出第一处不同的位置, 报告比整段更有用。
            diff = ""
            for k in range(max(len(got), len(want))):
                g = got[k] if k < len(got) else "<缺行>"
                w = want[k] if k < len(want) else "<缺行>"
                if g != w:
                    diff = "第 %d 行: 期望 %r, 实际 %r" % (k + 1, w, g)
                    break
            fails.append((i, diff, "\n".join(feed)[:80]))
            print("FAIL     b%02d  %s" % (i, diff))
        else:
            print("ok       b%02d  %s" % (i, " | ".join(want)[:70]))

    print()
    print("代码块 %d 个: 验证 %d, 跳过 %d（没有 REPL 输入）" % (len(blocks), checked, skipped))
    if fails:
        print("失败 %d 处:" % len(fails))
        for i, why, txt in fails:
            print("  b%02d  %s" % (i, why))
            print("       输入: %s" % txt.replace("\n", " / "))
        return 1
    print("文档里的例子全部对得上")
    return 0


if __name__ == "__main__":
    sys.exit(main())
