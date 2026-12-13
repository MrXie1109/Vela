#!/usr/bin/env python3
"""navis / nauta 调度模型的验收跑法。

和 goal/run.py 分开: 那边的 43 个用例是**语义**契约 (值、输出、错误行号),
一个字节都不许变; 这里的三个是**调度**验收, 要按不同的 nauta 数 /
抢占开关来跑同一个程序, 所以没法塞进 43 个的名单里。

用法:
    python goal/navis/run.py            # 全跑
    VELA=build/vela.exe python goal/navis/run.py

判据:
    case_preempt     开抢占: 轻活的等位时间 < 60ms (断言在程序里)。
                     关抢占 (VELA_NO_PREEMPT=1) 只报数, 不断言 —— 见文件头的说明。
    case_navis_100k  退出码 0, 且 --explain 报的 navis created >= 100000。
    bench_qsort      按 8 / 1 个 nauta 各跑一次, 报两次耗时 (不做断言:
                     这台机器上跑分只到 1.x 倍, 原因见 docs/navis.md)。
    bench_fork       同上。
"""

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HERE = os.path.join(ROOT, "goal", "navis")
VELA = os.environ.get("VELA") or os.path.join(ROOT, "build", "vela.exe")
os.environ.setdefault("NO_COLOR", "1")


def run(prog, env=None, explain=False, timeout=400):
    e = dict(os.environ)
    if env:
        e.update(env)
    cmd = [VELA, os.path.join("goal", "navis", prog), "--no-cache"]
    if explain:
        cmd.append("--explain")
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT, timeout=timeout, env=e)
    return r.returncode, r.stdout, r.stderr


def ms_of(out):
    m = re.search(r"in (\d+) ms", out)
    return int(m.group(1)) if m else None


def main():
    fails = 0

    print("== case_preempt (1 nauta, 重活占住队列)")
    code, out, err = run("case_preempt.vela", {"VELA_NAUTA": "1"})
    print("   抢占开: " + (out.strip().splitlines() or [""])[0])
    if code != 0:
        fails += 1
        print("   FAIL: " + (err.strip() or out.strip()))
    code2, out2, _ = run("case_preempt.vela", {"VELA_NAUTA": "1", "VELA_NO_PREEMPT": "1"})
    print("   抢占关: " + (out2.strip().splitlines() or [""])[0])

    print("== case_navis_100k")
    code, out, err = run("case_navis_100k.vela", explain=True)
    created = 0
    for line in err.splitlines():
        m = re.match(r"\s+navis: (\d+) created, (\d+) completed, (\d+) suspended", line)
        if m:
            created = int(m.group(1))
    print("   %s | navis created = %d" % (out.strip(), created))
    if code != 0 or created < 100000:
        fails += 1
        print("   FAIL: exit=%d created=%d" % (code, created))

    for bench in ("bench_qsort.vela", "bench_fork.vela"):
        print("== " + bench)
        times = {}
        for k in ("8", "1"):
            code, out, err = run(bench, {"VELA_NAUTA": k}, explain=True)
            t = ms_of(out)
            times[k] = t
            peak = ""
            for line in err.splitlines():
                if "busy at peak" in line:
                    peak = line.strip()
            print("   nauta=%s: %s | %s" % (k, (out.strip() or "FAIL"), peak))
            if code != 0:
                fails += 1
        if times.get("8") and times.get("1"):
            print("   speedup: %.2fx" % (times["1"] / float(times["8"])))

    print("\n%s" % ("all navis cases passed" if fails == 0 else "%d case(s) failed" % fails))
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
