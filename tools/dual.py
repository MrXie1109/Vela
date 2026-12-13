#!/usr/bin/env python3
"""双引擎对拍: 树遍历 (--tree-walk) vs 字节码 (--vm)。

用法:
    python tools/dual.py                # 跑 goal/programs 下所有 NN_*.vela
    python tools/dual.py 05             # 只跑名字以 05 开头的
    python tools/dual.py 05 11          # 也可以给多个前缀

VELA 环境变量指向解释器, 默认找 build/vela.exe, 再退到 PATH 里的 `vela`。

判据 (两边各跑一遍, 逐项比):
    退出码        必须相同
    stdout        必须逐字节相同
    stderr        只比"有没有": 都为空, 或者都非空。措辞不一样不算错。
    --explain     只比两边共有的键, 且跳过 wall: (耗时天然不同)

字节码引擎还没链进来 (弱符号没定义) 时, --vm 会以退出码 2 + "尚未就绪" 认输,
这种情况下整个用例记 SKIP, 不算失败 —— 那是状态, 不是分歧。

有 DIFF 就退出码 1。
"""

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROGRAMS = os.path.join(ROOT, "goal", "programs")

# 字节码引擎没链接时的暗号, 见 src/main.cpp 的 run_with_engine()
NOT_READY = "字节码引擎尚未就绪"
# 老二进制不认识 --vm 时, 会把它当成多余的文件参数
UNKNOWN_FLAG = "需要且只需要一个文件参数"

TIMEOUT = 60
# --explain 里不该拿来对拍的键:
#   wall  每次耗时不同
#   live  两个引擎的存活对象数, 是各自实现的内部计数, 本来就不该相等
SKIP_KEYS = ("wall", "live")

for _stream in (sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(errors="replace")
    except (AttributeError, ValueError, OSError):
        pass


def default_vela():
    """build/ 下的产物优先, 否则信任 PATH。"""
    for name in ("vela.exe", "vela"):
        path = os.path.join(ROOT, "build", name)
        if os.path.exists(path):
            return path
    return "vela"


VELA = os.environ.get("VELA") or default_vela()


def run(args):
    """跑一次, 原样返回 (退出码, stdout 字节, stderr 字节)。跑不起来就返回 None。"""
    try:
        r = subprocess.run([VELA] + args, capture_output=True, timeout=TIMEOUT)
        return r.returncode, r.stdout, r.stderr
    except FileNotFoundError:
        return None
    except subprocess.TimeoutExpired:
        return "timeout", b"", b""


def show(raw, limit=120):
    """诊断用的一行预览。"""
    text = raw.decode("utf-8", "replace").strip().replace("\n", " | ")
    return text[:limit]


def explain_keys(stderr):
    """把 [explain] 块拆成 {键: 值}。没有这个块就返回 {}。"""
    out = {}
    started = False
    for line in stderr.decode("utf-8", "replace").splitlines():
        stripped = line.strip()
        if stripped == "[explain]":
            started = True
            continue
        if not started:
            continue
        if not stripped:
            continue
        if ":" not in stripped:
            continue
        key, _, value = stripped.partition(":")
        key = key.strip()
        if key in SKIP_KEYS:
            continue
        out[key] = value.strip()
    return out


def diff_explain(tree_err, vm_err):
    """只比两边共有的键。返回 (不一致的键列表, 树独有, 字节码独有)。"""
    a = explain_keys(tree_err)
    b = explain_keys(vm_err)
    common = [k for k in a if k in b]
    bad = [k for k in common if a[k] != b[k]]
    only_a = [k for k in a if k not in b]
    only_b = [k for k in b if k not in a]
    return bad, only_a, only_b


def not_ready(stderr):
    text = stderr.decode("utf-8", "replace")
    return NOT_READY in text or UNKNOWN_FLAG in text


def compare(src):
    """对拍一个用例。返回 (verdict, detail, reasons, key_notes)。"""
    tree = run([src, "--tree-walk"])
    vm = run([src, "--vm"])

    if tree is None or vm is None:
        return "SKIP", "找不到 %r" % VELA, [], None
    if tree == "timeout" or vm == "timeout":
        return "DIFF", "超时 %ds" % TIMEOUT, ["超时"], None
    if not_ready(vm[2]):
        return "SKIP", "字节码引擎未就绪", [], None

    et, out_t, err_t = tree
    ev, out_v, err_v = vm

    reasons = []
    if et != ev:
        reasons.append("exit tree=%s vm=%s" % (et, ev))
    if out_t != out_v:
        reasons.append("stdout 不一致")
    if bool(err_t) != bool(err_v):
        reasons.append("stderr 一边空一边非空")

    # --explain 单独再跑一对: 它往 stderr 写, 混在上面那次里没法单独比
    key_note = None
    x_tree = run([src, "--tree-walk", "--explain"])
    x_vm = run([src, "--vm", "--explain"])
    if x_tree and x_vm and x_tree != "timeout" and x_vm != "timeout":
        if x_tree[0] == 0 and x_vm[0] == 0:
            bad, only_t, only_v = diff_explain(x_tree[2], x_vm[2])
            if bad:
                reasons.append("explain 不一致: %s" % ", ".join(bad))
            if only_t or only_v:
                key_note = (only_t, only_v)
            if x_tree[1] != x_vm[1]:
                reasons.append("--explain 下 stdout 不一致")

    if reasons:
        return "DIFF", "  ".join(reasons), reasons, key_note
    return "same", "exit=%s" % et, [], key_note


def main(argv):
    if os.path.isdir(PROGRAMS):
        stems = sorted(
            f[:-5] for f in os.listdir(PROGRAMS)
            if f.endswith(".vela") and re.match(r"\d\d_", f)
        )
    else:
        print("vela: 找不到 %s" % PROGRAMS, file=sys.stderr)
        return 2

    prefixes = argv[1:]
    if prefixes:
        stems = [s for s in stems if any(s.startswith(p) for p in prefixes)]
        if not stems:
            print("vela: 没有哪个用例匹配 %s" % " ".join(prefixes), file=sys.stderr)
            return 2

    diffs = 0
    skips = 0
    key_notes = set()
    for stem in stems:
        src = os.path.join(PROGRAMS, stem + ".vela")
        try:
            verdict, detail, _reasons, key_note = compare(src)
        except Exception as exc:  # 对拍器自己出问题也要报出来, 不要静悄悄跳过
            verdict, detail, key_note = "DIFF", "对拍器内部错误: %s" % exc, None
        print("%-6s %-18s %s" % (verdict, stem, detail))
        if verdict == "DIFF":
            diffs += 1
        elif verdict == "SKIP":
            skips += 1
        if key_note:
            key_notes.add((tuple(key_note[0]), tuple(key_note[1])))

    same = len(stems) - diffs - skips
    print("\n%d same, %d diff, %d skip (共 %d 个用例)" % (same, diffs, skips, len(stems)))

    # explain 两边的键集本来就不一样 (树遍历有 live, 字节码有 code), 说一声免得误读
    for only_tree, only_vm in sorted(key_notes):
        print(
            "说明: explain 键集不同 —— 树遍历独有 %s, 字节码独有 %s (只比共有键)"
            % (", ".join(only_tree) or "无", ", ".join(only_vm) or "无")
        )

    return 1 if diffs else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
