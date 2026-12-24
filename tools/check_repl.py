import io
import os
import subprocess
import sys

# REPL 的脚本化验收。用管道喂输入, 比对输出里必须出现的片段。
#
# 为什么单独一个脚本: goal/run.py 跑的是"vela 文件.vela", 而 REPL 是另一个
# 入口 —— 多行输入、增量绑定、元命令都只在 REPL 里成立。

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VELA = os.path.join(ROOT, "build", "vela.exe")

CASES = [
    ("单个表达式", "1 + 1\n", ["= 2"]),
    ("绑定与增量", "x = 41\nx + 1\n", ["= 42"]),
    ("函数定义与调用", "add(a, b) = a + b\nadd(2, 3)\n", ["= 5"]),
    # 多行是 REPL 最容易坏的地方: 逐行输入时块什么时候开始、什么时候结束
    ("match 多行", 'match 41\n  41 => "a"\n  _ => "b"\n\n', ['= "a"']),
    ("match 后接新语句",
     'match 1\n  1 => "one"\n  _ => "o"\nzs = [1, 2]\nzs\n',
     ['= "one"', "= [1, 2]"]),
    ("if 多行", 'if 1 > 0 then\n  "y"\nelse\n  "n"\n\n', ['= "y"']),
    ("for 累积", "for x in [1, 2, 3], acc = 0 => acc + x\n", ["= 6"]),
    ("while", "i = 0\ni = while i < 3, i = 0 => i += 1\ni\n", ["= 3"]),
    ("type 定义", "type P = ( px: Int )\nq = (px: 7)\nq.px\n", ["= 7"]),
    # import 是上下文关键字: 点名导入不能被当成表达式; 前面有历史行时也一样。
    ("点名导入 std.core (Result)",
     "x = 1\ny = 2\nimport std.core (Result)\ntype(Ok(1))\n", ["= Ok"]),
    ("传播管道 ?>",
     "import std.core (Result)\ninc(n: Int) -> Result(Int) = Ok(n + 1)\n1 ?> inc\n1 ?> inc?\n",
     ["= Ok(2)", "= 2"]),
    ("推导式",
     "xs = [for x in 1..5 => x * x]\nxs\n"
     "s = {for x in [1, 2, 2, 3] => x % 3}\nlength(s)\n"
     "m = {for i in 1..3 => Str(i): i * i}\nm[\"2\"]\n",
     ["= [1, 4, 9, 16, 25]", "= 3", "= 4"]),
    ("元命令 :env", "z = 1\n:env\n", ["z", "Int"]),
    # :type 删了 —— type(x) 是普通表达式, 直接敲
    (":type 已删除", ":type 1 + 1\n", ["`:type` is gone"]),
    # :env 分段显示, 值给简短表示
    ("元命令 :env 分段", 'x = 42\nadd(a, b) = a + b\n:env\n',
     ["functions", "values", "add", "x", "42"]),
    ("type 查询单独一行", "num = 42\ntype(num)\n", ["= Int"]),
    # match 写一个分支在语法上就完整了, 但用户常还没写完 —— 最后一行
    # 缩进时应当继续读
    ("match 两个分支", 'match 1\n  1 => "one"\n  _ => "o"\n\n', ['= "one"']),
    # 管道输入要带提示符和输入回显 —— 和交互式看起来一样, 调试时不用换算
    ("管道输出带提示符", "1 + 1\n", ["vela> 1 + 1", "= 2"]),
]


def run(text):
    p = subprocess.run([VELA], input=text, capture_output=True,
                       text=True, timeout=30, cwd=ROOT)
    return p.stdout + p.stderr


def main():
    fails = []
    # Tab 的三态: 唯一 -> 直接补; 有公共前缀 -> 补前缀; 没进展 -> 列候选;
    # 候选过多 -> 先问一句, 再按才列。交互里按 Tab 没法自动化, :tab 走的是
    # 同一个决策函数。
    (":tab 唯一候选直接补", ':tab len\n', ["extend gth"]),
    (":tab 补公共前缀", 'import std.list\n:tab list.t\n', ["extend a"]),
    (":tab 少候选直接列", 'import std.list\n:tab list.ma\n', ["list 2"]),
    (":tab 多候选二次确认", 'import std.list\n:tab list.\n', ["ask 45"]),
    (":tab 没候选", ':tab zzz\n', ["nothing"]),
    for name, inp, wants in CASES:
        out = run(inp)
        missing = [w for w in wants if w not in out]
        # 错误诊断也算失败: REPL 里出现 error[...] 说明输入没被正确接住
        if "error[" in out:
            fails.append((name, "出现了错误", out.strip()[:200]))
            print("FAIL  " + name)
            continue
        if missing:
            fails.append((name, "缺少 " + str(missing), out.strip()[:200]))
            print("FAIL  " + name)
            continue
        print("ok    " + name)

    print()
    print("REPL 用例 %d 个, 通过 %d" % (len(CASES), len(CASES) - len(fails)))
    if fails:
        for name, why, out in fails:
            print("  " + name + ": " + why)
            print("    " + out.replace("\n", " | ")[:160])
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
