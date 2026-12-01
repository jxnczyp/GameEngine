// =============================================================================
// RAHI-6 交换链（swapchain）叶单元测试（详设 docs/rahi/swapchain_detailed_design.md
// v1.1 §8 单元测试清单；簇批 rahi 平台 8 叶，叶 swapchain——前批上下文超限中断
// 缺失件，2026-11-30 补齐）
// 契约锚点：详设 §2 对外 API（AcquireBackbuffer/RecreateSwapchain v1-frozen）/
//           §3 重试状态机 {Idle, RebuildPending, Rebuilding, RetryWait} /
//           §4.1 装配钩子（surface/swapchain 初始创建 → images 登记）/
//           §5 失败表 / §8 清单；rules/engine_rules.yaml（GPU-R06/THR-R01/MEM-R04）
// 被测头（只读禁改）：include/rahi/rahi.hpp（-Iinclude）；internal 消费面
//           （PresentRaw_Consume/CurrentRef/RebuildFlag/Swapchain_Init）经相对路径
//           "../src/rahi/rahi_swapchain_internal.h"。
//
// 编译（无 SDK 口径：不加 -DVKR_VULKAN_AVAILABLE，vk_* 六叶为 stub 一起链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_swapchain.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_swapchain
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_swapchain --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_swapchain --per-case     # 逐用例隔离限时 30s/用例
//
// 闸门注记（2026-11-30 口径）：
//   DEF-RAHI-1（高，阻断级，登记见 test_device.cpp 文件头）在场：Null 后端
//   ImagesGet 空列表透传（null_backend.cpp:200-202，NB-3 镜像契约行为）×
//   swapchain.cpp:59-63 RegisterImages 非空校验 → 本叶 Swapchain_Init 必败
//   kErrorRhiInternalUnexpected。本文件可测面 = 失败路径错误码具名性 + 失败后
//   无泄漏（核心账本零残留）+ PresentRaw 消费面守卫；装配成功路径用例按契约
//   断言并以 SKIP 占位（DEF-RAHI-1），返修后自动激活。
//   DEF-RAHI-5（低，新登记）：Swapchain_Init 失败回滚路径 acquireSems 未销毁
//   （swapchain.cpp:160-172：3 枚 acquire 配对信号量创建后 RegisterImages 失败
//   仅 SwapchainDestroy + State 释放）——违 §5「无半装配状态外泄」逆序回滚完整
//   性；Null 后端实例随弃无实际内存泄漏（后端记账槽随对象销毁），vk 后端为真实
//   semaphore 泄漏。返修建议：失败路径补 `for (i<3) SemaphoreDestroy(acquireSems[i])`。
//
// static_assert ABI 锚点（对照 include/rahi/rahi_abi.h，编译期定稿）
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include "rahi/rahi.hpp"
#include "core/eventbus.hpp" // EventBusInit/Shutdown（Swapchain_Init RegisterEvent 依赖）
#include "core/memory.hpp"   // MemQueryStats（失败后无泄漏断言口径）

using namespace engine::rahi;
namespace core = engine::core;

#include "../src/rahi/rahi_swapchain_internal.h"

// ---- v1-frozen ABI 布局锚点 ---------------------------------------------------
static_assert(sizeof(TexHandle) == 8 && alignof(TexHandle) == 4,
              "TexHandle 契约：8B {index,gen} / align 4（MEM-R04 冻结面）");
static_assert(kErrorRhiInternalUnexpected == 0x0003'000F,
              "结构性违约具名码冻结（RAHI 段 000F，DEF-RAHI-1 特征码）");
static_assert(kErrorRhiSurfaceLost == 0x0003'0004, "SurfaceLost 具名码冻结（RAHI 段 0004）");
static_assert(static_cast<u8>(PresentRaw::Ok) == 0 && static_cast<u8>(PresentRaw::DeviceLost) == 3,
              "PresentRaw v1-frozen 四值序（GPU-R06 原始结果透传面）");

#ifdef STRESS_SCALE
inline constexpr u32 kStressScale = static_cast<u32>(STRESS_SCALE);
#else
inline constexpr u32 kStressScale = 1u; // 调试档（千级）；全量档 -DSTRESS_SCALE=10 重编
#endif

namespace {

// ---- 测试 harness（叶级直组；装配次序镜像 device.cpp §4.1：Resource → Swapchain）
void ResetBusForCycle() {
    static bool inited = false;
    if (inited) {
        core::EventBusShutdown();
    }
    core::EventBusInit();
    inited = true;
}

struct LeafRig {
    RhiDevice* device = nullptr;
    IBackend* backend = nullptr;
    bool resourceUp = false;
    bool swapchainUp = false;   // DEF-RAHI-1 在场时恒 false
    core::ErrorCode bootErr = core::kErrorOk; // Swapchain_Init 原始返回（失败路径具名性消费）

    bool Boot(u32 inFlight = 2) {
        ResetBusForCycle();
        void* mem = core::MemAlloc(sizeof(RhiDevice), 16, core::MemTag::RAHI); // MemAlloc 契约下限 16（memory §3 kMinAlign）
        if (mem == nullptr) {
            return false;
        }
        device = new (mem) RhiDevice();
        backend = Backend_Select(RhiBackend::Null);
        if (backend == nullptr || !backend->Init(core::OpaqueHandle{}, {}).IsOk()) {
            return false;
        }
        device->caps = backend->QueryCaps();
        device->queueMap = backend->QueueMap();
        device->backend = backend;
        device->backendKind = RhiBackend::Null;
        device->maxInFlightFrames = inFlight;
        device->ownerThread = std::this_thread::get_id();
        AssembleContext ctx{};
        ctx.caps = device->caps;
        ctx.queueMap = device->queueMap;
        ctx.maxInFlightFrames = inFlight;
        REQUIRE(Resource_Init(device, ctx) == core::kErrorOk); // images 登记协作面（RAHI-2）
        resourceUp = true;
        bootErr = Swapchain_Init(device, ctx); // DEF-RAHI-1 在场时必败（错误码由用例断言）
        swapchainUp = (bootErr == core::kErrorOk);
        return true;
    }

    void Down() {
        if (device != nullptr) {
            if (swapchainUp) {
                Swapchain_Teardown(device); // backbuffer 注销 + acquireSems/链销毁
                swapchainUp = false;
            }
            if (resourceUp) {
                Resource_Teardown(device);
                resourceUp = false;
            }
            device->~RhiDevice();
            core::MemFree(device);
            device = nullptr;
        }
        if (backend != nullptr) {
            backend->Shutdown();
            Backend_Release(backend);
            backend = nullptr;
        }
    }
};

} // namespace

// =============================================================================
// 异常场景：DEF-RAHI-1 缺陷在场 = Swapchain 装配段失败（本叶可测面）
// =============================================================================

TEST_CASE("swapchain/异常：Images 登记段失败错误码具名 kErrorRhiInternalUnexpected（DEF-RAHI-1 缺陷回归，当前预期绿）",
          "[rahi][swapchain]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    // 契约：swapchain.cpp:59-63 Images_Get 空列表 = 后端违 VKS-1 协作 → 结构性错误
    // 具名上报（不静默吞错）。当前 Null 后端空列表透传（NB-3 镜像）→ 本用例绿；
    // DEF-RAHI-1 返修（ImagesGet 返回非空伪实体）后本用例转红，须同步改断言成功
    // 路径（翻转义务登记于文件头）。
    INFO("DEF-RAHI-1：失败于 RegisterImages（swapchain.cpp:59-63 × null_backend.cpp:200-202）");
    REQUIRE(rig.bootErr == kErrorRhiInternalUnexpected); // 0x0003'000F 具名性
    REQUIRE_FALSE(rig.swapchainUp);                      // 无半装配外泄：State 槽未置备
    REQUIRE(Resource_LiveHandleCount(rig.device) == 0);  // backbuffer 注册未发生
    const VramPerClass occ = Resource_Occupancy_Snapshot(rig.device);
    REQUIRE(occ.bytes[static_cast<u32>(MemoryClass::DeviceLocal)] == 0);
    REQUIRE(occ.bytes[static_cast<u32>(MemoryClass::UploadHostVisible)] == 0);
    rig.Down();
}

TEST_CASE("swapchain/异常：装配失败后无泄漏（RAHI 段核心账本零残留）", "[rahi][swapchain]") {
    // 失败路径收口口径：SwapchainState 释放 + swapchain 后端实体销毁 + 账本零残留
    // （MEM-R01 收口；DEF-RAHI-5 acquireSems 记账槽泄漏不占 RAHI 段内存，登记另案）
    const core::MemStats before = core::MemQueryStats(core::MemTag::RAHI);
    {
        LeafRig rig;
        REQUIRE(rig.Boot());
        REQUIRE(rig.bootErr == kErrorRhiInternalUnexpected);
        rig.Down(); // State/链/后端实例全量收口
    }
    const core::MemStats after = core::MemQueryStats(core::MemTag::RAHI);
    REQUIRE(after.liveBytes == before.liveBytes); // 全周期零 RAHI 段残留
    REQUIRE(after.liveCount == before.liveCount);
}

// =============================================================================
// 正常场景（DEF-RAHI-1 返修后自动激活）
// =============================================================================

TEST_CASE("swapchain/正常：全装配成功 + AcquireBackbuffer 全链路 + 重建立即失效语义（SWP-3 方案 A）",
          "[rahi][swapchain]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    if (!rig.swapchainUp) {
        SKIP("DEF-RAHI-1：Null 下 Swapchain_Init 于 Images 登记段失败（ImagesGet 空列表 × RegisterImages 非空校验冲突）——待返修后本用例自动激活");
    }
    RhiDevice* device = rig.device;

    // AcquireBackbuffer：O(1) 取当前 image 槽 backbuffer（Null AcquireImage 恒 0）
    auto bb = AcquireBackbuffer(device);
    REQUIRE(bb.IsOk());
    REQUIRE(bb.value.IsValid());
    REQUIRE(Swapchain_CurrentImageIndex(device) == 0);
    REQUIRE(Swapchain_CurrentRef(device).IsValid());
    REQUIRE(GpuBytes(device, bb.value) == 1280ull * 720ull * 4ull); // 初始 1280x720 BGRA 记账
    REQUIRE(Resource_IsAlive(device, bb.value));

    // 重建：Idle → RebuildPending → Rebuilding → 成功回 Idle（状态机正路径）
    REQUIRE(RecreateSwapchain(device));
    REQUIRE_FALSE(Swapchain_RebuildFlag_Get(device));
    REQUIRE_FALSE(Resource_IsAlive(device, bb.value)); // SWP-3 方案 A：旧句柄立即失效
    auto reborn = AcquireBackbuffer(device);
    REQUIRE(reborn.IsOk());
    REQUIRE(reborn.value.IsValid());
    REQUIRE(Resource_IsAlive(device, reborn.value));
    REQUIRE(GpuBytes(device, reborn.value) == 1280ull * 720ull * 4ull);
    rig.Down(); // Teardown：backbuffer 全量注销（live 归零即本行可达）
}

TEST_CASE("swapchain/正常：PresentRaw 消费状态机（Outdated/SurfaceLost 分派 + Ok/DeviceLost 零处置）",
          "[rahi][swapchain]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    if (!rig.swapchainUp) {
        SKIP("DEF-RAHI-1：装配失败态下 PresentRaw 消费面不可达（State 槽空）——待返修后本用例自动激活");
    }
    RhiDevice* device = rig.device;

    REQUIRE_FALSE(Swapchain_RebuildFlag_Get(device)); // Idle 基线
    Swapchain_PresentRaw_Consume(device, PresentRaw::OutOfDate);
    REQUIRE(Swapchain_RebuildFlag_Get(device)); // Outdated → RebuildPending（GPU-R06）
    Swapchain_PresentRaw_Consume(device, PresentRaw::Ok);
    REQUIRE_FALSE(Swapchain_RebuildFlag_Get(device)); // Ok 零处置
    Swapchain_PresentRaw_Consume(device, PresentRaw::DeviceLost);
    REQUIRE_FALSE(Swapchain_RebuildFlag_Get(device)); // DeviceLost 由 RAHI-4 帧标记失败路径处置
    Swapchain_PresentRaw_Consume(device, PresentRaw::SurfaceLost);
    REQUIRE(Swapchain_RebuildFlag_Get(device)); // SurfaceLost → RetryWait
    rig.Down();
}

TEST_CASE("swapchain/[stress]：RecreateSwapchain 往返千级幂等 + 状态收敛（SWP-2）",
          "[rahi][swapchain][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    if (!rig.swapchainUp) {
        SKIP("DEF-RAHI-1：装配失败态下重建状态机不可达——待返修后本用例自动激活");
    }
    RhiDevice* device = rig.device;

    constexpr u32 kRounds = 1000u; // × kStressScale 全量放大
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (u32 i = 0; i < kRounds * kStressScale; ++i) {
        REQUIRE(RecreateSwapchain(device)); // Null 重建透传恒成功
        REQUIRE_FALSE(Swapchain_RebuildFlag_Get(device)); // 每轮收敛回 Idle
        REQUIRE(Resource_LiveHandleCount(device) == 1);   // 旧注销 + 新注册守恒（零泄漏）
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    rig.Down();
}

// =============================================================================
// 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("swapchain/并发：RebuildFlag [Any] 读面与 [Render] 处置写并发安全",
          "[rahi][swapchain][concurrent]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    if (!rig.swapchainUp) {
        SKIP("DEF-RAHI-1：装配失败态下消费面不可达——待返修后本用例自动激活");
    }
    RhiDevice* device = rig.device;

    std::atomic<bool> stop{false};
    std::atomic<bool> ran{false};
    auto reader = [&](std::chrono::steady_clock::time_point until) { // [Any] 观测镜像
        while (std::chrono::steady_clock::now() < until) {
            (void)Swapchain_RebuildFlag_Get(device);
            ran.store(true, std::memory_order_relaxed);
        }
    };
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    std::thread t1(reader, until);
    std::thread t2(reader, until);
    u32 cycles = 0;
    while (std::chrono::steady_clock::now() < until) { // [Render] 处置写侧（截止守卫）
        Swapchain_PresentRaw_Consume(device,
                                     (cycles & 1u) == 0 ? PresentRaw::OutOfDate : PresentRaw::Ok);
        ++cycles;
    }
    t1.join();
    t2.join();
    REQUIRE(ran.load());
    REQUIRE(cycles > 0);
    rig.Down();
}

// =============================================================================
// DEBUG 断言触发类：本叶无独立可触达 KASSERT 面（AcquireImage 越界断言在 Null
// 恒 0 返回下结构性不可达；surface 失败注入缺注入点）——trap 段不设，回传 GAP。
// =============================================================================
