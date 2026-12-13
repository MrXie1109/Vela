"""检查 --explain 的输出字段和规范 12.6.2 的表格是否一致。

规范 12.6.2 有一张表, 列了 --explain 必须/应当输出哪些字段。这张表和实现是
两份独立维护的东西: 加了字段没写进表、或者表里写了没实现, 都不会有人发现。

上一轮就抓到过一次 —— 表里有 deps/io/wall, 实现里一个都没有。

做法: 从 12.6.2 的表格里抽字段名, 跑一个会用到各种特性的程序, 看输出里
是不是每个字段都有。`deps` 是明确"不要求"的, 跳过。
"""

import io
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VELA = os.path.join(ROOT, "build", "vela.exe")
SPEC = os.path.join(ROOT, "docs", "spec", "12-evaluation.md")

# 规范明确说不要求的字段(12.6.2a)
NOT_REQUIRED = {"deps"}

# 用来触发的程序: 要有绑定、循环、并行、IO、函数 —— 覆盖所有字段的产生条件
PROBE = """import std.fs
import std.time

slow(n: Int) -> Int =
  *time.sleep_ms(20)
  n * 2

main() =
  a = slow(1)
  b = slow(2)
  xs = for i in [1, 2, 3, 4] if i % 2 == 0 => slow(i)
  *fs.write_file("build/_explain_probe.txt", "x")
  _ = *fs.read_file("build/_explain_probe.txt")
  *fs.remove_file("build/_explain_probe.txt")
  *print(Str(a + b + length(xs)))
"""


def spec_fields():
    """从 12.6.2 的表格里抽字段名"""
    text = io.open(SPEC, encoding="utf-8").read()
    m = re.search(r"12\.6\.2 .*?\n\n(.*?)\n\n", text, re.S)
    if not m:
        return []
    out = []
    for line in m.group(1).split("\n"):
        if not line.strip().startswith("|"):
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        # 表头 (中英两版都要认) 和分隔行不是字段。
        if len(cells) < 2 or cells[0] in ("字段", "Field", "---"):
            continue
        if set(cells[0]) <= {"-"}:
            continue
        name = cells[0].strip("`")
        if not name or name in ("字段", "Field"):
            continue
        out.append(name)
    return out


def main():
    fields = spec_fields()
    if not fields:
        print("规范 12.6.2 里找不到字段表")
        return 1

    path = os.path.join(ROOT, "build", "_explain_probe.vela")
    io.open(path, "w", encoding="utf-8").write(PROBE)
    p = subprocess.run([VELA, path, "--explain"], capture_output=True,
                       text=True, timeout=60, cwd=ROOT)
    out = p.stderr
    if "[explain]" not in out:
        print("程序没产出 --explain 输出, 退出码 %d" % p.returncode)
        print((out or p.stdout).strip()[:300])
        return 1

    printed = set()
    for line in out.split("\n"):
        m = re.match(r"\s+([a-z]+):", line)
        if m:
            printed.add(m.group(1))

    missing = [f for f in fields if f not in NOT_REQUIRED and f not in printed]
    print("规范要求 %d 个字段, 实际输出 %d 个: %s"
          % (len(fields) - len(NOT_REQUIRED), len(printed), " ".join(sorted(printed))))
    if missing:
        print("缺 %d 个: %s" % (len(missing), " ".join(missing)))
        return 1
    print("字段齐了")
    return 0


if __name__ == "__main__":
    sys.exit(main())
