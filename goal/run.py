#!/usr/bin/env python3
"""goal 验收器。

用法:
    python goal/run.py                # 全部跑一遍
    python goal/run.py 05             # 只跑 05_parallel

VELA 环境变量指向解释器, 默认在 PATH 里找 `vela`。
"""

import io
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PROGRAMS = os.path.join(HERE, "programs")
GROUPS = os.path.join(HERE, "groups")
os.environ.setdefault("NO_COLOR", "1")
VELA = os.environ.get("VELA", "vela")


def stdout_of(cmd):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
        return r.returncode, r.stdout, r.stderr
    except FileNotFoundError:
        return None, "", "找不到 %r, 设 VELA 指向解释器" % cmd[0]
    except subprocess.TimeoutExpired:
        return None, "", "超时 60s"


def check_style(path):
    """优雅检查: 只查机械能查的。"""
    bad = []
    with open(path, encoding="utf-8") as f:
        for i, line in enumerate(f.read().splitlines(), 1):
            if len(line) > 100:
                bad.append("%d: 行宽 %d > 100" % (i, len(line)))
            if "\t" in line:
                bad.append("%d: 用了 tab" % i)
            stripped = line.lstrip(" ")
            indent = len(line) - len(stripped)
            if indent % 2:
                bad.append("%d: 缩进 %d 不是 2 的倍数" % (i, indent))
    return bad


def run_one(stem):
    src = os.path.join(PROGRAMS, stem + ".vela")
    style = check_style(src)
    code, got, err = stdout_of([VELA, src])

    # 期望失败用例: 同名 .fail 文件里写 stderr 必须包含的子串
    fail_path = os.path.join(PROGRAMS, stem + ".fail")
    if os.path.exists(fail_path):
        with open(fail_path, encoding="utf-8") as f:
            want_err = f.read().strip()
        if code is None:
            return False, "SKIP", err, style
        if code == 0:
            return False, "EXIT0", "期望失败但退出码是 0", style
        if want_err and want_err not in err:
            return False, "STDERR", "stderr 里没有 %r: %s" % (want_err, err.strip()[:300]), style
        if got:
            return False, "LEAK", "失败用例不该往 stdout 写东西: %r" % got[:200], style
        return True, "PASS", "(expected failure)", style

    # --explain 用例: 同名 .explain 文件里每行都要出现在 stderr, 退出码 0
    explain_path = os.path.join(PROGRAMS, stem + ".explain")
    if os.path.exists(explain_path):
        with open(explain_path, encoding="utf-8") as f:
            wants = [ln.strip() for ln in f.read().splitlines() if ln.strip()]
        code2, got2, err2 = stdout_of([VELA, src, "--explain"])
        if code2 != 0:
            return False, "EXIT", (err2.strip() or got2.strip())[:300], style
        missing = []
        for w in wants:
            if w.startswith("re:"):
                if not re.search(w[3:], err2, re.MULTILINE):
                    missing.append(w)
            elif w not in err2:
                missing.append(w)
        if missing:
            return False, "EXPLAIN", "stderr 缺: %r" % missing, style
        return True, "PASS", "(explain)", style

    want_path = os.path.join(PROGRAMS, stem + ".out")
    with open(want_path, encoding="utf-8") as f:
        want = f.read()

    if code is None:
        return False, "SKIP", err, style
    if code != 0:
        return False, "EXIT", (err.strip() or got.strip())[:400], style
    if got != want:
        return False, "DIFF", "want %r got %r" % (want, got), style
    if style:
        return False, "STYLE", "\n".join(style), style
    return True, "PASS", "", style


MARK_OUT = "# --- 期望输出 ---"
MARK_FAIL = "# --- 期望失败 ---"
MARK_EXPLAIN = "# --- 期望 explain ---"


def inline_expectations(path):
    """从文件末尾的注释块里取期望。

    组文件把期望内联在同一个文件里 —— 加一个 case 只动一个文件，不用在
    .vela 和 .out 之间配对。
    """
    out = {"out": None, "fail": None, "explain": None}
    if not os.path.exists(path):
        return out
    marks = {MARK_OUT: "out", MARK_FAIL: "fail", MARK_EXPLAIN: "explain"}
    cur, buf = None, []
    for ln in io.open(path, encoding="utf-8").read().split("\n"):
        st = ln.strip()
        if st in marks:
            if cur and buf:
                out[cur] = buf
            cur, buf = marks[st], []
            continue
        if cur is None:
            continue
        if st == "#":
            buf.append("")
        elif ln.lstrip().startswith("#"):
            b = ln.lstrip()[1:]
            buf.append(b[1:] if b.startswith(" ") else b)
        else:
            if buf:
                out[cur] = buf
            cur, buf = None, []
    if cur and buf:
        out[cur] = buf
    if out["out"] is not None:
        while out["out"] and out["out"][-1] == "":
            out["out"].pop()
    return out


def run_group(path, name):
    """跑一个组文件：期望内联在文件里。"""
    style = check_style(path)
    code, got, err = stdout_of([VELA, path])
    exp = inline_expectations(path)

    if exp["fail"] is not None:
        wants = [x for x in exp["fail"] if x.strip()]
        if code == 0:
            return False, "EXIT0", "期望失败但退出码是 0", style
        for w in wants:
            if w not in err:
                return False, "STDERR", "stderr 里没有 %r: %s" % (w, err.strip()[:300]), style
        return True, "PASS", "(expected failure)", style

    if code is None:
        return False, "SKIP", err, style
    if code != 0:
        return False, "EXIT", (err.strip() or got.strip())[:400], style
    if exp["out"] is not None:
        want = "".join(x + "\n" for x in exp["out"])
        if got.replace("\r\n", "\n") != want.replace("\r\n", "\n"):
            return False, "DIFF", "want %r got %r" % (want, got), style
    if style:
        return False, "STYLE", "\n".join(style), style
    return True, "PASS", "", style


def main():
    only = sys.argv[1] if len(sys.argv) > 1 else None
    stems = sorted(
        f[:-5] for f in os.listdir(PROGRAMS)
        if f.endswith(".vela") and re.match(r"\d\d_", f)
    )
    if only:
        stems = [s for s in stems if s.startswith(only)]

    fails = 0
    total = 0

    # 组文件：一组一个文件，里面若干 case，期望内联在末尾
    gnames = []
    if os.path.isdir(GROUPS):
        gnames = sorted(f[:-5] for f in os.listdir(GROUPS) if f.endswith(".vela"))
    if only:
        gnames = [g for g in gnames if g.startswith(only)]
    for g in gnames:
        total += 1
        ok, verdict, detail, style = run_group(os.path.join(GROUPS, g + ".vela"), g)
        print("%-4s %-20s %s" % (verdict, "group:" + g, detail.replace("\n", " | ")))
        if not ok:
            fails += 1

    # 旧结构：programs/ 下一个用例一个文件，期望在旁的 .out/.fail/.explain
    for stem in stems:
        total += 1
        ok, verdict, detail, style = run_one(stem)
        print("%-4s %-20s %s" % (verdict, stem, detail.replace("\n", " | ")))
        if not ok:
            fails += 1

    print("\n%d passed, %d failed" % (total - fails, fails))
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
