#!/usr/bin/env python3
"""`vela check` 的验收: 只编译不执行, 诊断有两种出口 (人读 / --json)。

覆盖:
  1. 合法文件 -> 退出 0, stdout 一行 ok:, 且**没有执行** main (无副作用);
  2. 包里无参数 -> 检查 vela.json 的 entry, 连同导入的模块一起数;
  3. 类型错 -> 退出 1, stderr 是 SyntaxError/TypeError 那套人读格式;
  4. 语法错 -> 退出 1, kind=syntax;
  5. 导入找不到 / 越界 -> 退出 1, kind=load; 导入的模块语法错也算诊断;
  6. --json -> stdout 只有一份 JSON, 字段齐全 (col 保留为 null, 不带列为 null 之外的假值);
  7. 未知选项 / 不在包里又没给文件 -> 退出 2 + usage;
  8. --no-cache 照常被接受 (全局开关)。

用法: python tools/check_check.py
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
    return subprocess.run([VELA] + args, capture_output=True, text=True, timeout=120, cwd=cwd)


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    io.open(path, "w", encoding="utf-8", newline="\n").write(text)


def manifest(root, name="example.com/demo/pkg", entry="src/main.vela"):
    write(os.path.join(root, "vela.json"),
          json.dumps({"name": name, "version": "0.1.0", "entry": entry,
                      "description": "", "dependencies": {}}, indent=2) + "\n")


GOOD = '''\
add(a: Int, b: Int) -> Int = a + b

main() =
  print("SIDE EFFECT " + Str(add(1, 2)))
'''

TYPE_BAD = '''\
add(a: Int, b: Int) -> Int = a + b

main() =
  print(Str(add("x", 2)))
'''

SYNTAX_BAD = '''\
main() =
  x = = 1
'''

# 导入的模块里有语法错: 主文件本身过得去, 加载器过不去, check 要报出来。
DEP_BAD = '''\
util(x) =
  x +
'''

GOOD_DEP = '''\
util(x: Int) -> Int = x * 2

main() =
  print(Str(util(21)))
'''


def main():
    tmp = tempfile.mkdtemp(prefix="vela-check-")
    try:
        proj = os.path.join(tmp, "proj")
        manifest(proj)
        write(os.path.join(proj, "src", "main.vela"),
              "import \"./util\"\n\nmain() =\n  print(Str(util(21)))\n")
        write(os.path.join(proj, "src", "util.vela"), "util(x: Int) -> Int = x * 2\n")

        # 1. 合法文件: 退出 0, 不执行 main
        f = os.path.join(tmp, "good.vela")
        write(f, GOOD)
        p = run(["check", f], tmp)
        check("合法文件退出 0", p.returncode == 0, p.stderr)
        check("stdout 是 ok 行", p.stdout.strip().startswith("ok:") and "1 file(s)" in p.stdout,
              repr(p.stdout))
        check("没有执行 main (无副作用)", "SIDE EFFECT" not in p.stdout + p.stderr)
        check("stderr 为空", p.stderr == "", repr(p.stderr))

        # 2. 包模式: 无参数 = 检查 entry, 计数包含导入的模块
        p = run(["check"], proj)
        check("包模式退出 0", p.returncode == 0, p.stderr + p.stdout)
        check("包模式数到了导入模块", "1 file(s), 2 module(s) checked" in p.stdout, repr(p.stdout))
        # 从包内子目录跑也能找到包根
        p = run(["check"], os.path.join(proj, "src"))
        check("包内子目录也能找到包根", p.returncode == 0 and "2 module(s)" in p.stdout,
              p.stderr + p.stdout)

        # 3. 类型错: 人读诊断 + 退出 1
        f = os.path.join(tmp, "bad_type.vela")
        write(f, TYPE_BAD)
        p = run(["check", f], tmp)
        check("类型错退出 1", p.returncode == 1, str(p.returncode))
        check("人读诊断是 TypeError", "TypeError" in p.stderr and "expects Int" in p.stderr, p.stderr)
        check("失败时 stdout 无 ok 行", "ok:" not in p.stdout, repr(p.stdout))

        # 4. 语法错
        f = os.path.join(tmp, "bad_syntax.vela")
        write(f, SYNTAX_BAD)
        p = run(["check", f], tmp)
        check("语法错退出 1", p.returncode == 1, str(p.returncode))
        check("人读诊断是 SyntaxError", "SyntaxError" in p.stderr, p.stderr)

        # `|>` 后的 `?` 是普通后缀 try: `x |> f?` 等价于 `(x |> f)?`，合法。
        f = os.path.join(tmp, "pipe_try.vela")
        write(f, "f(x: Int) -> Int = x + 1\n\nmain() = print(Str(1 |> f?))\n")
        p = run(["check", f], tmp)
        check("|> 后的 ? 是普通后缀 try", p.returncode == 0, p.stderr)

        # 多级 `|>` 只在末尾写 `?` 不会提前终止: Err 作为普通实参传给 g。
        f = os.path.join(tmp, "pipe_try_trap.vela")
        write(f,
              "type Result('T) = Ok('T) | Err(Str)\n"
              "f(x: Int) -> Result(Int) = if x == 0 then Err(\"bad\") else Ok(x)\n"
              "g(x: Int) -> Int = x + 1\n\n"
              "main() = print(Str(0 |> f |> g?))\n")
        p = run(["check", f], tmp)
        check("多级 |> 末尾 ? 不提前终止 (TypeError)", p.returncode == 1 and
              "TypeError" in p.stderr and "expects Int" in p.stderr, p.stderr)

        # 5. --json: stdout 只有 JSON, 字段齐全
        f = os.path.join(tmp, "bad_type.vela")
        p = run(["check", "--json", f], tmp)
        ok_json = True
        try:
            doc = json.loads(p.stdout)
        except Exception as e:  # noqa: BLE001
            ok_json = False
            doc = None
            detail = "stdout 不是纯 JSON: %r (%s)" % (p.stdout[:200], e)
        else:
            detail = ""
        check("--json stdout 是纯 JSON", ok_json, detail)
        if doc is not None:
            d = (doc.get("diagnostics") or [{}])[0]
            check("json ok=false", doc.get("ok") is False and p.returncode == 1)
            check("json 带 file/line/kind/message",
                  d.get("file", "").endswith("bad_type.vela") and d.get("line") == 4 and
                  d.get("kind") == "type" and "expects Int" in d.get("message", ""),
                  json.dumps(d, ensure_ascii=False))
            check("json 带 col 保留字段 (null) 与 severity",
                  "col" in d and d.get("col") is None and d.get("severity") == "error",
                  json.dumps(d, ensure_ascii=False))
            check("json 模式下 stderr 为空", p.stderr == "", repr(p.stderr))

        p = run(["check", "--json", os.path.join(tmp, "good.vela")], tmp)
        doc = json.loads(p.stdout)
        check("json 通过: ok=true, diagnostics=[]",
              p.returncode == 0 and doc.get("ok") is True and doc.get("diagnostics") == [],
              p.stdout)

        # 导入找不到 / 越界 / 导入的模块语法错
        f = os.path.join(tmp, "bad_import.vela")
        write(f, "import \"./does_not_exist\"\n\nmain() = print(\"x\")\n")
        p = run(["check", "--json", f], tmp)
        doc = json.loads(p.stdout) if p.stdout.strip().startswith("{") else {"diagnostics": []}
        d = (doc.get("diagnostics") or [{}])[0]
        check("导入找不到: kind=load", p.returncode == 1 and d.get("kind") == "load" and
              "file not found" in d.get("message", ""), p.stderr + p.stdout)

        f = os.path.join(tmp, "bad_dep.vela")
        write(f, "import \"./dep_bad\"\n\nmain() = print(\"x\")\n")
        write(os.path.join(tmp, "dep_bad.vela"), DEP_BAD)
        p = run(["check", "--json", f], tmp)
        doc = json.loads(p.stdout) if p.stdout.strip().startswith("{") else {"diagnostics": []}
        d = (doc.get("diagnostics") or [{}])[0]
        check("导入模块的语法错报成 syntax 且指向那个文件",
              p.returncode == 1 and d.get("kind") == "syntax" and
              d.get("file", "").endswith("dep_bad.vela"), p.stdout + p.stderr)

        # 包内越界 (spec 18.7.2): 放在 vela_modules 下的包不能 import 包外文件
        pkg = os.path.join(proj, "vela_modules", "example.com", "demo", "dep")
        os.makedirs(pkg, exist_ok=True)
        write(os.path.join(pkg, "vela.json"),
              json.dumps({"name": "example.com/demo/dep", "version": "1.0.0",
                          "entry": "src/d.vela", "description": "", "dependencies": {}}, indent=2) + "\n")
        write(os.path.join(pkg, "src", "d.vela"), "import \"../../../../../../good\"\n\nmain() = print(\"d\")\n")
        p = run(["check", "--json", os.path.join(pkg, "src", "d.vela")], tmp)
        doc = json.loads(p.stdout) if p.stdout.strip().startswith("{") else {"diagnostics": []}
        d = (doc.get("diagnostics") or [{}])[0]
        check("包内导入越界: kind=load", p.returncode == 1 and d.get("kind") == "load" and
              "escapes the package root" in d.get("message", ""), p.stdout + p.stderr)

        # 循环导入
        write(os.path.join(tmp, "cyc_a.vela"), "import \"./cyc_b\"\n\nmain() = print(\"a\")\n")
        write(os.path.join(tmp, "cyc_b.vela"), "import \"./cyc_a\"\n\nb() = 1\n")
        p = run(["check", "--json", os.path.join(tmp, "cyc_a.vela")], tmp)
        doc = json.loads(p.stdout) if p.stdout.strip().startswith("{") else {"diagnostics": []}
        d = (doc.get("diagnostics") or [{}])[0]
        check("循环导入: kind=load, 消息有 circular import", p.returncode == 1 and
              d.get("kind") == "load" and "circular import" in d.get("message", ""),
              p.stdout + p.stderr)

        # 多文件: 目录参数递归收集 *.vela, 一个坏的全批失败
        d_dir = os.path.join(tmp, "many")
        write(os.path.join(d_dir, "a.vela"), GOOD)
        write(os.path.join(d_dir, "sub", "b.vela"), GOOD)
        p = run(["check", d_dir], tmp)
        check("目录参数递归检查", p.returncode == 0 and "2 file(s)" in p.stdout, p.stdout + p.stderr)
        write(os.path.join(d_dir, "sub", "c.vela"), TYPE_BAD)
        p = run(["check", "--json", d_dir], tmp)
        doc = json.loads(p.stdout)
        check("目录里有一个坏的: ok=false 且 files=3",
              p.returncode == 1 and doc.get("ok") is False and doc.get("files") == 3, p.stdout)

        # 6. 用法错误: 退出 2
        p = run(["check"], tmp)
        check("不在包里又没给文件: 退出 2 + usage", p.returncode == 2 and "usage:" in p.stderr,
              p.stderr)
        p = run(["check", "--bogus", os.path.join(tmp, "good.vela")], tmp)
        check("未知选项: 退出 2", p.returncode == 2 and "unknown option" in p.stderr, p.stderr)

        # 7. 全局开关任意位置被摘掉
        p = run(["--no-cache", "check", os.path.join(tmp, "good.vela")], tmp)
        check("--no-cache 在子命令前也生效", p.returncode == 0, p.stderr)
        p = run(["check", os.path.join(tmp, "good.vela"), "--no-cache"], tmp)
        check("--no-cache 在文件后也生效", p.returncode == 0, p.stderr)

        # 8. 一个文件多条诊断: 全列出来, 不是第一条就停
        f = os.path.join(tmp, "two_bad.vela")
        write(f, "a(x: Int) -> Int = x\n\nb() =\n  a(\"s\")\n  a(true)\n")
        p = run(["check", "--json", f], tmp)
        doc = json.loads(p.stdout)
        check("一个文件多条诊断全部列出", len(doc.get("diagnostics", [])) >= 2, p.stdout)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("%d checks, %d failed" % (TOTAL[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
