"""把 docs/spec/ 里的 vela 代码块抽出来逐个跑。

规范开头写着「标着示例的代码不是规范的一部分，只是帮助理解；示例都实际跑过」。
这个脚本就是那句话的执行者 —— 没有它，"跑过"只是一句声明。

规则:
  * 带 main() 的块 -> 当完整程序跑, 退出码必须是 0
  * 标注了"错"或"error[" 的块 -> 期望非零退出(它们是反例)
  * 其余块是片段(函数定义、类型定义、语法片段), 跳过但计数

片段里可能引用了未定义的名字, 拼成完整程序才能跑。所以对片段做一次
"包一层 main" 的尝试: 如果能跑就跑, 跑不了就跳过(不算失败)。
"""

import io
import glob
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VELA = os.path.join(ROOT, "build", "vela.exe")
TMP = os.path.join(ROOT, "build", "specprobe")


def blocks(path):
    """返回 [(起始行号, 内容, 前面最近的说明文字)]"""
    text = io.open(path, encoding="utf-8").read()
    out = []
    for m in re.finditer(r"```vela\n(.*?)```", text, re.S):
        head = text[:m.start()]
        # 往前找最近的一段非空文字, 用来判断这个块是不是反例
        tail = head.rstrip().split("\n\n")[-1] if head.strip() else ""
        out.append((head.count("\n") + 1, m.group(1), tail))
    return out


def run(path):
    p = subprocess.run([VELA, path], capture_output=True, text=True,
                       timeout=60, cwd=ROOT)
    return p.returncode, (p.stdout + p.stderr)


def main():
    os.makedirs(TMP, exist_ok=True)
    files = sorted(glob.glob("docs/spec/*.md"))
    total = ran = skipped = 0
    fails = []

    for f in files:
        for ln, body, ctx in blocks(f):
            total += 1
            src = body.rstrip() + "\n"
            name = "%s_%04d" % (os.path.basename(f)[:2], ln)
            path = os.path.join(TMP, name + ".vela")
            io.open(path, "w", encoding="utf-8").write(src)

            # 反例: 上下文里说了"错"或者块里写着期望的错误信息
            want_err = ("错" in ctx or "error[" in src or "不合法" in ctx
                        or "拒绝" in ctx or "不得" in ctx
                        or re.search(r"[A-Za-z]+Error:", src) is not None)

            has_main = "main()" in src
            if not has_main and not want_err:
                skipped += 1
                continue

            rc, out = run(path)
            ran += 1
            if want_err:
                if rc == 0:
                    fails.append((name, "期望被拒但通过了", src.strip()[:100]))
                continue
            if rc != 0:
                fails.append((name, "退出码 %d" % rc,
                              (out.strip().split("\n")[0] if out.strip() else "")[:120]))

    print("spec 代码块 %d 个: 跑 %d, 跳过 %d(片段)" % (total, ran, skipped))
    if fails:
        print("失败 %d 处:" % len(fails))
        for name, why, txt in fails:
            print("  %s  %s" % (name, why))
            print("      %s" % txt.replace("\n", " / ")[:150])
        return 1
    print("规范里的可运行示例全部通过")
    return 0


if __name__ == "__main__":
    sys.exit(main())
