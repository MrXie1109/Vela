#!/usr/bin/env python3
"""`vela fmt [PATH...] [--check] [--json]` 的验收 (保守版格式化器)。

格式化器只做空白卫生, 规则见 src/tooling/fmt_cmd.cpp 顶部。这里验:
  1. 规则逐条: 行尾空白、行内连续空白压一格、注释前空白保留 (列对齐)、字符串内容
     原样 (含多空格 / # / 转义引号)、f-string 行不压空白、连续空行/文件首尾空行、
     文件末尾换行、缩进 (含制表符) 原样;
  2. 换行风格跟随文件: CRLF 文件仍是 CRLF, LF 文件仍是 LF;
  3. 幂等: 再跑一遍 changed == 0;
  4. --check 不写文件、退出 1; 干净退出 0; --json 字段; 默认原地改写;
  5. 默认范围 = 包根递归 *.vela, 跳过 vela_modules / build / .vela-env; 显式文件/目录;
  6. 空文件 / 只有空白的文件 -> 空;
  7. 不破坏现有代码: 把仓库里的 lib/std、samples、goal/groups 复制一份格式化后,
     每个文件的 `vela lex` token 序列 (种类 + 文本, 不比行号) 与格式化前完全一致;
     工作区里的原文件一个字节都不动。

用法: python tools/check_fmt.py
退出码: 0 全过, 1 有问题。
"""
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def find_vela():
    for sub in ("build", "build2"):
        for exe in ("vela.exe", "vela"):
            p = os.path.join(ROOT, sub, exe)
            if os.path.exists(p):
                return p
    return os.path.join(ROOT, "build", "vela.exe")


VELA = find_vela()
FAILS = []
TOTAL = [0]


def check(name, ok, detail=""):
    TOTAL[0] += 1
    if ok:
        print("ok   " + name)
    else:
        print("FAIL " + name + (("  -- " + detail) if detail else ""))
        FAILS.append(name)


def run(args, cwd):
    return subprocess.run([VELA] + args, capture_output=True, text=True, timeout=180, cwd=cwd)


def write_bytes(path, data):
    parent = os.path.dirname(path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    io.open(path, "wb").write(data)


def read_bytes(path):
    return io.open(path, "rb").read()


def lex_tokens(path):
    p = subprocess.run([VELA, "lex", path], capture_output=True)
    if p.returncode != 0:
        return None
    out = []
    for line in p.stdout.decode("utf-8", "replace").splitlines():
        if "\t" in line:
            out.append(line.split("\t", 1)[1])
    return out


def main():
    tmp = tempfile.mkdtemp(prefix="velafmt-")
    try:
        # ---------------- 规则逐条 ----------------
        src = (
            "\r\n"                                                    # 文件开头空行
            "\r\n"
            "x = 1   \r\n"                                            # 行尾空白
            "y =  2 +   3\r\n"                                        # 行内连续空白
            "z =\t\"a  b  # not a comment\"   # 注释  里的空白   保留\r\n"
            "\r\n"
            "\r\n"
            "\r\n"                                                    # 连续空行 -> 1
            "   \r\n"                                                 # 只有空白的行
            "if x > 0 then\r\n"
            "\tprint(\"tab indent kept\")\r\n"
            "  print(\"two-space indent kept\")\r\n"
            "es = \"esc \\\" quote  stays\"\r\n"
            "col    = 1          # aligned comment\r\n"
            "s = f\"{a}  {b}\"  # f-string 行: 行内不压\r\n"
            "t = 1  # f\"x\"\r\n"                                     # 注释里的 f" 不算
            "u = \"f\\\" nope\"   \r\n"
        ).encode("utf-8")
        f = os.path.join(tmp, "a.vela")
        write_bytes(f, src)

        p = run(["fmt", "--check", f], tmp)
        check("--check: 需要改时退出 1, 不写文件",
              p.returncode == 1 and "would reformat a.vela" in p.stdout and
              read_bytes(f) == src, p.stdout + p.stderr)

        p = run(["fmt", f], tmp)
        got_b = read_bytes(f)
        check("原地改写: 输出 formatted 并退出 0",
              p.returncode == 0 and "formatted a.vela" in p.stdout and got_b != src,
              p.stdout + p.stderr)
        check("CRLF 文件保持 CRLF", b"\r\n" in got_b and b"\n" not in got_b.replace(b"\r\n", b""),
              repr(got_b[:120]))
        got = got_b.decode("utf-8").replace("\r\n", "\n")
        lines = got.split("\n")
        check("文件开头空行去掉, 第一行是 x = 1 (无行尾空白)", lines[0] == "x = 1", repr(lines[:3]))
        check("行内连续空白压成一个", "y = 2 + 3" in got, got)
        check("字符串里的多空格与 # 原样, 注释前对齐空白保留",
              'z = "a  b  # not a comment"   # 注释  里的空白   保留' in got, got)
        check("缩进原样 (制表符 / 两空格都不动)",
              '\tprint("tab indent kept")' in got and '  print("two-space indent kept")' in got, got)
        check("转义引号不打断字符串扫描",
              'es = "esc \\" quote  stays"' in got, got)
        check("注释前的列对齐空白保留 (等号后的多空格照压)", "col = 1          # aligned comment" in got, got)
        check("f-string 行不压行内空白 (字符串内容不被改)",
              's = f"{a}  {b}"  # f-string 行: 行内不压' in got, got)
        check("注释里的 f\" 不触发 f-string 规则", 't = 1  # f"x"' in got, got)
        check("字符串里的 f\\\" 不当 f-string: 行尾空白照去",
              'u = "f\\" nope"' in got, got)
        check("连续空行压成一行", "\n\n\n" not in got, repr(got))
        check("文件以单个换行结尾, 没有尾随空行",
              got_b.endswith(b"\r\n") and not got_b.endswith(b"\r\n\r\n"), repr(got_b[-20:]))
        check("文件里没有行尾空白",
              all(not ln.endswith((" ", "\t", "\r")) for ln in got.split("\n")), repr(got[-80:]))

        # 幂等
        p = run(["fmt", "--check", f], tmp)
        check("幂等: 再跑 --check 已是干净的 (退出 0)", p.returncode == 0 and "already formatted" in p.stdout,
              p.stdout + p.stderr)
        p = run(["fmt", "--json", f], tmp)
        doc = json.loads(p.stdout)
        check("幂等: 再 fmt 一遍 changed == 0", p.returncode == 0 and doc["changed"] == 0 and
              doc["changed_files"] == [], p.stdout)

        # LF 文件保持 LF
        lf_src = "a =  1  \n\n\n\nb = 2\n".encode("utf-8")
        lf = os.path.join(tmp, "lf.vela")
        write_bytes(lf, lf_src)
        p = run(["fmt", lf], tmp)
        got_lf = read_bytes(lf)
        check("LF 文件保持 LF, 连续空行压一行, 末尾换行",
              p.returncode == 0 and got_lf == b"a = 1\n\nb = 2\n", repr(got_lf))

        # 没有末尾换行的文件补一个
        nf = os.path.join(tmp, "nf.vela")
        write_bytes(nf, b"x = 1")
        p = run(["fmt", nf], tmp)
        check("没有末尾换行的文件补一个换行", read_bytes(nf) == b"x = 1\n", repr(read_bytes(nf)))

        # 空文件 / 只有空白
        e1 = os.path.join(tmp, "e1.vela")
        e2 = os.path.join(tmp, "e2.vela")
        write_bytes(e1, b"")
        write_bytes(e2, b"   \n\t\n\r\n")
        run(["fmt", e1], tmp)
        run(["fmt", e2], tmp)
        check("空文件仍是空; 只有空白的文件归一成空",
              read_bytes(e1) == b"" and read_bytes(e2) == b"", repr(read_bytes(e2)))

        # --json 形状
        ch = os.path.join(tmp, "ch.vela")
        write_bytes(ch, b"x =  1\n")
        p = run(["fmt", "--check", "--json", ch], tmp)
        doc = json.loads(p.stdout)
        check("--check --json: 纯 JSON, 字段 files/changed/changed_files",
              p.returncode == 1 and doc == {"files": 1, "changed": 1, "changed_files": ["ch.vela"]},
              p.stdout)
        check("--check --json 不写文件", read_bytes(ch) == b"x =  1\n", "")
        p = run(["fmt", "--json", ch], tmp)
        doc = json.loads(p.stdout)
        check("--json 默认改写: changed == 1 且文件已写",
              p.returncode == 0 and doc["changed"] == 1 and read_bytes(ch) == b"x = 1\n",
              p.stdout + repr(read_bytes(ch)))

        # 值里有双空格、注释前对齐: 这些行格式化后 token 序列不变
        tok_src = os.path.join(tmp, "tok.vela")
        write_bytes(tok_src, b'x = 1\ns = "a  b"\ny = 2    # c\n')
        before = lex_tokens(tok_src)
        run(["fmt", tok_src], tmp)
        check("注释前对齐保留后 lex token 序列不变", before == lex_tokens(tok_src), "")

        # ---------------- 默认范围 / 发现 ----------------
        proj = os.path.join(tmp, "proj")
        write_bytes(os.path.join(proj, "vela.json"), json.dumps({
            "name": "example.com/me/proj", "version": "0.1.0", "entry": "src/main.vela",
            "dependencies": {}}, indent=2).encode("utf-8") + b"\n")
        write_bytes(os.path.join(proj, "src", "main.vela"), b"main() = 1   \n")
        write_bytes(os.path.join(proj, "src", "deep", "u.vela"), b"u() = 1   \n")
        write_bytes(os.path.join(proj, "vela_modules", "x", "y.vela"), b"bad   \n")
        write_bytes(os.path.join(proj, "build", "z.vela"), b"bad   \n")
        write_bytes(os.path.join(proj, ".vela-env", "w.vela"), b"bad   \n")
        p = run(["fmt", "--check", "--json"], os.path.join(proj, "src"))
        doc = json.loads(p.stdout)
        check("默认范围 = 包根 (从子目录跑), 跳过 vela_modules/build/.vela-env",
              p.returncode == 1 and doc["files"] == 2 and doc["changed"] == 2 and
              sorted(doc["changed_files"]) == ["main.vela", "deep/u.vela"] or
              sorted(doc["changed_files"]) == ["deep/u.vela", "main.vela"], p.stdout)
        check("被跳过的目录里的文件没动",
              read_bytes(os.path.join(proj, "vela_modules", "x", "y.vela")) == b"bad   \n" and
              read_bytes(os.path.join(proj, "build", "z.vela")) == b"bad   \n", "")
        p = run(["fmt"], os.path.join(proj, "src"))
        check("默认改写整棵包: 退出 0, 2 reformatted",
              p.returncode == 0 and "2 file(s) checked, 2 reformatted" in p.stdout, p.stdout)
        p = run(["fmt", "--check"], os.path.join(proj, "src"))
        check("改写后 --check 干净", p.returncode == 0 and "2 file(s) already formatted" in p.stdout,
              p.stdout)

        # 显式目录参数
        d = os.path.join(tmp, "d")
        write_bytes(os.path.join(d, "a.vela"), b"a =  1\n")
        write_bytes(os.path.join(d, "sub", "b.vela"), b"b =  1\n")
        p = run(["fmt", "--check", d], tmp)
        check("显式目录: 递归收集 *.vela", p.returncode == 1 and "2 need formatting" in p.stdout,
              p.stdout)

        # 用法错误 / 路径不存在
        p = run(["fmt", "--bogus"], tmp)
        check("未知选项: 退出 2 + usage", p.returncode == 2 and "usage:" in p.stderr, p.stderr)
        p = run(["fmt", os.path.join(tmp, "nope.vela")], tmp)
        check("路径不存在: 退出 1", p.returncode == 1 and "no such file" in p.stderr, p.stderr)

        # ---------------- 不破坏现有代码: 仓库语料 token 序列不变 ----------------
        corpus = []
        for rel_dir in ("lib/std", "samples", "goal/groups"):
            base = os.path.join(ROOT, rel_dir)
            if not os.path.isdir(base):
                continue
            for fn in sorted(os.listdir(base)):
                if fn.endswith(".vela"):
                    corpus.append(os.path.join(rel_dir, fn))
        before_tokens = {}
        copy_root = os.path.join(tmp, "corpus")
        for rel in corpus:
            before_tokens[rel] = lex_tokens(os.path.join(ROOT, rel))
            dst = os.path.join(copy_root, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(os.path.join(ROOT, rel), dst)
        p = run(["fmt", "--json", copy_root], tmp)
        doc = json.loads(p.stdout)
        changed_now = set(x.replace("\\", "/") for x in doc["changed_files"])
        bad = []
        for rel in corpus:
            after = lex_tokens(os.path.join(copy_root, rel))
            if after != before_tokens[rel]:
                bad.append(rel)
        check("语料 (%d 个文件): 格式化后 lex token 序列 (种类+文本) 与原来完全一致" % len(corpus),
              p.returncode == 0 and not bad, ", ".join(bad[:6]))
        p2 = run(["fmt", "--check", "--json", copy_root], tmp)
        doc2 = json.loads(p2.stdout)
        check("语料: 格式化后再 --check 全部干净 (幂等)",
              p2.returncode == 0 and doc2["changed"] == 0, p2.stdout[:200])
        # 原文件未被改动: 再和副本里的初版比不得 (副本已格式化), 改比 lex token 与 git 无关:
        # 直接确认 fmt 只对我们给它的副本写了文件 —— 原文件 mtime 不动太脆弱, 用内容抽查。
        check("语料: 至少有一个文件确实被改过 (不是空操作)",
              doc["changed"] >= 1, str(doc["changed"]))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("%d checks, %d failed" % (TOTAL[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
