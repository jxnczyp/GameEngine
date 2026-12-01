// =============================================================================
// VK-1 Vulkan 设备上下文（vk_device）叶单元测试——stub 档（无 Vulkan SDK 编译口径）
// 详设 docs/rahi/vk_device_detailed_design.md（v1.1 §8 单元测试清单）；
// 簇批 vk_* 批 A（vk_device / vk_command / vk_resource），叶 vk_device。
//
// 【档位口径（强制）】本机无 Vulkan SDK：编译**不加** -DVKR_VULKAN_AVAILABLE，
// vk_device.cpp 走 #else stub 段（vk_device.cpp:534 起）。stub 档可测面 = 本文件
// 全部范围：VkBackend_Create 恒 nullptr / Vk_CtxView 恒 nullptr / stub static_assert
// 登记存在性（编译期旁证）/ 具名错误码 ABI 锚点。真实档行为测试见文件尾挂账。
//
// 契约锚点：vk_device 详设 §2（IBackend 接缝）/ §4.1 装配时序 / §5 失败映射 /
//           §8 清单；src/rahi/rahi_backend.h（internal 接缝唯一定义点）；
//           include/rahi/rahi_abi.h §2.2 错误码冻结值。
//
// 被测头（只读禁改）：include/rahi/rahi.hpp + include/rahi/rahi_abi.h（-Iinclude）；
//           internal 面（本叶唯一可测面，vk 叶零对外公共 API）经相对路径
//           "../src/rahi/backends/vulkan/vk_device.h"（vk_common.h 零 SDK 依赖，
//           stub 档头链可编译——vk_device.cpp:534 登记同源）。
//
// 编译（无 SDK 口径：不加 -DVKR_VULKAN_AVAILABLE，vk_* 六叶为 stub 一起链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_vk_device.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_vk_device
//   （Catch2 v3 amalgamated 自带 main，禁 CATCH_CONFIG_MAIN；vk stub 叶必须参与
//     链接——device.cpp 引用 VkBackend_Create 符号。）
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_vk_device --order decl   # 整进程限时 60s（TIMEOUT）
//   bash tools/run_test.sh ./test_vk_device --per-case     # 逐用例隔离限时 30s/用例
//
// 【真实档登记挂账】VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活。
//   激活条件：本机安装 Vulkan SDK（vulkan/vulkan.h 可达）+ 编译命令追加
//   -DVKR_VULKAN_AVAILABLE + 同一 clang++ 命令行重编本文件。激活后须补测：
//   VK-ACC-1 全实例/设备装配链路（详设 §8 正常行：Init → DeviceCtx 冻结发布）
//   VK-ACC-2 QueueMap 三族独立与 Shared 退化两形态（详设 §8 正常行/§5.4）
//   VK-ACC-3 requiredFeatures 恰缺一项 → NotSupported 具名（详设 §5）
//   VK-ACC-4 扩展恰缺一项（surface/swapchain）→ ExtensionMissing 映射（详设 §5）
//   VK-ACC-5 Init 中途失败（子叶装配失败）无半状态发布（详设 §8 异常行）
//   VK-ACC-6 DeviceCtx 冻结后子叶并发消费安全（详设 §8 并发行）
//   （文件尾挂账用例以 SKIP 占位，真实档编译后可见。）
//
// stub 档 static_assert 登记验证口径（vk_device.cpp:543 `static_assert(true,
// "[VKR] ...")`）：运行期不可观测，验证 = 本文件以无 -DVKR_VULKAN_AVAILABLE
// 编译**链接成功**（#else stub 段生效的编译期旁证，真实段需 SDK 头必失败）+
// VkBackend_Create 运行时恒 nullptr（stub 行为旁证）。两者由编译闸门 + 用例 1 承载。
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   无 stub 档硬缺陷。stub 段行为（VkBackend_Create=nullptr / Vk_CtxView=nullptr）
//   与任务书门控决策及详设 §5 降级链（Backend_Select(Vulkan)=nullptr → RAHI-1
//   NotSupported 具名 → Renderer Null 兜底）完全一致；test_device.cpp:230-241
//   已有降级链端到端先例，本文件不重复（只测 stub 层行为本身）。
//   GAP-VKD-1（挂账）详设 §8 全部真实档用例（VK-ACC-1~6）stub 档不可构造，回传。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <type_traits>

#include "rahi/rahi.hpp"

// internal 面（本叶唯一可测面；相对路径先例 = tests/rahi/test_device.cpp:68）
#include "../src/rahi/backends/vulkan/vk_device.h"

using namespace engine::rahi;

namespace {

// ---- v1-frozen ABI 具名错误码锚点（对照 include/rahi/rahi_abi.h §2.2，编译期定稿；
//      详设 §5 失败映射表落点码——值漂移即 ABI 破坏，编译期拦截）------------------
static_assert(kErrorRhiNotImplemented == 0x0003'000A,
              "kErrorRhiNotImplemented 契约：0x0003'000A 分发表未登记（vk_device §5 登记码）");
static_assert(kErrorRhiSurfaceLost == 0x0003'0004,
              "kErrorRhiSurfaceLost 契约：0x0003'0004（MapVkResult 映射落点，vk_device.cpp:61）");
static_assert(kErrorRhiDeviceLost == 0x0003'0001,
              "kErrorRhiDeviceLost 契约：0x0003'0001（vkQueueSubmit 失败映射终值）");
static_assert(kErrorRhiOutOfDeviceMemory == 0x0003'0002,
              "kErrorRhiOutOfDeviceMemory 契约：0x0003'0002（OUT_OF_{DEVICE,HOST}_MEMORY 映射）");
static_assert(kErrorRhiExtensionMissing == 0x0003'0009,
              "kErrorRhiExtensionMissing 契约：0x0003'0009（扩展缺失映射，vk_device §2）");
static_assert(kErrorRhiInternalUnexpected == 0x0003'000F,
              "kErrorRhiInternalUnexpected 契约：0x0003'000F 结构性违约");
static_assert(kErrorRhiNotSupported == 0x0001'0007,
              "kErrorRhiNotSupported 契约：0x0001'0007 required 缺失具名（Core 通用段镜像）");
static_assert(kErrorRhiInvalidParam == 0x0001'0002,
              "kErrorRhiInvalidParam 契约：0x0001'0002 通用段镜像");

// ---- [stress] 规模常量（调试档千级；全量档 -DSTRESS_SCALE=10 重编）------------
#ifndef STRESS_SCALE
#define STRESS_SCALE 1
#endif
inline constexpr u32 kStressRounds = 1000u * static_cast<u32>(STRESS_SCALE);

} // namespace

// =============================================================================
// 正常场景（stub 档唯一可测面）
// =============================================================================

TEST_CASE("vk_device/stub：VkBackend_Create 恒 nullptr（stub 档唯一工厂行为，幂等可重复）",
          "[rahi][vk_device]") {
    // 契约：无 SDK（未定义 VKR_VULKAN_AVAILABLE）→ nullptr（rahi_backend.h:166 注记
    // + vk_device.cpp:547 stub 定义）；多次调用恒 nullptr（无状态工厂，无半装配外泄）。
    REQUIRE(VkBackend_Create() == nullptr);
    REQUIRE(VkBackend_Create() == nullptr);
    REQUIRE(VkBackend_Create() == nullptr);
}

TEST_CASE("vk_device/stub：Vk_CtxView 恒 nullptr（无 DeviceCtx 半装配状态发布，详设 §4.1 旁证）",
          "[rahi][vk_device]") {
    // 契约：DeviceCtx 冻结发布仅发生在真实档 Init 成功后（详设 §4.1）；stub 档
    // 任何时点不可见发布态（vk_device.cpp:545 stub 恒 nullptr）。
    REQUIRE(Vk_CtxView() == nullptr);
    REQUIRE(VkBackend_Create() == nullptr); // 工厂与上下文视图 stub 口径同源
    REQUIRE(Vk_CtxView() == nullptr);       // 工厂调用不改变视图可见性
}

TEST_CASE("vk_device/stub：BackendEntityRef u64 裸别名锚点（0=null，无成员可比较）",
          "[rahi][vk_device]") {
    // 实现陷阱口径：BackendEntityRef = u64 裸别名（rahi_backend.h:26），判空只用
    // 值比较（无 .id/.IsValid 成员）；编译期锚定别名不漂移。
    static_assert(std::is_same_v<BackendEntityRef, u64>,
                  "BackendEntityRef 契约：u64 裸别名（实体引用跨叶编码唯一形态）");
    BackendEntityRef nullRef = 0;
    REQUIRE(nullRef != 1u); // 直接值比较（裸别名口径旁证）
}

// =============================================================================
// 压力 / 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("vk_device/[stress]：stub 面千级工厂/视图查询往返恒 nullptr + 截止守卫 + 时间上限",
          "[rahi][vk_device][stress]") {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    const auto t0 = std::chrono::steady_clock::now();
    for (u32 i = 0; i < kStressRounds; ++i) {
        REQUIRE(VkBackend_Create() == nullptr);
        REQUIRE(Vk_CtxView() == nullptr);
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    REQUIRE(elapsed < std::chrono::seconds(10)); // 时间上限断言（超时即失败）
}

TEST_CASE("vk_device/并发：stub 面多线程并发查询恒 nullptr 无竞态（[Any] 只读面）",
          "[rahi][vk_device][concurrent]") {
    constexpr auto kDeadline = std::chrono::milliseconds(300);
    std::atomic<bool> mismatch{false};
    std::atomic<bool> ran{false};
    auto reader = [&](std::chrono::steady_clock::time_point until) {
        while (std::chrono::steady_clock::now() < until) {
            if (VkBackend_Create() != nullptr) {
                mismatch.store(true, std::memory_order_relaxed);
            }
            if (Vk_CtxView() != nullptr) {
                mismatch.store(true, std::memory_order_relaxed);
            }
            ran.store(true, std::memory_order_relaxed);
        }
    };
    const auto until = std::chrono::steady_clock::now() + kDeadline;
    std::thread t1(reader, until);
    std::thread t2(reader, until);
    reader(until); // 主线程同跑
    t1.join();
    t2.join();
    REQUIRE(ran.load());
    REQUIRE_FALSE(mismatch.load());
}

// =============================================================================
// 真实档挂账占位（SDK 就绪后激活）
// =============================================================================

TEST_CASE("vk_device/挂账：VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活",
          "[rahi][vk_device][pending]") {
#if defined(VKR_VULKAN_AVAILABLE)
    SKIP("真实档已编译：stub 断言不适用；VK-ACC-1~6 行为测试随 SDK 就绪激活（激活条件见文件头）");
#else
    // stub 档守门：确认当前确为 stub 编译档（挂账用例不误报绿色）
    REQUIRE(VkBackend_Create() == nullptr);
    REQUIRE(Vk_CtxView() == nullptr);
#endif
}
