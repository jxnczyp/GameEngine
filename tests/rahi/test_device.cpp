// =============================================================================
// RAHI-1 设备与能力（device）叶单元测试（详设 docs/rahi/device_detailed_design.md
// v1.2 §8 单元测试清单；簇批 rahi 平台 8 叶，叶 device）
// 契约锚点：详设 §2 对外 API / §4.1 装配时序 / §5 失败表 / §8 清单；
//           rules/engine_rules.yaml（GPU-R01 / THR-R01 / MEM-R04 / DEP-R04 / TW-DEV-2）
// 被测头（只读禁改）：include/rahi/rahi.hpp + include/rahi/rahi_abi.h（-Iinclude）；
//           internal 面（QueryCaps 快照核对）经相对路径 "../src/rahi/rahi_device_internal.h"
//           （tools/rahi_compile_check_tu.cpp 先例）。
//
// 编译（无 SDK 口径：不加 -DVKR_VULKAN_AVAILABLE，vk_* 六叶为 stub 一起链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_device.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_device
//   （Catch2 v3 amalgamated 自带 main，禁 CATCH_CONFIG_MAIN；vk stub 叶必须参与
//     链接——device.cpp 引用 VkBackend_Create 符号。）
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_device --order decl   # 整进程限时 60s（TIMEOUT）
//   bash tools/run_test.sh ./test_device --per-case     # 逐用例隔离限时 30s/用例
//   （本文件用例互相独立：每用例自建/自毁 Device、事件总线按周期 Reset；
//     无跨用例顺序依赖，--order decl 仅为可读性推荐。）
//
// DEBUG 断言触发类用例：文件末尾 #if defined(RAHI_TEST_ASSERT_TRAP) 独立编译段
// （触发即 std::abort()，默认二进制不可含）。验证方式：单独 TU + 本叶专属宏，
// DEBUG 编译，逐 case 名称过滤运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DRAHI_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_device.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_device_asserts
//   bash tools/run_test.sh ./test_device_asserts "trap: Backend_Select 非法分支"
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   DEF-RAHI-1（高，阻断级）Null 后端 ImagesGet 空列表 × Swapchain RegisterImages
//          非空校验冲突 → Null 下 CreateDevice 必败：null_backend.cpp:200-202
//          「ImagesGet 返回空 span（其详设 §2 明文登记：空列表透传，Null 下零
//          image，VKS-1 定稿形态镜像）」vs swapchain.cpp:57-63「images.empty() →
//          kErrorRhiInternalUnexpected（结构性错误）」。后果：Swapchain_Init 于
//          装配序第 5 段必败 → CreateDevice 返回 kErrorRhiInternalUnexpected
//          （0x0003'000F）→ DEP-R05「无 GPU 环境全 API 空跑联测」战略目标整体
//          不可达（resource/framesync/command/upload/stats 公共面端到端联测全被
//          阻断）。返修建议：方案 B——Null 后端 ImagesGet 返回 1 枚递增伪实体
//          （同时满足 RegisterImages 非空校验与 AcquireBackbuffer 索引面；若仅
//          放宽 RegisterImages 允许空列表，AcquireBackbuffer 将走 imageIndex 越界
//          断言，Null 下仍不可用）。本文件用例「DEF-RAHI-1 缺陷回归」按契约断言
//          成功路径，返修前预期红；其余全装配用例经 SKIP（DEF-RAHI-1）占位，
//          返修后自动激活。
//   GAP-1  装配钩子缺注册 → InvalidParam / 钩子中途失败逆序回滚（详设 §8 异常行）：
//          LeafHook_Register 仅注册不注销（device.cpp:86-101 无 unregister 面），
//          六真实叶 TU 静态注册先于任何用例执行，测试无法构造缺注册/失败注入；
//          需实现侧暴露测试钩子（如强制复位注册表 internal 面）后补，回传。
//   GAP-2  Create/DestroyDevice 并发调用 DEBUG 断言（详设 §8 并发行）：实现无
//          并发调用断言设施（device.cpp 仅 assembling 收口断言，无 [Game] Owner
//          线程身份校验），无法覆盖，回传。
//   GAP-3  DeviceLost（实例级失败映射）路径：Null 后端失败码映射表空集（其详设
//          §5 结构性不可达 + 防御断言），无注入点，回传（vk 后端批次覆盖）。
//   GAP-4  合规扫描类（vk/Profiler/PlatformWindow 直调/banned_edges 零扫描）：
//          仓库/CI 级静态检查，非单测文件可承载，回传。
//   注记-1 冷启动 <300ms 预算回归（详设 §6）：Null 后端全 no-op 下为量级观测
//          非硬线；实现侧基准承接，本文件不作断言（CI 抖动假阳性风险）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include "rahi/rahi.hpp"
#include "core/eventbus.hpp" // EventBusInit/Shutdown（internal 面，叶内周期复位用）

// internal 面（设备壳字段核对；相对路径先例 = tools/rahi_compile_check_tu.cpp）
#include "../src/rahi/rahi_device_internal.h"

using namespace engine::rahi;
namespace core = engine::core;

namespace {

// ---- v1-frozen ABI 布局锚点（对照 include/rahi/rahi_abi.h，编译期定稿）--------
static_assert(sizeof(TexHandle) == 8 && alignof(TexHandle) == 4,
              "TexHandle 契约：8B {index,gen} / align 4（MEM-R04 Core Handle 冻结面）");
static_assert(sizeof(UploadTicket) == 8, "UploadTicket 契约：u64 代际票据");
static_assert(sizeof(BarrierAuthToken) == 8, "BarrierAuthToken 契约：u64 当帧令牌");
static_assert(kUploadMaxChunkBytes == (16ull << 20), "GPU-R05：单块 ≤16MB");
static_assert(RhiBackend::Null != RhiBackend::Vulkan, "RhiBackend v1-frozen 两分支（DEV-4 不设 Metal 残桩）");

// ---- 测试 harness ------------------------------------------------------------
// 事件总线按 Device 周期 Reset：Swapchain_Init 每次 CreateDevice 都调用
// RegisterEvent（eventbus 重名 = DEBUG 断言），Shutdown+Init 清空注册表规避。
void ResetBusForCycle() {
    static bool inited = false;
    if (inited) {
        core::EventBusShutdown();
    }
    core::EventBusInit();
    inited = true;
}

// 全路径 CreateDevice（DEF-RAHI-1 在场时 SKIP；返修后全部用例自动激活）。
RhiDevice* MakeFullDeviceOrNull(u32 inFlight) {
    ResetBusForCycle();
    DeviceDesc desc{};
    desc.maxInFlightFrames = inFlight;
    auto result = CreateDevice(desc);
    if (result.IsErr()) {
        SKIP("DEF-RAHI-1：Null 下 CreateDevice 于 Swapchain 装配段失败（ImagesGet 空列表 × RegisterImages 非空校验冲突）——待返修后本用例自动激活");
    }
    return result.value;
}

} // namespace

// =============================================================================
// 正常场景
// =============================================================================

TEST_CASE("device/正常：Null 后端 CreateDevice 全装配成功 + 周期可重复（DEF-RAHI-1 缺陷回归，当前预期红）", "[rahi][device]") {
    ResetBusForCycle();
    DeviceDesc desc{};
    desc.maxInFlightFrames = 2;
    auto result = CreateDevice(desc);
    INFO("DEF-RAHI-1：契约 = Null 后端全 API 空跑联测入口（DEP-R05）；当前实现在 Swapchain 装配段必败（swapchain.cpp RegisterImages 空列表校验 × null_backend.cpp ImagesGet 空列表透传）；返修后本用例转绿");
    REQUIRE(result.IsOk());
    RhiDevice* device = result.value;
    REQUIRE(device != nullptr);
    REQUIRE(device->backendKind == RhiBackend::Null);
    REQUIRE(device->maxInFlightFrames == 2);
    REQUIRE(device->backend != nullptr);
    REQUIRE_FALSE(device->assembling); // 装配窗口已收敛（§4.1）

    // 周期可重复：DestroyDevice → 再 CreateDevice（钩子注册表持久，状态逐周期重建）
    REQUIRE(FlushIdle(device) == core::kErrorOk);
    DestroyDevice(device);

    ResetBusForCycle();
    auto second = CreateDevice(desc);
    REQUIRE(second.IsOk());
    DestroyDevice(second.value);
}

TEST_CASE("device/边界：maxInFlightFrames ∈ {2,3} 合法装配", "[rahi][device]") {
    RhiDevice* d2 = MakeFullDeviceOrNull(2);
    REQUIRE(d2 != nullptr);
    DestroyDevice(d2);

    RhiDevice* d3 = MakeFullDeviceOrNull(3);
    REQUIRE(d3 != nullptr);
    REQUIRE(d3->maxInFlightFrames == 3);
    DestroyDevice(d3);
}

TEST_CASE("device/正常：QueryCaps 快照冻结不可变 + 值拷贝语义（DEV-2 决议）", "[rahi][device]") {
    RhiDevice* device = MakeFullDeviceOrNull(2);
    REQUIRE(device != nullptr);

    const GpuCaps first = QueryCaps(device);
    const GpuCaps second = QueryCaps(device); // O(1) 只读快照，两次一致
    REQUIRE(first.maxTextureSize == second.maxTextureSize);
    REQUIRE(first.supportedFormatsMask == second.supportedFormatsMask);

    // 与 Null 后端保守能力表契约一致（null_backend 详设 §2：全 false 能力面）
    REQUIRE(first.maxTextureSize == 4096);
    REQUIRE(first.maxPushConstantsSize == 0);
    REQUIRE(first.texelRowAlignment == 4);
    REQUIRE(first.minUniformOffsetAlignment == 256);
    for (u32 i = 0; i < kGpuFeatureCount; ++i) {
        REQUIRE_FALSE(first.features[i]); // 全 false → 上层保守路径（C7）
    }
    REQUIRE(first.queueMap.access == QueueAccess::Shared); // §5.4 退化合并
    for (u32 q = 0; q < 3; ++q) {
        REQUIRE(first.queueMap.family[q] == 0); // 三族 → 单虚拟队列
    }

    // 值拷贝语义：修改副本不影响设备内快照（快照装配期冻结）
    GpuCaps mutated = first;
    mutated.maxTextureSize = 0;
    mutated.queueMap.access = QueueAccess::Exclusive;
    REQUIRE(QueryCaps(device).maxTextureSize == first.maxTextureSize);
    REQUIRE(QueryCaps(device).queueMap.access == QueueAccess::Shared);
    REQUIRE(device->caps.maxTextureSize == first.maxTextureSize);

    DestroyDevice(device);
}

// =============================================================================
// 边界 / 异常
// =============================================================================

TEST_CASE("device/边界：maxInFlightFrames {1,4} 越界 → InvalidParam，不进入装配", "[rahi][device]") {
    for (u32 bad : {1u, 4u, 0u}) {
        ResetBusForCycle();
        DeviceDesc desc{};
        desc.maxInFlightFrames = bad;
        auto result = CreateDevice(desc);
        REQUIRE(result.IsErr());
        REQUIRE(result.error == kErrorRhiInvalidParam); // 0x0001'0002 通用段镜像
    }
    // 越界失败后正常创建不受污染（无半装配状态外泄，§5）
    RhiDevice* device = MakeFullDeviceOrNull(2);
    REQUIRE(device != nullptr);
    DestroyDevice(device);
}

TEST_CASE("device/异常：requiredFeatures 缺失 → NotSupported 具名（Renderer 降级触发源）", "[rahi][device]") {
    ResetBusForCycle();
    DeviceDesc desc{};
    const GpuFeature required[] = {GpuFeature::AsyncCompute, GpuFeature::Timestamps};
    desc.requiredFeatures = required; // Null 后端 Caps 全 false → 必缺失
    auto result = CreateDevice(desc);
    REQUIRE(result.IsErr());
    REQUIRE(result.error == kErrorRhiNotSupported); // 0x0001'0007 具名上报
}

TEST_CASE("device/异常：optionalFeatures 缺失不阻塞装配", "[rahi][device]") {
    // optional 仅登记意向，缺失不影响 CreateDevice 结果（详设 §8 边界行）
    RhiDevice* device = MakeFullDeviceOrNull(2);
    REQUIRE(device != nullptr);
    DestroyDevice(device);

    ResetBusForCycle();
    DeviceDesc desc{};
    const GpuFeature optional[] = {GpuFeature::BC7, GpuFeature::ASTC};
    desc.optionalFeatures = optional;
    auto result = CreateDevice(desc);
    // optional 不参与校验：结果与无 optional 时一致（DEF-RAHI-1 在场时同样失败于
    // Swapchain 段而非 required 校验段——错误码可区分两种失败）
    if (result.IsErr()) {
        REQUIRE(result.error == kErrorRhiInternalUnexpected); // DEF-RAHI-1 特征码
        SKIP("DEF-RAHI-1：失败于 Swapchain 段（非 optional 校验段），返修后转成功路径");
    }
    DestroyDevice(result.value);
}

TEST_CASE("device/异常：Vulkan 后端无 SDK stub → Backend_Select 空 → NotSupported（降级路径）", "[rahi][device]") {
    // 无 SDK 编译档（不加 -DVKR_VULKAN_AVAILABLE）：VkBackend_Create 恒 nullptr
    REQUIRE(VkBackend_Create() == nullptr);
    REQUIRE(Backend_Select(RhiBackend::Vulkan) == nullptr);

    ResetBusForCycle();
    DeviceDesc desc{};
    desc.backend = RhiBackend::Vulkan;
    auto result = CreateDevice(desc);
    REQUIRE(result.IsErr());
    REQUIRE(result.error == kErrorRhiNotSupported);
}

TEST_CASE("device/异常：DestroyDevice/Backend_Release(nullptr) Null 安全", "[rahi][device]") {
    REQUIRE_NOTHROW(DestroyDevice(nullptr));   // 不崩溃（句柄类 API 惯例，device.cpp:225）
    REQUIRE_NOTHROW(Backend_Release(nullptr)); // 多态后端回收 Null 安全（device.cpp:255）
}

// =============================================================================
// 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("device/并发：QueryCaps 多线程只读快照并发安全（[Any] 面）", "[rahi][device][concurrent]") {
    RhiDevice* device = MakeFullDeviceOrNull(2);
    REQUIRE(device != nullptr);
    const GpuCaps reference = QueryCaps(device);

    constexpr auto kDeadline = std::chrono::milliseconds(300);
    std::atomic<bool> mismatch{false};
    std::atomic<bool> ran{false};
    auto reader = [&](std::chrono::steady_clock::time_point until) {
        while (std::chrono::steady_clock::now() < until) {
            const GpuCaps snapshot = QueryCaps(device); // 值拷贝：无锁零成本扩散
            if (snapshot.maxTextureSize != reference.maxTextureSize ||
                snapshot.supportedFormatsMask != reference.supportedFormatsMask) {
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

    DestroyDevice(device);
}

// =============================================================================
// DEBUG 断言触发类（独立编译段；默认二进制不编译本段）
// =============================================================================

#if defined(RAHI_TEST_ASSERT_TRAP)

TEST_CASE("trap: Backend_Select 非法分支断言（DEV-4：不设 Metal 残桩）", "[rahi][device][trap]") {
    Backend_Select(static_cast<RhiBackend>(200)); // KASSERT → abort
}

#endif // RAHI_TEST_ASSERT_TRAP
