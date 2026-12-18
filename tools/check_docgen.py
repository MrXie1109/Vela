#!/usr/bin/env python3
"""`vela doc [PATH...] [--json]` 的验收: 从源码导出签名、默认值、*args/**kwargs、
返回类型和紧邻的 `#` 注释摘要。不执行代码。

覆盖:
  1. 函数 / 带默认值的形参 / *args / **kwargs / 无标注 / 值 / 类型 / 找不到定义
     的导出 -> kind 与字段;
  2. --json 只输出 JSON, 字段齐全, summary 是定义上方紧邻注释, 空行隔开的不算;
  3. 默认路径 = 包根 (递归 *.vela, 跳过 vela_modules / build / .vela-env);
  4. 标准库: lib/std/core.vela 导出与多个重载 map 的签名和摘要;
  5. 语法错的文件: --json 时进 errors[], 退出 1, stdout 仍是纯 JSON;
     人读时诊断走 stderr, 好的文件照常打印;
  6. 人读模式: 签名一行 + 摘要首行;
  7. 用法错误退出 2, 路径不存在退出 1。

用法: python tools/check_docgen.py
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
    parent = os.path.dirname(path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    io.open(path, "w", encoding="utf-8", newline="\n").write(text)


SAMPLE = '''\
# 加上 b。
add(a: Int, b: Int = 2) -> Int = a + b

# 收所有位置参数。
total(*xs) = length(xs)

# 关键字参数全收。
kw(...opts) = opts

# 第一行摘要。
# 第二行细节, 不该出现在人读摘要里。
raw(x) = x

# 这条注释和定义之间隔了空行, 不算摘要。

spaced(y) = y

answer = 42

type Point = ( x: Int, y: Int )

export add, total, kw, raw, spaced, answer, Point, ghost
'''


def main():
    tmp = tempfile.mkdtemp(prefix="veladoc-")
    try:
        # 1. 单文件: --json
        f = os.path.join(tmp, "m.vela")
        write(f, SAMPLE)
        p = run(["doc", "--json", f], tmp)
        doc = None
        try:
            doc = json.loads(p.stdout)
            detail = ""
        except Exception as e:  # noqa: BLE001
            detail = "stdout 不是纯 JSON: %r (%s)" % (p.stdout[:200], e)
        check("--json stdout 是纯 JSON, 退出 0", doc is not None and p.returncode == 0, detail)
        if doc is not None:
            mods = doc.get("modules", [])
            check("modules 一条, 带 file/module/exports",
                  len(mods) == 1 and mods[0]["module"] == "m" and mods[0]["file"] == "m.vela" and
                  doc.get("errors") == [], json.dumps(doc)[:300])
            ex = {e["name"]: e for e in mods[0]["exports"]}
            order = [e["name"] for e in mods[0]["exports"]]
            check("导出按 export 声明顺序", order == ["add", "total", "kw", "raw", "spaced", "answer",
                                                     "Point", "ghost"], str(order))
            add = ex["add"]
            check("函数: kind=fn, 签名与默认值",
                  add["kind"] == "fn" and add["returns"] == "Int" and
                  [p_["name"] for p_ in add["params"]] == ["a", "b"] and
                  [p_["type"] for p_ in add["params"]] == ["Int", "Int"] and
                  [p_["default"] for p_ in add["params"]] == [False, True] and
                  add["vararg"] == "" and add["kwarg"] == "" and
                  add["line"] == 2 and add["summary"] == "加上 b。", json.dumps(add, ensure_ascii=False))
            check("*args 记在 vararg, 不进 params",
                  ex["total"]["vararg"] == "xs" and ex["total"]["params"] == [], json.dumps(ex["total"]))
            check("**kwargs 记在 kwarg", ex["kw"]["kwarg"] == "opts" and ex["kw"]["params"] == [],
                  json.dumps(ex["kw"]))
            raw = ex["raw"]
            check("无标注: type/returns 是空串, 摘要只取紧邻注释",
                  raw["returns"] == "" and raw["params"][0]["type"] == "" and
                  raw["summary"] == "第一行摘要。\n第二行细节, 不该出现在人读摘要里。",
                  json.dumps(raw, ensure_ascii=False))
            check("注释与定义之间隔空行: 不算摘要", ex["spaced"]["summary"] == "", json.dumps(ex["spaced"]))
            check("非函数顶层值: kind=value", ex["answer"]["kind"] == "value", json.dumps(ex["answer"]))
            check("类型定义: kind=type", ex["Point"]["kind"] == "type", json.dumps(ex["Point"]))
            check("export 了但没定义: kind=unknown", ex["ghost"]["kind"] == "unknown",
                  json.dumps(ex["ghost"]))

        # 2. 人读模式
        p = run(["doc", "--text", f], tmp)
        check("人读: 签名一行, 摘要只取首行",
              p.returncode == 0 and "add(a: Int, b: Int = ...) -> Int" in p.stdout and
              "第一个" not in p.stdout and "      加上 b。" in p.stdout and
              "      第一行摘要。" in p.stdout and "第二行细节" not in p.stdout, p.stdout)
        check("人读: *args / **kwargs / 值 / 类型 / 未知 各有形态",
              "total(*xs)" in p.stdout and "kw(...opts)" in p.stdout and
              "  answer\n" in p.stdout and "  type Point\n" in p.stdout and
              "  ? ghost\n" in p.stdout, p.stdout)

        # 3. 默认路径 = 包根, 递归, 跳过 vela_modules / build / .vela-env
        proj = os.path.join(tmp, "proj")
        write(os.path.join(proj, "vela.json"), json.dumps({
            "name": "example.com/me/proj", "version": "0.1.0", "entry": "src/main.vela",
            "dependencies": {}}, indent=2) + "\n")
        write(os.path.join(proj, "src", "main.vela"),
              "# 入口。\nmain() = print(\"hi\")\n\nexport main\n")
        write(os.path.join(proj, "src", "sub", "util.vela"),
              "# 工具。\nutil() = 1\n\nexport util\n")
        write(os.path.join(proj, "vela_modules", "example.com", "x", "bad.vela"), "broken( = \n")
        write(os.path.join(proj, "build", "gen.vela"), "broken2( = \n")
        write(os.path.join(proj, ".vela-env", "env.vela"), "broken3( = \n")
        p = run(["doc", "--json"], os.path.join(proj, "src"))
        doc = json.loads(p.stdout)
        files = sorted(m["file"].replace("\\", "/") for m in doc["modules"])
        project_mods = [m for m in doc["modules"] if m.get("group") == "example.com/me/proj"]
        std_mods = [m for m in doc["modules"] if m.get("group") == "std"]
        check("默认路径 = 标准库 std + 包根项目", p.returncode == 0 and
              sorted(m["module"] for m in project_mods) == ["src/main", "src/sub/util"] and
              len(std_mods) >= 28 and any(m.get("module") == "core" for m in std_mods),
              str([(m.get("group"), m.get("module")) for m in doc["modules"]][:8]))
        check("跳过 vela_modules / build / .vela-env (没被坏文件拖成 errors)",
              doc["errors"] == [] and all("vela_modules" not in x and "build" not in x
                                          for x in files), json.dumps(doc["errors"]))
        main_mod = [m for m in doc["modules"] if m["file"].endswith("main.vela") and m.get("group") == "example.com/me/proj"][0]
        check("入口模块的导出带摘要", main_mod["exports"][0]["name"] == "main" and
              main_mod["exports"][0]["summary"] == "入口。", json.dumps(main_mod))

        # 目录参数, 显式给
        p = run(["doc", "--json", os.path.join(proj, "src")], tmp)
        doc = json.loads(p.stdout)
        check("目录参数递归收集 *.vela", p.returncode == 0 and len(doc["modules"]) == 2,
              p.stdout[:200])

        # 4. 标准库
        p = run(["doc", "--json", os.path.join(ROOT, "lib", "std", "core.vela")], ROOT)
        doc = json.loads(p.stdout)
        mod = doc["modules"][0]
        maps = [e for e in mod["exports"] if e["name"] == "map"]
        check("标准库 core.vela: 导出齐全、map 的签名与摘要都在",
              p.returncode == 0 and len(mod["exports"]) >= 60 and
              any(e["kind"] == "fn" and len(e["params"]) == 2 and
                  e["returns"] != "" and e["summary"] != "" and e["line"] > 0
                  for e in maps), json.dumps(maps, ensure_ascii=False))
        check("标准库: 全部导出都有 kind (没有 unknown)",
              all(e["kind"] in ("fn", "value", "type") for e in mod["exports"]),
              str([e["name"] for e in mod["exports"] if e["kind"] == "unknown"]))

        # 5. 语法错: --json 进 errors[], 退出 1, stdout 仍是纯 JSON
        bad = os.path.join(tmp, "bad.vela")
        write(bad, "broken( = \n")
        p = run(["doc", "--json", bad, f], tmp)
        doc = None
        try:
            doc = json.loads(p.stdout)
        except Exception:  # noqa: BLE001
            pass
        check("语法错: --json 时 errors[] 有这条, 其余文件照常输出, 退出 1",
              doc is not None and p.returncode == 1 and len(doc["errors"]) == 1 and
              doc["errors"][0]["file"] == "bad.vela" and doc["errors"][0]["kind"] == "syntax" and
              len(doc["modules"]) == 1 and p.stderr == "", p.stdout[:300] + " | " + p.stderr)
        p = run(["doc", "--text", bad], tmp)
        check("语法错: 人读时诊断走 stderr (SyntaxError), 退出 1",
              p.returncode == 1 and "SyntaxError" in p.stderr, p.stderr)

        # 6. 用法错误 / 路径不存在
        p = run(["doc", "--bogus"], tmp)
        check("未知选项: 退出 2 + usage", p.returncode == 2 and "usage:" in p.stderr, p.stderr)
        p = run(["doc", os.path.join(tmp, "nope.vela")], tmp)
        check("路径不存在: 退出 1", p.returncode == 1 and "no such file" in p.stderr, p.stderr)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("%d checks, %d failed" % (TOTAL[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
