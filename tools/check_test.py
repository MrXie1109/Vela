#!/usr/bin/env python3
"""`vela test` + std.test 的验收。

覆盖:
  1. 发现: 项目根 tests/ 下递归找 *_test.vela; 从项目子目录跑也能找到包根;
     没有 tests/ 时看根目录下一层 *_test.vela; 显式给任何 .vela 文件都跑;
  2. 执行: test_* 顶层零参函数按定义顺序跑, 不跑 main; 其他函数不当用例;
  3. 失败隔离: assert / panic / std.test 断言失败记成这一条失败, 后面的用例照跑;
  4. 非零参数、套件加载失败 (语法错) 都算失败, 其余套件不受影响;
  5. std.test: eq / neq / approx / is_true / is_false / fail 的通过与否;
  6. --json: stdout 只有 JSON, 测试体自己的 stdout 被改道到 stderr;
  7. --list / -k / 未知选项 / 无测试可跑 / 找不到文件 的退出码与输出。

用法: python tools/check_test.py
退出码: 0 全过, 1 有问题。
"""
import io
import json
import os
import re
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


def manifest(root, name="example.com/demo/pkg"):
    write(os.path.join(root, "vela.json"),
          json.dumps({"name": name, "version": "0.1.0", "entry": "src/main.vela",
                      "description": "", "dependencies": {}}, indent=2) + "\n")


PASS_SUITE = '''\
import std.test

export test_one, test_two, helper_not_a_test

helper_not_a_test() = 42

test_one() =
  test.eq(1 + 1, 2)

test_two() =
  print("stdout from test body")
  test.approx(0.1 + 0.2, 0.3, 0.00001)
  test.neq(1, 2)
  test.is_true(1 < 2)
  test.is_false(1 > 2)
'''

FAIL_SUITE = '''\
import std.test

export test_fail, test_panic, test_after

test_fail() =
  test.eq(1 + 1, 3, "算术")

test_panic() =
  panic("boom")

test_after() =
  test.eq("x", "x")
'''

# 少传参数: 编得过, 跑到这里才报 (所以在 --list 里出现, 在跑的时候算失败)。
LOAD_BAD_SUITE = '''\
import std.test

export test_x

test_x() =
  test.eq(1, )
'''

PARAM_SUITE = '''\
import std.test

export test_zero, test_takes_arg

test_zero() = test.eq(1, 1)

test_takes_arg(x) = test.eq(x, x)
'''


def main():
    tmp = tempfile.mkdtemp(prefix="vela-test-")
    try:
        proj = os.path.join(tmp, "proj")
        manifest(proj)
        write(os.path.join(proj, "src", "main.vela"), "main() = print(\"MAIN SHOULD NOT RUN\")\n")
        write(os.path.join(proj, "tests", "pass_test.vela"), PASS_SUITE)
        write(os.path.join(proj, "tests", "nested", "fail_test.vela"), FAIL_SUITE)
        write(os.path.join(proj, "tests", "load_bad_test.vela"), LOAD_BAD_SUITE)
        write(os.path.join(proj, "tests", "param_test.vela"), PARAM_SUITE)

        # 1. 全量: 通过/失败/panic/加载失败/带参数 都按约定计数
        p = run(["test"], proj)
        out = p.stdout
        check("有失败时退出 1", p.returncode == 1, str(p.returncode))
        check("通过用例打 ok", "ok   test_one" in out and "ok   test_two" in out, out)
        check("失败/panic 打 FAIL", "FAIL test_fail" in out and "FAIL test_panic" in out, out)
        check("失败后用例照跑", "ok   test_after" in out, out)
        check("test_* 之外的函数不当用例", "helper_not_a_test" not in out, out)
        check("main 不跑", "MAIN SHOULD NOT RUN" not in out + p.stderr, out)
        check("带参数的 test_ 函数算失败", "FAIL test_takes_arg" in out and
              "takes 1 parameter" in p.stderr, out + p.stderr)
        check("归纳: 4 通过 4 失败 (pass 2 + fail 3 + load 1 + param 2 = 8)",
              "8 test(s): 4 passed, 4 failed" in out, out)
        check("失败诊断走 stderr (RuntimeError)", "RuntimeError: 算术: expected 3, got 2" in p.stderr,
              p.stderr)
        check("panic 的诊断走 stderr", "RuntimeError: boom" in p.stderr, p.stderr)
        check("套件加载失败 (缺参数) 也算失败且其余照跑", "FAIL test_x" in out, out)

        # 嵌套目录里的套件也找到了
        check("递归发现嵌套目录的套件", "tests/nested/fail_test.vela" in out, out)

        # 2. 从项目子目录跑: 往上找到 vela.json, 测试目录在包根
        p = run(["test", "-k", "test_one"], os.path.join(proj, "src"))
        check("子目录跑也找包根; -k 只跑匹配的",
              p.returncode == 0 and "1 test(s): 1 passed, 0 failed" in p.stdout and
              "test_one" in p.stdout and "test_two" not in p.stdout, p.stdout + p.stderr)

        # 3. --list: 只列不跑
        p = run(["test", "--list"], proj)
        check("--list 列出用例且不执行", p.returncode == 0 and
              "tests/pass_test.vela: test_one" in p.stdout and
              "ok   test_one" not in p.stdout and "stdout from test body" not in p.stdout,
              p.stdout)
        check("--list 用相对路径列套件, 不执行",
              "tests/load_bad_test.vela: test_x" in p.stdout, p.stdout)

        # 4. --json: stdout 纯 JSON; 测试体 print 被改道到 stderr
        p = run(["test", "--json"], proj)
        ok_json = True
        try:
            doc = json.loads(p.stdout)
        except Exception as e:  # noqa: BLE001
            ok_json = False
            doc = None
            detail = "stdout 不是纯 JSON: %r (%s)" % (p.stdout[:300], e)
        else:
            detail = ""
        check("--json stdout 是纯 JSON", ok_json, detail)
        if doc is not None:
            check("--json 退出码与计数", p.returncode == 1 and doc["ok"] is False and
                  doc["passed"] == 4 and doc["failed"] == 4, json.dumps(
                      {k: doc[k] for k in ("ok", "passed", "failed")}))
            by_name = {}
            for t in doc["tests"]:
                by_name.setdefault(t["name"], []).append(t)
            check("--json 里 load 失败的套件记作 <load>",
                  any(t["suite"].endswith("load_bad_test.vela") and not t["ok"] and
                      "error" in t for t in doc["tests"]), "")
            tf = by_name.get("test_fail", [{}])[0]
            check("--json 失败带 error 位置与消息",
                  tf.get("ok") is False and tf.get("error", {}).get("kind") == "runtime" and
                  "expected 3, got 2" in tf.get("error", {}).get("message", "") and
                  tf["error"].get("line", 0) > 0, json.dumps(tf, ensure_ascii=False))
            check("--json 每条有 suite/name/ok/ms",
                  all(set(("suite", "name", "ok", "ms")) <= set(t) for t in doc["tests"]), "")
            check("测试体自己的 stdout 进了 stderr", "stdout from test body" in p.stderr, p.stderr)

        # 5. 全部通过: 退出 0 (只给 pass 套件)
        p = run(["test", os.path.join(proj, "tests", "pass_test.vela")], tmp)
        check("全部通过退出 0", p.returncode == 0 and
              "2 test(s): 2 passed, 0 failed" in p.stdout, p.stdout + p.stderr)
        check("通过时 stderr 为空", p.stderr == "", repr(p.stderr))

        # 6. 显式文件: 名字不带 _test 也跑
        write(os.path.join(tmp, "anyname.vela"),
              "import std.test\n\nexport test_ok\n\ntest_ok() = test.is_true(true)\n")
        p = run(["test", os.path.join(tmp, "anyname.vela")], tmp)
        check("显式给文件: 名字不叫 *_test.vela 也跑", p.returncode == 0 and "1 test(s)" in p.stdout,
              p.stdout + p.stderr)

        # 7. 没有 tests/ 时: 根目录下一层的 *_test.vela
        flat = os.path.join(tmp, "flat")
        os.makedirs(flat)
        write(os.path.join(flat, "thing_test.vela"),
              "import std.test\n\nexport test_a\n\ntest_a() = test.eq(1, 1)\n")
        p = run(["test"], flat)
        check("没有 tests/ 时看根目录的 *_test.vela", p.returncode == 0 and "1 test(s)" in p.stdout,
              p.stdout + p.stderr)

        # 8. 空目录: 找不到测试, 退出 1
        empty = os.path.join(tmp, "empty")
        os.makedirs(empty)
        p = run(["test"], empty)
        check("找不到测试: 退出 1 + no tests found", p.returncode == 1 and "no tests found" in p.stderr,
              p.stderr)

        # 9. 套件里一个 test_* 都没有 (且不在 -k 过滤下): 退出 1 + no tests ran
        write(os.path.join(tmp, "none.vela"), "import std.test\n\nhelper() = 1\n")
        p = run(["test", os.path.join(tmp, "none.vela")], tmp)
        check("零用例: 退出 1 + no tests ran", p.returncode == 1 and "no tests ran" in p.stderr,
              p.stderr + p.stdout)

        # 10. -k 匹配不上: 退出 1
        p = run(["test", "-k", "zzz_no_match", os.path.join(proj, "tests", "pass_test.vela")], tmp)
        check("-k 匹配不上: 退出 1", p.returncode == 1 and "no tests ran" in p.stderr, p.stderr)

        # 11. std.test.fail 直接失败; 失败消息带 msg 前缀
        write(os.path.join(tmp, "failfn.vela"),
              "import std.test\n\nexport test_f\n\ntest_f() = test.fail(\"故意失败\")\n")
        p = run(["test", os.path.join(tmp, "failfn.vela")], tmp)
        check("test.fail 让用例失败并带消息", p.returncode == 1 and "FAIL test_f" in p.stdout and
              "RuntimeError: 故意失败" in p.stderr, p.stdout + p.stderr)
        write(os.path.join(tmp, "eqmsg.vela"),
              "import std.test\n\nexport test_s\n\ntest_s() = test.eq(\"a\", \"b\", \"消息\")\n")
        p = run(["test", os.path.join(tmp, "eqmsg.vela")], tmp)
        check("eq 失败消息: 前缀 + 带引号的期望/实际",
              p.returncode == 1 and "消息: expected \"b\", got \"a\"" in p.stderr, p.stderr)
        write(os.path.join(tmp, "approxbad.vela"),
              "import std.test\n\nexport test_a\n\ntest_a() = test.approx(1.0, 1.5, 0.1)\n")
        p = run(["test", os.path.join(tmp, "approxbad.vela")], tmp)
        check("approx 超差失败", p.returncode == 1 and "FAIL test_a" in p.stdout, p.stdout)
        write(os.path.join(tmp, "neqbad.vela"),
              "import std.test\n\nexport test_n\n\ntest_n() = test.neq(2, 2)\n")
        p = run(["test", os.path.join(tmp, "neqbad.vela")], tmp)
        check("neq 相等时失败", p.returncode == 1 and "FAIL test_n" in p.stdout, p.stdout)
        write(os.path.join(tmp, "istruebad.vela"),
              "import std.test\n\nexport test_t, test_f\n\ntest_t() = test.is_true(false)\ntest_f() = test.is_false(true)\n")
        p = run(["test", os.path.join(tmp, "istruebad.vela")], tmp)
        check("is_true(false) / is_false(true) 失败",
              p.returncode == 1 and "FAIL test_t" in p.stdout and "FAIL test_f" in p.stdout, p.stdout)

        # 12. 套件在加载阶段就语法错: 退出 1, 不是崩溃
        write(os.path.join(tmp, "broken.vela"), "test_x() =\n  x = = 1\n")
        p = run(["test", os.path.join(tmp, "broken.vela")], tmp)
        check("语法错的测试文件: 退出 1 (无崩溃), 诊断是 SyntaxError",
              p.returncode == 1 and "SyntaxError" in p.stderr, str(p.returncode) + p.stderr)

        # 13. 用法错误: 退出 2
        p = run(["test", "--bogus"], proj)
        check("未知选项: 退出 2 + usage", p.returncode == 2 and "unknown option" in p.stderr, p.stderr)
        p = run(["test", "-k"], proj)
        check("-k 缺参数: 退出 2", p.returncode == 2, p.stderr)
        p = run(["test", os.path.join(tmp, "nope.vela")], tmp)
        check("路径不存在: 退出 1 + no such file", p.returncode == 1 and "no such file" in p.stderr,
              p.stderr)

        # 14. 按定义顺序执行 (不是字母序)
        write(os.path.join(tmp, "order.vela"),
              "import std.test\n\nexport test_zzz, test_aaa\n\ntest_zzz() = test.eq(1, 1)\n"
              "test_aaa() = test.eq(1, 1)\n")
        p = run(["test", os.path.join(tmp, "order.vela")], tmp)
        i1 = p.stdout.find("test_zzz")
        i2 = p.stdout.find("test_aaa")
        check("用例按定义顺序跑", p.returncode == 0 and 0 <= i1 < i2, p.stdout)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("%d checks, %d failed" % (TOTAL[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
