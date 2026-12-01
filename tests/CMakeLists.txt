# =============================================================================
# kengine 测试构建
# - Catch2 v3 amalgamated（tests/third_party/catch_amalgamated.cpp，自带 main）
#   编为公共 OBJECT 库 catch2_amalgamated，各测试可执行目标各自链接一份
#   （等价于原口径「catch_amalgamated.cpp + test_*.cpp 逐 TU 编译」）。
# - 每个测试文件头部的 DEBUG 断言触发段（*_TEST_ASSERT_TRAP / MATH_TEST_ASSERT_TRAP）
#   默认不编译，与本仓库 run_test.sh 默认构建口径一致，不在此单独建目标。
# =============================================================================
cmake_minimum_required(VERSION 3.16)

# ---- Catch2 amalgamated 公共对象库 ------------------------------------------
add_library(catch2_amalgamated OBJECT third_party/catch_amalgamated.cpp)
target_include_directories(catch2_amalgamated PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_compile_features(catch2_amalgamated PUBLIC cxx_std_17)

# ---- 测试目标辅助函数 --------------------------------------------------------
# kengine_add_test(<name> <source>)：
#   可执行目标 <name>，链接 catch2_amalgamated + kengine_core，
#   并注册为 CTest 用例（enable_testing 已在根 CMakeLists 开启）。
function(kengine_add_test NAME SOURCE)
  add_executable(${NAME} ${SOURCE})
  target_link_libraries(${NAME} PRIVATE catch2_amalgamated kengine_core)
  add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

# ---- core 簇 ------------------------------------------------------------------
kengine_add_test(test_base_types core/test_base_types.cpp)
kengine_add_test(test_binser     core/test_binser.cpp)
kengine_add_test(test_chan       core/test_chan.cpp)
kengine_add_test(test_containers core/test_containers.cpp)
kengine_add_test(test_diag       core/test_diag.cpp)
kengine_add_test(test_eventbus   core/test_eventbus.cpp)
kengine_add_test(test_jobs       core/test_jobs.cpp)
kengine_add_test(test_memory     core/test_memory.cpp)
kengine_add_test(test_platform   core/test_platform.cpp)

# ---- math 簇 ------------------------------------------------------------------
kengine_add_test(test_frustum  math/test_frustum.cpp)
kengine_add_test(test_geometry math/test_geometry.cpp)
kengine_add_test(test_mat      math/test_mat.cpp)
kengine_add_test(test_numeric  math/test_numeric.cpp)
kengine_add_test(test_quat     math/test_quat.cpp)
kengine_add_test(test_rand     math/test_rand.cpp)
kengine_add_test(test_vec      math/test_vec.cpp)
