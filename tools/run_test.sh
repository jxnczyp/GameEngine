#!/bin/zsh
# 带超时检测的测试运行器：卡死立即报 TIMEOUT 并抓线程栈，不干等。
# 用法: tools/run_test.sh <binary> [args...]   环境变量 TIMEOUT 秒数（默认 60）
set -u
BIN="${1:?用法: run_test.sh <binary> [args...]}"; shift
T="${TIMEOUT:-60}"
LOG="/tmp/runtest.$$.log"

"$BIN" "$@" >"$LOG" 2>&1 &
PID=$!

DEAD=0
for i in $(seq 1 $((T * 5))); do   # 每 0.2s 轮询一次，共 T 秒
  if ! kill -0 $PID 2>/dev/null; then DEAD=1; break; fi
  sleep 0.2
done

if [ $DEAD -eq 0 ]; then
  echo "== TIMEOUT(${T}s)：测试疑似卡死，抓取线程栈："
  sample $PID 1 -mayDie 2>/dev/null | sed -n '/Call graph/,+22p'
  kill -9 $PID 2>/dev/null
  echo "== 卡死前输出（尾 25 行）："
  tail -25 "$LOG"
  rm -f "$LOG"
  exit 124
fi

wait $PID 2>/dev/null
RC=$?
echo "== exit=$RC"
tail -8 "$LOG"
rm -f "$LOG"
exit $RC
