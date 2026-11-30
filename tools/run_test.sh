#!/bin/zsh
# 带超时检测的测试运行器：卡死立即报 TIMEOUT 并抓线程栈，不干等。
# 所有测试（含逐用例）一律经本脚本运行，保证任何测试都有时间限制。
# 用法:
#   tools/run_test.sh <binary> [args...]   整进程限时（环境变量 TIMEOUT 秒，默认 60）
#   tools/run_test.sh <binary> --per-case  逐用例隔离限时（环境变量 PER_CASE_TIMEOUT 秒/用例，默认 30）
#                                          每用例独立进程（Catch2 --list-test-names-only 列举），
#                                          单用例卡死不拖累其余用例，超时该用例记 TIMEOUT 并抓栈。
set -u
BIN="${1:?用法: run_test.sh <binary> [args...|--per-case]}"; shift
T="${TIMEOUT:-60}"

# run_with_timeout <秒> <命令...>：限时执行；超时抓线程栈 + kill -9，返回 124
run_with_timeout() {
  local t="$1"; shift
  local log="/tmp/runtest.$$.log"
  "$@" >"$log" 2>&1 &
  local pid=$!
  local i
  for i in $(seq 1 $((t * 5))); do   # 每 0.2s 轮询一次，共 t 秒
    if ! kill -0 $pid 2>/dev/null; then break; fi
    sleep 0.2
  done
  if kill -0 $pid 2>/dev/null; then
    echo "== TIMEOUT(${t}s)：测试疑似卡死，抓取线程栈："
    sample $pid 1 -mayDie 2>/dev/null | sed -n '/Call graph/,+22p'
    kill -9 $pid 2>/dev/null
    echo "== 卡死前输出（尾 25 行）："
    tail -25 "$log"
    rm -f "$log"
    return 124
  fi
  wait $pid 2>/dev/null
  local rc=$?
  echo "== exit=$rc"
  tail -8 "$log"
  rm -f "$log"
  return $rc
}

if [ "${1:-}" = "--per-case" ]; then
  shift
  PC_T="${PER_CASE_TIMEOUT:-30}"
  # 用例名解析走 XML 列举（本仓库 Catch2 构建无 --list-test-names-only）
  cases=$("$BIN" --list-tests --reporter xml 2>/dev/null \
          | sed -n 's/^[[:space:]]*<Name>\(.*\)<\/Name>[[:space:]]*$/\1/p')
  if [ -z "$cases" ]; then
    echo "== 无法列举用例（$BIN --list-tests 无输出），回退整进程限时 ${T}s"
    run_with_timeout "$T" "$BIN" "$@"
    exit $?
  fi
  n=0; ntimeout=0; nfail=0
  for c in ${(f)cases}; do
    n=$((n+1))
    echo "---- [$n] $c（限时 ${PC_T}s）----"
    run_with_timeout "$PC_T" "$BIN" "$c"
    rc=$?
    if [ $rc -eq 124 ]; then ntimeout=$((ntimeout+1)); fi
    if [ $rc -ne 0 ]; then nfail=$((nfail+1)); fi
  done
  echo "== 共 $n 用例：失败/超时 $nfail（其中 TIMEOUT $ntimeout）"
  if [ $ntimeout -gt 0 ]; then exit 124; fi
  if [ $nfail -gt 0 ]; then exit 1; fi
  exit 0
fi

run_with_timeout "$T" "$BIN" "$@"
exit $?
