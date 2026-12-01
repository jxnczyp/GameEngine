# =============================================================================
# kengine 根构建脚本
# 产物：
#   kengine_core  —— 静态库（src/core 全部 .cpp，含 binser/chan/containers/
#                    jobs/memory/platform 子目录及顶层 base_types/diag/eventbus）
#   kengine_math  —— INTERFACE 库（include/math 纯头文件数学库）
#   tests/ 下 16 个 test_* 可执行测试（见 tests/CMakeLists.txt）
# 无外部依赖下载：Catch2 v3 已 amalgamated 于 tests/third_party/
# =============================================================================
cmake_minimum_required(VERSION 3.16)
project(kengine LANGUAGES CXX)

# ---- 语言标准（按测试/实现编译口径：-std=c++20，无扩展）---------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---- 线程库（core 的 eventbus/jobs/platform/memory 使用 std::thread/atomic）--
find_package(Threads REQUIRED)

# ---- math：纯头文件 INTERFACE 库 --------------------------------------------
add_library(kengine_math INTERFACE)
target_include_directories(kengine_math INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(kengine_math INTERFACE cxx_std_20)

# ---- core：静态库 -------------------------------------------------------------
# src/core/*.cpp 递归收集（CONFIGURE_DEPENDS：新增源文件自动重配）。
# jobs_internal.hpp 为内部头，不在收集范围（*.cpp）。
file(GLOB_RECURSE KENGINE_CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp)
add_library(kengine_core STATIC ${KENGINE_CORE_SOURCES})
target_include_directories(kengine_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(kengine_core PUBLIC cxx_std_20)
target_link_libraries(kengine_core
  PUBLIC
    kengine_math       # math 为纯头实现，core 头文件依赖其 include/ 路径
    Threads::Threads   # std::thread/atomic 运行时支持
)

# ---- ecs：静态库（src/ecs/*.cpp 递归收集；公共头 include/ecs + 契约头 src/ecs）----
file(GLOB_RECURSE KENGINE_ECS_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ecs/*.cpp)
add_library(kengine_ecs STATIC ${KENGINE_ECS_SOURCES})
target_include_directories(kengine_ecs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(kengine_ecs PUBLIC cxx_std_20)
target_link_libraries(kengine_ecs
  PUBLIC
    kengine_core       # ECS → Core（dag_edges 合法边；分配器/Result/日志/容器/FrameTime）
    Threads::Threads
)

# ---- 测试（每个 test_*.cpp 一个可执行目标，Catch2 amalgamated 公共对象库）----
enable_testing()
add_subdirectory(tests)
