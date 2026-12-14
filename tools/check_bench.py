#!/usr/bin/env python3
"""`vela bench` + `std.bench` 的验收。

覆盖:
  1. 发现: 项目根 bench/ 下递归找 *_bench.vela; 没有 bench/ 时看根目录一层;
     显式文件/目录; 从子目录跑也找包根;
  2. 执行: 顶层 bench_* 零参函数按定义顺序跑, 其他函数不当基准, main 不跑;
  3. 计时: min <= median <= max; --reps / --warmup 生效; 读数是正整数;
  4. 失败隔离: panic / 带形参的 bench_* / 套件语法错 -> 记失败, 其余照跑; 退出 1;
  5. -k 过滤; 空结果 / 找不到基准退出 1; 用法错误退出 2;
  6. --json: stdout 纯 JSON, 基准函数自己 print 的内容改道到 stderr;
  7. std.bench.measure: Ok((min, median, max)) 且 min<=median<=max; reps<1 是 Err。

用法: python tools/check_bench.py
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


def write(path, text):
    parent = os.path.dirname(path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    io.open(path, "w", encoding="utf-8", newline="\n").write(text)


GOOD_SUITE = '''\
export bench_sum, bench_quiet, helper

helper() = 7

bench_sum() =
  s = for i in [0..199], acc = 0 => acc + i
  s

bench_quiet() =
  x = helper() + 1
  x
'''

PRINT_SUITE = '''\
export bench_noisy

bench_noisy() =
  print("noise from bench body")
  1 + 1
'''

BAD_FUNC_SUITE = '''\
export bench_par, bench_panic

bench_par(x) = x + 1

bench_panic() =
  panic("bench boom")
'''


def main():
    tmp = tempfile.mkdtemp(prefix="velabench-")
    try:
        proj = os.path.join(tmp, "proj")
        write(os.path.join(proj, "vela.json"), json.dumps({
            "name": "example.com/me/proj", "version": "0.1.0", "entry": "src/main.vela",
            "dependencies": {}}, indent=2) + "\n")
        write(os.path.join(proj, "src", "main.vela"), 'main() = print("MAIN SHOULD NOT RUN")\n')
        write(os.path.join(proj, "bench", "sum_bench.vela"), GOOD_SUITE)
        write(os.path.join(proj, "bench", "deep", "print_bench.vela"), PRINT_SUITE)
        write(os.path.join(proj, "bench", "bad_bench.vela"), BAD_FUNC_SUITE)
        write(os.path.join(proj, "bench", "broken_bench.vela"), "bench_x() =\n  y = = 1\n")

        # 1. 全量跑
        p = run(["bench", "--reps", "3", "--warmup", "1"], proj)
        out = p.stdout
        check("有失败时退出 1", p.returncode == 1, str(p.returncode))
        check("通过基准打 min/median/max 与 reps",
              "bench bench_sum: min " in out and " ns  median " in out and " ns  max " in out and
              "(3 reps)" in out, out)
        check("bench_* 之外的函数不当基准", "helper" not in out, out)
        check("main 不跑", "MAIN SHOULD NOT RUN" not in out + p.stderr, out)
        check("递归发现深层 bench/ 套件", "bench/deep/print_bench.vela" in out, out)
        check("带形参的 bench_* 算失败, 不调用",
              "FAIL bench_par" in out and "takes 1 parameter" in p.stderr, out + p.stderr)
        check("panic 的基准算失败, 诊断走 stderr",
              "FAIL bench_panic" in out and "RuntimeError: bench boom" in p.stderr, p.stderr)
        check("语法错的套件记为 <load> 失败, 其余照跑",
              "FAIL <load>" in out and "SyntaxError" in p.stderr, out + p.stderr)
        check("归纳: 3 ok, 3 failed (2 + 1 + 2 + <load> = 6)",
              "6 benchmark(s): 3 ok, 3 failed" in out, out)

        # 2. 只跑好套件: 退出 0
        good = os.path.join(proj, "bench", "sum_bench.vela")
        p = run(["bench", "--reps", "5", "--warmup", "2", good], tmp)
        check("只跑好套件: 退出 0, 2 ok",
              p.returncode == 0 and "2 benchmark(s): 2 ok, 0 failed" in p.stdout, p.stdout + p.stderr)
        check("通过时 stderr 为空", p.stderr == "", repr(p.stderr))
        nums = [int(x) for x in __import__("re").findall(r"(?:min|median|max) (\d+) ns", p.stdout)]
        check("min <= median <= max (两条基准各三个数)",
              len(nums) == 6 and nums[0] <= nums[1] <= nums[2] and nums[3] <= nums[4] <= nums[5],
              p.stdout)
        check("耗时为正整数", all(n > 0 for n in nums), p.stdout)

        # 3. --json
        p = run(["bench", "--json", "--reps", "4", "--warmup", "1",
                 os.path.join(proj, "bench", "sum_bench.vela"),
                 os.path.join(proj, "bench", "deep", "print_bench.vela")], tmp)
        try:
            doc = json.loads(p.stdout)
            detail = ""
        except Exception as e:  # noqa: BLE001
            doc = None
            detail = "stdout 不是纯 JSON: %r (%s)" % (p.stdout[:200], e)
        check("--json stdout 是纯 JSON, 退出 0", doc is not None and p.returncode == 0, detail)
        if doc is not None:
            check("--json 顶层字段", doc["ok"] is True and doc["reps"] == 4 and doc["warmup"] == 1 and
                  doc["passed"] == 3 and doc["failed"] == 0, json.dumps(doc)[:300])
            by = {b["name"]: b for b in doc["benches"]}
            sb = by.get("bench_sum", {})
            check("--json 每条带 suite/name/ok/reps/min_ns/median_ns/max_ns",
                  set(("suite", "name", "ok", "reps", "min_ns", "median_ns", "max_ns")) <= set(sb) and
                  sb["suite"].endswith("sum_bench.vela") and sb["ok"] is True and sb["reps"] == 4 and
                  0 < sb["min_ns"] <= sb["median_ns"] <= sb["max_ns"], json.dumps(sb))
            check("--json 顺序 = 套件顺序 + 定义顺序",
                  [b["name"] for b in doc["benches"]] == ["bench_sum", "bench_quiet", "bench_noisy"],
                  str([b["name"] for b in doc["benches"]]))
            check("--json 时基准函数自己的 print 改道到 stderr",
                  "noise from bench body" in p.stderr, p.stderr)

        # 失败套件的 --json
        p = run(["bench", "--json", "--reps", "2",
                 os.path.join(proj, "bench", "bad_bench.vela")], tmp)
        doc = json.loads(p.stdout)
        by = {b["name"]: b for b in doc["benches"]}
        check("--json 失败条目 ok=false 带 error",
              p.returncode == 1 and doc["ok"] is False and doc["failed"] == 2 and
              by["bench_par"]["ok"] is False and by["bench_par"]["error"]["kind"] == "type" and
              by["bench_panic"]["error"]["kind"] == "runtime" and
              "bench boom" in by["bench_panic"]["error"]["message"] and
              not by["bench_par"].get("min_ns"), p.stdout[:400])

        # 4. -k 过滤
        p = run(["bench", "-k", "quiet", "--reps", "2", good], tmp)
        check("-k 只跑匹配的基准", p.returncode == 0 and "1 benchmark(s): 1 ok" in p.stdout and
              "bench_quiet" in p.stdout and "bench_sum" not in p.stdout, p.stdout)
        p = run(["bench", "-k", "zzz", good], tmp)
        check("-k 匹配不上: 退出 1 + no benchmarks ran",
              p.returncode == 1 and "no benchmarks ran" in p.stderr, p.stderr + p.stdout)

        # 5. 从子目录跑: 找包根的 bench/ (单独一个干净项目, 免得被上面的坏套件干扰)
        subp = os.path.join(tmp, "subp")
        write(os.path.join(subp, "vela.json"), json.dumps({
            "name": "example.com/me/subp", "version": "0.1.0", "entry": "src/main.vela",
            "dependencies": {}}, indent=2) + "\n")
        write(os.path.join(subp, "bench", "s_bench.vela"), "export bench_s\n\nbench_s() = 1\n")
        os.makedirs(os.path.join(subp, "src"), exist_ok=True)
        p = run(["bench", "--reps", "1"], os.path.join(subp, "src"))
        check("子目录跑也找包根 bench/", p.returncode == 0 and "bench bench_s" in p.stdout,
              p.stdout + p.stderr)

        # 6. 显式目录: 递归找 *_bench.vela
        p = run(["bench", "--reps", "1", "--json", os.path.join(proj, "bench", "deep")], tmp)
        doc = json.loads(p.stdout)
        check("显式目录: 只收目录里的 *_bench.vela", p.returncode == 0 and
              [b["name"] for b in doc["benches"]] == ["bench_noisy"], p.stdout)

        # 7. 显式文件: 名字不限
        write(os.path.join(tmp, "anyname.vela"),
              "export bench_ok\n\nbench_ok() = 1\n")
        p = run(["bench", "--reps", "1", os.path.join(tmp, "anyname.vela")], tmp)
        check("显式给文件: 名字不叫 *_bench.vela 也跑", p.returncode == 0 and
              "1 benchmark(s): 1 ok" in p.stdout, p.stdout + p.stderr)

        # 8. 没有 bench/ 时看根目录一层
        flat = os.path.join(tmp, "flat")
        write(os.path.join(flat, "thing_bench.vela"), "export bench_a\n\nbench_a() = 1\n")
        p = run(["bench", "--reps", "1"], flat)
        check("没有 bench/ 时看根目录的 *_bench.vela", p.returncode == 0 and
              "1 benchmark(s): 1 ok" in p.stdout, p.stdout + p.stderr)

        # 9. 空目录: 找不到
        empty = os.path.join(tmp, "empty")
        os.makedirs(empty)
        p = run(["bench"], empty)
        check("找不到基准: 退出 1 + no benchmarks found",
              p.returncode == 1 and "no benchmarks found" in p.stderr, p.stderr)

        # 10. 用法错误
        p = run(["bench", "--reps", "0"], proj)
        check("--reps 0: 退出 2", p.returncode == 2 and "usage:" in p.stderr, p.stderr)
        p = run(["bench", "--reps", "abc"], proj)
        check("--reps 非数字: 退出 2", p.returncode == 2, p.stderr)
        p = run(["bench", "--warmup"], proj)
        check("--warmup 缺值: 退出 2", p.returncode == 2, p.stderr)
        p = run(["bench", "-k"], proj)
        check("-k 缺值: 退出 2", p.returncode == 2, p.stderr)
        p = run(["bench", "--bogus"], proj)
        check("未知选项: 退出 2", p.returncode == 2, p.stderr)
        p = run(["bench", os.path.join(tmp, "nope_bench.vela")], tmp)
        check("路径不存在: 退出 1", p.returncode == 1 and "no such file" in p.stderr, p.stderr)

        # 11. std.bench.measure
        write(os.path.join(tmp, "use_bench.vela"), '''\
import std.bench
import std.core

work() =
  s = for i in [0..49], acc = 0 => acc + i
  s

main() =
  match bench.measure(fn() = work(), 9, 2)
    Ok((lo, med, hi)) =>
      print(Str(lo <= med && med <= hi))
      print(Str(lo >= 0))
    Err(m) => print("unexpected: " + m)
  match bench.measure(fn() = 1, reps = 0)
    Ok(_) => print("bad")
    Err(m) => print(Str(m))
''')
        p = run([os.path.join(tmp, "use_bench.vela")], tmp)
        lines = p.stdout.strip().splitlines()
        check("std.bench.measure: Ok((min,median,max)) 有序且非负",
              p.returncode == 0 and len(lines) >= 2 and lines[0] == "true" and lines[1] == "true",
              p.stdout + p.stderr)
        check("std.bench.measure: reps < 1 是 Err",
              "bench.measure: reps must be >= 1" in p.stdout, p.stdout + p.stderr)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("%d checks, %d failed" % (TOTAL[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
