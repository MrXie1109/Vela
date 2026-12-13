#!/usr/bin/env bash
# navis 调度基准: 进程 CPU 时间 (real / user / sys), 5 次取中位数。
#
# 为什么不用程序内计时器: 见 docs/notes.md 第一节 —— AsyncBind 下程序内计时
# 测的是"提交耗时"。并行度只体现在 real 上, sys 全来自调度器的系统调用。
#
# 用法:
#   tools/bench_navis.sh [BIN] [REPS]
#
# 输出每个配置一行的中位数, 外加 1 nauta 对照组 (算并行比值用)。

set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${1:-$ROOT/build/vela.exe}"
REPS="${2:-5}"

TIMEFMT='__T %R %U %S'

# 跑一次, 回显 "real user sys" (秒)
one() {
  local nauta="$1" script="$2"
  VELA_NAUTA="$nauta" bash -c "TIMEFORMAT='$TIMEFMT'; time '$BIN' '$script'" 2>&1 \
    | grep '^__T' | awk '{print $2, $3, $4}'
}

median() {
  sort -n | awk '{a[NR]=$1} END{ if (NR%2) print a[(NR+1)/2]; else printf "%.2f\n", (a[NR/2]+a[NR/2+1])/2 }'
}

bench() {
  local name="$1" nauta="$2" script="$3"
  local rl="" us="" sy=""
  local i
  for ((i = 0; i < REPS; ++i)); do
    local out
    out=$(one "$nauta" "$script")
    rl="$rl $(echo "$out" | awk '{print $1}')"
    us="$us $(echo "$out" | awk '{print $2}')"
    sy="$sy $(echo "$out" | awk '{print $3}')"
  done
  local mreal mus msys
  mreal=$(echo "$rl" | median)
  mus=$(echo "$us" | median)
  msys=$(echo "$sy" | median)
  printf '%-22s nauta=%-2s real=%-6s user=%-6s sys=%-6s\n' "$name" "$nauta" "$mreal" "$mus" "$msys"
  echo "$mreal" > "/tmp/bench_${name}_${nauta}.real"
}

bench qsort 8 "$ROOT/goal/navis/bench_qsort.vela"
bench qsort 1 "$ROOT/goal/navis/bench_qsort.vela"
bench fork 8 "$ROOT/goal/navis/bench_fork.vela"
bench fork 1 "$ROOT/goal/navis/bench_fork.vela"

q8=$(cat /tmp/bench_qsort_8.real)
q1=$(cat /tmp/bench_qsort_1.real)
awk -v a="$q8" -v b="$q1" 'BEGIN{ if (b>0) printf "qsort 并行比值 (1 nauta / 8 nauta): %.2fx\n", b/a }'
