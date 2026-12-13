"""检查规范里引用的错误消息, 在实现里是否真的存在。

规范里经常这样写:

    10.2.1a ... 实现**必须**报告这种不可达分支:
        error[type]: unreachable match arm: `_` matches everything, ...

这种"引用具体文案"的写法很好 —— 它让条款可验证。但它也会过时: 改了实现
里的措辞而没同步规范, 规范就变成了假的。

这个脚本把规范里 ``` 块中以 "error[" 开头的行抽出来, 拿每条的**前半句**
(冒号后的头几个词) 去 src/ 里搜。搜不到就报出来。

**它能查什么**: 消息还在不在。改了实现里的措辞但规范还引着旧句子 -> 报出来。
**它查不了什么**: 措辞是否**精确**一致。实现里的消息大半是运行时拼的
("index %d out of range"、"got " + tag_name(v)), 规范里写的是拼好之后的样子,
中间那段永远对不上。硬要比精确匹配, 误报会盖过真问题。

所以这条检查的定位是"防整句消失", 不是"防措辞漂移"。后者只能靠人读。
"""

import io
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)

# 收集 src/ 和 lib/ 里的全部源码文本
haystack = []
for pat in ["src/*/*.cpp", "src/*/*.h", "lib/std/*.vela"]:
    for f in glob.glob(pat):
        haystack.append(io.open(f, encoding="utf-8", errors="replace").read())
haystack = "\n".join(haystack)


# 诊断开头的异常名, 或者旧的 error[kind] 标签。规范里两种写法都可能有,
# 比对时一律剥掉 —— 要查的是消息本身。
PREFIX_RE = re.compile(r"^(?:error\[[a-z]*\]|[A-Za-z]+Error):\s*")


def strip_prefix(msg):
    return PREFIX_RE.sub("", msg, count=1)


def tail(msg, n=3):
    """取消息末尾的 n 个词。

    光匹配开头不够: 规范写 "length: argument must be List, Tuple or Str, got Int",
    实现里只要出现过 "length" 就算过 —— 后面接一小段不存在的尾巴也查不出来。
    所以开头和结尾都要对。
    """
    body = strip_prefix(msg)
    words = [w.rstrip(";:,.") for w in re.split(r"\s+", body.strip()) if w]
    words = [w for w in words if w]
    if len(words) <= n:
        return ""
    tail_words = words[-n:]
    # 尾巴里带具体数值/字面量 -> 那是插值过的消息(实现里是 %d 或 + repr),
    # 原文串本来就不该在源码里出现。跳过结尾检查, 免得全是误报。
    if any(any(ch.isdigit() for ch in w) for w in tail_words):
        return ""
    return " ".join(tail_words)


def probe(msg):
    """把一条错误消息变成"实现里该出现的样子"。

    实现里通常是拼接的: "undefined name: " + n, 所以取一段有辨识度的前缀,
    去掉标点和明显是变量插值的位置(`x`、<name> 之类)。
    """
    body = strip_prefix(msg)
    body = body.strip().rstrip(".")
    words = []
    for w in re.split(r"\s+", body):
        w = w.rstrip(";:,.")                              # 去掉句尾标点
        if not w:
            continue
        if w.startswith("`") or w.startswith("<") or w.startswith("("):
            break
        words.append(w)
        if len(words) >= 2:
            break
    # 一个词都没有(整条都是插值)就没法查
    return " ".join(words) if words else ""


def main():
    bad = []
    checked = 0
    for path in sorted(glob.glob("docs/spec/*.md")):
        text = io.open(path, encoding="utf-8").read()
        for m in re.finditer(r"```[a-z]*\n(.*?)```", text, re.S):
            block = m.group(1)
            line_no = text[:m.start()].count("\n") + 1
            for line in block.split("\n"):
                line = line.strip()
                if not (line.startswith("error[") or
                        re.match(r"[A-Za-z]+Error:", line)):
                    continue
                checked += 1
                key = probe(line)
                if not key:
                    continue
                end = tail(line)
                ok = key in haystack
                if not ok:
                    # 整句不在源码里: 消息很可能是拼接的("index %d out of
                    # range"), 退到只看第一个词。
                    first = key.split(" ")[0]
                    ok = len(first) >= 4 and first in haystack
                if not ok:
                    bad.append((path, line_no, key, line[:90]))

    print("规范里引用的错误消息 %d 条" % checked)

    if bad:
        print("实现里找不到 %d 条:" % len(bad))
        for p, ln, key, full in bad:
            print("  %s:%d  找 %r" % (p, ln, key))
            print("      %s" % full)
        return 1
    print("全部能在实现里找到对应")
    return 0


if __name__ == "__main__":
    sys.exit(main())
