#!/bin/zsh
# 临时脚本：ASAN 重编 test_jobs（定位 SIGSEGV 用，验证后删除）
set -e
cd /Volumes/data/work/GameEngine
mkdir -p build
clang++ -std=c++20 -g -O1 -fsanitize=address -Iinclude -Itests/third_party \
  tests/third_party/catch_amalgamated.cpp tests/core/test_jobs.cpp \
  src/core/jobs/jobs_core.cpp src/core/jobs/jobs_sched.cpp \
  src/core/jobs/jobs_api.cpp src/core/chan/chan.cpp \
  src/core/containers/containers.cpp src/core/memory/memory.cpp \
  src/core/base_types.cpp src/core/platform/platform.cpp \
  src/core/eventbus.cpp -o build/test_jobs_asan -pthread
echo "BUILD OK"
