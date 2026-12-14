#!/usr/bin/env bash
# 在**干净检出**上验证: 导出 HEAD 的树 -> 从零构建 -> 跑验收。
#
# 为什么需要这个:
#
#   一直在工作区里跑验收, 看到的是**工作区**的状态, 不是 **HEAD** 的状态。
#   这个仓库出过一次: goal/run.py 的 CLI 适配修复躺在工作区没提交, 于是头几
#   个月每次验收都是绿的, 而任何人干净检出 HEAD 跑出来是 46 failed。
#
#   所以"全绿"必须定义成: 干净检出 + 从零构建 + 验收通过。
#
# 用法:
#   tools/verify_clean.sh            # 导出 HEAD 并验证
#   tools/verify_clean.sh --keep     # 验证完保留导出目录, 方便排查
#
# 退出码: 0 全绿, 非 0 有失败。

set -u
T_START=$(date +%s)
step() { printf "      [%3ds] %s\n" "$(( $(date +%s) - T_START ))" "$1"; }

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="$ROOT/build/clean"
KEEP=0

for arg in "$@"; do
  case "$arg" in
    --keep) KEEP=1 ;;
    *) echo "未知参数: $arg"; exit 2 ;;
  esac
done

echo "==> 导出 HEAD 到 $DEST"; step "导出 HEAD 到 $DEST"
rm -rf "$DEST"
mkdir -p "$DEST"
(cd "$ROOT" && git archive HEAD) | tar -x -C "$DEST" || {
  echo "导出失败"; exit 1
}

echo "==> 从零构建"; step "从零构建"
# 并发别开满: 这台机器的核数往往比可用内存多, bc_vm.cpp 一个 cc1plus 就要
# 几百 MB, -j8 会 OOM。默认 2, 可以用 JOBS 覆盖。
JOBS="${JOBS:-2}"
(cd "$DEST" && make -j"$JOBS") > "$DEST/build.log" 2>&1
BUILD_RC=$?
if [ $BUILD_RC -ne 0 ]; then
  echo "构建失败, 日志末尾:"
  tail -20 "$DEST/build.log"
  exit 1
fi

if [ ! -x "$DEST/build/vela.exe" ] && [ ! -x "$DEST/build/vela" ]; then
  echo "构建报告成功但没有产物, 日志末尾:"
  tail -20 "$DEST/build.log"
  exit 1
fi

echo "==> 验收用例"; step "验收用例"
(cd "$DEST" && VELA=build/vela.exe python goal/run.py) | tee "$DEST/cases.log" | tail -2
CASES_RC=${PIPESTATUS[0]}

echo "==> 缓存一致性对拍"; step "缓存一致性对拍"
(cd "$DEST" && VELA=build/vela.exe python tools/cache_diff.py) | tee "$DEST/cache.log" | tail -2
CACHE_RC=${PIPESTATUS[0]}

# REPL 是另一个入口: 多行输入、增量绑定、元命令都只在它里面成立, 跑文件
# 测不到。它的失败也最隐蔽 —— 大多数是"能跑但结果不对"。
echo "==> REPL"; step "REPL"
(cd "$DEST" && python tools/check_repl.py) | tee "$DEST/repl.log" | tail -2
REPL_RC=${PIPESTATUS[0]}

# 工具链: vela check (只编译不执行 + JSON 诊断) 和 vela test (std.test)。
# 它们不跑 goal/ 里的程序, 是另一条入口: 参数、退出码、stdout/stderr 的分工。
echo "==> 工具链: check"; step "工具链: check"
(cd "$DEST" && python tools/check_check.py) | tee "$DEST/check.log" | tail -2
CHECK_RC=${PIPESTATUS[0]}

echo "==> 工具链: test"; step "工具链: test"
(cd "$DEST" && python tools/check_test.py) | tee "$DEST/test.log" | tail -2
TEST_RC=${PIPESTATUS[0]}

# 维护类子命令: why / outdated / doctor / cache。git 相关用例在没有 git 的机器上跳过。
echo "==> 工具链: 维护子命令"; step "工具链: 维护子命令"
(cd "$DEST" && python tools/check_tooling.py) | tee "$DEST/tooling.log" | tail -2
TOOLING_RC=${PIPESTATUS[0]}

# 文档导出: vela doc 的符号索引 / 文本清单。
echo "==> 工具链: doc"; step "工具链: doc"
(cd "$DEST" && python tools/check_docgen.py) | tee "$DEST/docgen.log" | tail -2
DOCGEN_RC=${PIPESTATUS[0]}

# 基准计时。
echo "==> 工具链: bench"; step "工具链: bench"
(cd "$DEST" && python tools/check_bench.py) | tee "$DEST/bench.log" | tail -2
BENCH_RC=${PIPESTATUS[0]}

# 格式化器 (幂等 / 不改 token 序列)。语料 = 仓库里的 lib/std、samples、goal/groups 副本。
echo "==> 工具链: fmt"; step "工具链: fmt"
(cd "$DEST" && python tools/check_fmt.py) | tee "$DEST/fmt.log" | tail -2
FMT_RC=${PIPESTATUS[0]}

# 规范里写着"示例都实际跑过" —— 这个脚本就是那句话的执行者。
echo "==> 规范示例"; step "规范示例"
(cd "$DEST" && python tools/check_spec_examples.py) | tee "$DEST/spec.log" | tail -2
SPEC_RC=${PIPESTATUS[0]}

# 内建有没有被用例碰到。map.has 曾经因为缺 import 而从来没法用, 却没人发现。
echo "==> 内建覆盖"; step "内建覆盖"
(cd "$DEST" && python tools/check_builtin_coverage.py) | tee "$DEST/builtin.log" | tail -2
BUILTIN_RC=${PIPESTATUS[0]}

# 文档里的相对链接指向的文件还在不在。改文件名/拆章节之后最容易死。
echo "==> 文档链接"; step "文档链接"
(cd "$DEST" && python tools/check_doc_links.py) | tee "$DEST/links.log" | tail -2
LINKS_RC=${PIPESTATUS[0]}

# 外部函数 (extern "path"): 用 include/vela.h 编一个 .so 再调一遍。
# 没有 C 编译器就跳过, 有就必须过。
echo "==> 外部函数"; step "外部函数"
(cd "$DEST" && python tools/check_ffi.py) | tee "$DEST/ffi.log" | tail -3
FFI_RC=${PIPESTATUS[0]}

# 包管理: 在临时目录里建真项目, 跑 init / add / install / list / update。
echo "==> 包管理"; step "包管理"
(cd "$DEST" && python tools/check_pkg.py) | tee "$DEST/pkg.log" | tail -2
PKG_RC=${PIPESTATUS[0]}

# 文档里的示例代码真跑一遍, 源码和输出都对上。改实现改了行为、文档还停在
# 老输出上, 只有这条能发现。
echo "==> 文档示例 (doctest)"; step "文档示例 (doctest)"
(cd "$DEST" && python tools/doctest.py) | tee "$DEST/doctest.log" | tail -2
DOCTEST_RC=${PIPESTATUS[0]}

# --explain 的字段表和实现是否同步。表里写了没实现、或加了字段没写进表,
# 都不会有人发现。
echo "==> --explain 字段"; step "--explain 字段"
(cd "$DEST" && python tools/check_explain_fields.py) | tee "$DEST/explain.log" | tail -2
EXPL_FIELDS_RC=${PIPESTATUS[0]}

# 规范里引用的错误消息, 实现里得真的有。改了实现措辞忘了同步规范 -> 规范在撒谎。
echo "==> 规范里的错误消息"; step "规范里的错误消息"
(cd "$DEST" && python tools/check_spec_messages.py) | tee "$DEST/msg.log" | tail -2
MSG_RC=${PIPESTATUS[0]}

# 失败时把详情打出来 —— 偶发失败最怕的就是"只看到 45 passed 1 failed,
# 不知道是哪个用例"。日志留在 build.log 旁边, --keep 时能翻。
if [ $CASES_RC -ne 0 ]; then
  echo
  echo "失败的用例:"
  grep -E "^EXIT|^FAIL" "$DEST/cases.log" || true
fi
if [ $CACHE_RC -ne 0 ]; then
  echo
  echo "对拍差异:"
  grep -E "^DIFF" "$DEST/cache.log" || true
fi
if [ $REPL_RC -ne 0 ]; then
  echo
  echo "REPL 失败:"
  grep -E "^FAIL|^  " "$DEST/repl.log" || true
fi
if [ $SPEC_RC -ne 0 ]; then
  echo
  echo "规范示例失败:"
  grep -E "^  " "$DEST/spec.log" || true
fi
if [ $BUILTIN_RC -ne 0 ]; then
  echo
  echo "没被用到的内建:"
  grep -E "^  " "$DEST/builtin.log" || true
fi
if [ $LINKS_RC -ne 0 ]; then
  echo
  echo "死链:"
  grep -E "^  " "$DEST/links.log" || true
fi
if [ $FFI_RC -ne 0 ]; then
  echo
  echo "外部函数对不上:"
  grep -E "^ok|^FAIL|^跳过" "$DEST/ffi.log" || true
fi
if [ $PKG_RC -ne 0 ]; then
  echo
  echo "包管理验收对不上:"
  grep -E "^ok|^FAIL" "$DEST/pkg.log" || true
fi
if [ $DOCTEST_RC -ne 0 ]; then
  echo
  echo "文档示例对不上:"
  grep -E "^  docs|FAIL|失败" "$DEST/doctest.log" || true
fi
if [ $EXPL_FIELDS_RC -ne 0 ]; then
  echo
  echo "--explain 字段对不上:"
  grep -E "^缺|^规范|^程序" "$DEST/explain.log" || true
fi
if [ $MSG_RC -ne 0 ]; then
  echo
  echo "规范消息对不上:"
  grep -E "^  " "$DEST/msg.log" || true
fi

if [ $CHECK_RC -ne 0 ]; then
  echo
  echo "vela check 对不上:"
  grep -E "^FAIL" "$DEST/check.log" || true
fi
if [ $TEST_RC -ne 0 ]; then
  echo
  echo "vela test 对不上:"
  grep -E "^FAIL" "$DEST/test.log" || true
fi
if [ $TOOLING_RC -ne 0 ]; then
  echo
  echo "维护子命令对不上:"
  grep -E "^FAIL" "$DEST/tooling.log" || true
fi
if [ $DOCGEN_RC -ne 0 ]; then
  echo
  echo "vela doc 对不上:"
  grep -E "^FAIL" "$DEST/docgen.log" || true
fi
if [ $BENCH_RC -ne 0 ]; then
  echo
  echo "vela bench 对不上:"
  grep -E "^FAIL" "$DEST/bench.log" || true
fi
if [ $FMT_RC -ne 0 ]; then
  echo
  echo "vela fmt 对不上:"
  grep -E "^FAIL" "$DEST/fmt.log" || true
fi
if [ $KEEP -eq 0 ]; then
  rm -rf "$DEST"
else
  echo "（保留了 $DEST）"
fi

if [ $CASES_RC -ne 0 ] || [ $CACHE_RC -ne 0 ] || [ $REPL_RC -ne 0 ] ||
   [ $SPEC_RC -ne 0 ] || [ $MSG_RC -ne 0 ] || [ $EXPL_FIELDS_RC -ne 0 ] ||
   [ $LINKS_RC -ne 0 ] || [ $BUILTIN_RC -ne 0 ] || [ $FFI_RC -ne 0 ] ||
   [ $PKG_RC -ne 0 ] || [ $DOCTEST_RC -ne 0 ] || [ $CHECK_RC -ne 0 ] ||
   [ $TEST_RC -ne 0 ] || [ $TOOLING_RC -ne 0 ] || [ $DOCGEN_RC -ne 0 ] ||
   [ $BENCH_RC -ne 0 ] || [ $FMT_RC -ne 0 ]; then
  echo "==> 不通过"; step "不通过"
  exit 1
fi

echo "==> 干净检出全绿"; step "干净检出全绿"
