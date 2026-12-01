// =============================================================================
// RAHI-7 统计与观测（stats_obs）叶单元测试（详设
// docs/rahi/stats_obs_detailed_design.md v1.1 §8 单元测试清单；
// 簇批 rahi 平台 8 叶，叶 stats_obs——前批上下文超限中断缺失件，2026-11-30 补齐）
// 契约锚点：详设 §2 对外 API（QueryGpuStats v1-frozen；GpuStats v1-evolving）/
//           §4.2 置备-拉取-上报节拍（STS-1 内联拉取口径）/ §8 清单；
//           rules/engine_rules.yaml（MEM-R05/MEM-R07/X11/THR-R01）
// 被测头（只读禁改）：include/rahi/rahi.hpp（-Iinclude）；internal 消费面
//           （Stats_Init/Stats_ProvisionIfDirty/ProfilerHook_Register）经相对路径
//           "../src/rahi/rahi_stats_internal.h"。
//
// 编译（无 SDK 口径；vk stub 叶必须参与链接——device.cpp 引用 VkBackend_Create）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_stats_obs.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_stats_obs
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_stats_obs --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_stats_obs --per-case     # 逐用例隔离限时 30s/用例
//   [stress] 用例默认调试档千级（STRESS_SCALE 常量）；全量档 -DSTRESS_SCALE=10 重编。
//
// 测试 harness：DEF-RAHI-1（见 test_device.cpp 文件头登记）使 CreateDevice 全路径
// 装配在 Swapchain 段必败；本叶经 internal 装配钩子直组（RhiDevice 壳 + Null 后端
// + Resource/FrameSync/Upload/Stats 四段——三数据源面；不依赖 Command/Swapchain，
// 本叶用例均不经 Upload_SubmitPoint，不触碰 DEF-RAHI-4 命令池断面）。
// 本叶用例无需事件总线（六叶中仅 Swapchain 消费 RegisterEvent），不设 ResetBus。
//
// 缺陷/覆盖缺口登记（回传 module-implementer）：
//   GAP-1  QueryGpuStats(nullptr) 空指针 DEBUG 断言（stats_obs.cpp:118）：trap 级
//          范畴（触发即 abort），归文件末 trap 独立编译段，默认二进制不编译。
//   GAP-2  ✅ 已闭环（M6-ARB-20261201 方案 A，2026-12-01）：StatsState 内置
//          固定容量分桶表（16 name 桶 + OTHER 溢出合并桶），随 StatsState 块
//          Init 期一次预分配（Tag=RAHI，稳态 0 堆分配），置备路径接入帧聚合桶
//          累计；name 级细分待 VK-3 RecordTimestamp nameHash 供给接缝开通后
//          接入（v1-evolving 注记）。name 级满载/溢出用例待该接缝开通后补。
//   注记-1 上报通道为进程级全局单槽（HookSlot）：跨用例残留由 Stats_Teardown
//          注销收口（stats_obs.cpp:71），本文件「Profiler 上报」用例含注销验证。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "rahi/rahi.hpp"
#include "core/memory.hpp"

using namespace engine::rahi;
namespace core = engine::core;

#include "../src/rahi/rahi_stats_internal.h"

// ---- v1-frozen ABI 布局锚点 ---------------------------------------------------
static_assert(sizeof(UploadTicket) == 8, "UploadTicket 契约：u64 代际票据");
static_assert(kMemoryClassCount == 3, "MemoryClass v1-frozen 三堆分列（MEM-R07 口径）");
static_assert(kStagingBlockBytes == (1ull << 20) && kStagingBlockCount == 16,
              "UPL-2 staging 参数单一定义源（数据源 3 面联检锚点）");

#ifndef STRESS_SCALE
#define STRESS_SCALE 1 // 调试档（千级）；全量档 -DSTRESS_SCALE=10 重编
#endif
inline constexpr u32 kStressRounds = 1000u * static_cast<u32>(STRESS_SCALE);

namespace {

// ---- 测试 harness（叶级直组；装配次序镜像 device.cpp §4.1：Resource → FrameSync
//      → Upload → Stats；withStats=false 构造「Stats 未装配」降级观测面）------------
struct LeafRig {
    RhiDevice* device = nullptr;
    IBackend* backend = nullptr;
    bool resourceUp = false;
    bool frameSyncUp = false;
    bool uploadUp = false;
    bool statsUp = false;

    bool Boot(u32 inFlight = 2, bool withStats = true) {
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
        REQUIRE(Resource_Init(device, ctx) == core::kErrorOk); // 数据源 1：账本/存活句柄
        resourceUp = true;
        REQUIRE(FrameSync_Init(device, ctx) == core::kErrorOk); // Dirty 置备 + 数据源 2
        frameSyncUp = true;
        REQUIRE(Upload_Init(device, ctx) == core::kErrorOk); // 数据源 3：队列深度
        uploadUp = true;
        if (withStats) {
            REQUIRE(Stats_Init(device, ctx) == core::kErrorOk);
            statsUp = true;
        }
        return true;
    }

    void Down() {
        if (device != nullptr) {
            if (statsUp) {
                Stats_Teardown(device); // 上报通道注销 + 双缓冲收口
                statsUp = false;
            }
            if (uploadUp) {
                Upload_Teardown(device); // 未开始批次取消 + staging 归还
                uploadUp = false;
            }
            if (frameSyncUp) {
                FrameSync_Teardown(device);
                frameSyncUp = false;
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

bool AllZero(const GpuStats& s) {
    for (u32 i = 0; i < kMemoryClassCount; ++i) {
        if (s.vramUsedBytes[i] != 0) {
            return false;
        }
    }
    return s.liveHandles == 0 && s.lastFrameGpuMs == 0.0 && s.uploadQueueDepth == 0;
}

BufHandle MakeBuffer(RhiDevice* device, u64 size) {
    BufferDesc desc{};
    desc.size = size;
    auto r = CreateBuffer(device, desc);
    REQUIRE(r.IsOk());
    return r.value;
}

// Profiler 上报观测（GpuStatsReportFn 无 userData 槽 → 进程级收件箱）
struct ReportRec {
    int count = 0;
    GpuStats last{};
};
ReportRec g_reportRec;
void ReportSink(const GpuStats& s) {
    g_reportRec.last = s;
    ++g_reportRec.count;
}

} // namespace

// =============================================================================
// 正常场景：快照读面（含空视图/未装配降级口径）
// =============================================================================

TEST_CASE("stats_obs/边界：Stats 未装配 → QueryGpuStats 保守 0 降级（数据源缺失口径）",
          "[rahi][stats_obs]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2, /*withStats=*/false)); // State 槽空（leafState[Stats] = nullptr）
    const GpuStats s = QueryGpuStats(rig.device); // 不崩溃 + 保守 0（stats_obs.cpp:122-127）
    REQUIRE(AllZero(s));
    rig.Down();
}

TEST_CASE("stats_obs/正常：装配后初始空视图（未置备 = 双缓冲零值基线）", "[rahi][stats_obs]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    REQUIRE_FALSE(FrameSync_GpuStats_Dirty(rig.device)); // 无 FrameEnd → 未置备
    const GpuStats s = QueryGpuStats(rig.device); // Dirty=false → 沿用基线（不触发拉取）
    REQUIRE(AllZero(s));
    rig.Down();
}

TEST_CASE("stats_obs/正常：三数据源聚合一致（账本/存活句柄/timestamp/上传深度）",
          "[rahi][stats_obs]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    const BufHandle buf = MakeBuffer(device, 128); // 账本 128B（DeviceLocal）
    std::vector<core::u8> payload(32, 1);
    UploadDesc desc{};
    desc.dstBuffer = buf;
    desc.srcData = std::span<const core::u8>(payload);
    auto ticket = EnqueueUpload(device, desc); // 队列深度 1（不经 SubmitPoint，深度驻留）
    REQUIRE(ticket.IsOk());

    REQUIRE_FALSE(FrameSync_GpuStats_Dirty(device));
    FrameEnd(device); // FSY-2：置备标记（排空之后）
    REQUIRE(FrameSync_GpuStats_Dirty(device));

    const GpuStats s = QueryGpuStats(device); // 拉取口径置备（STS-1 内联）
    REQUIRE(s.vramUsedBytes[static_cast<u32>(MemoryClass::DeviceLocal)] == 128);
    REQUIRE(s.vramUsedBytes[static_cast<u32>(MemoryClass::UploadHostVisible)] == 0);
    REQUIRE(s.liveHandles == 1);
    REQUIRE(s.lastFrameGpuMs == 0.0); // Timestamps=false → 恒 0（上游一致口径）
    REQUIRE(s.uploadQueueDepth == 1);

    REQUIRE_FALSE(FrameSync_GpuStats_Dirty(device)); // 置备完成即清除（FSY-2 下游确认）
    const GpuStats again = QueryGpuStats(device);
    REQUIRE(again.vramUsedBytes[0] == s.vramUsedBytes[0]); // 读侧沿用快照（无回退撕裂）
    REQUIRE(again.uploadQueueDepth == s.uploadQueueDepth);
    rig.Down(); // Upload_Teardown 取消驻留批次（回调面空）
}

TEST_CASE("stats_obs/正常：帧间计数一致性（FrameEnd → 置备节拍稳定，值域单调不回退）",
          "[rahi][stats_obs]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    const BufHandle buf = MakeBuffer(device, 64);

    for (u32 frame = 0; frame < 6; ++frame) { // 6 帧：置备-拉取-清除节拍逐帧可重复
        FrameEnd(device);
        const GpuStats s = QueryGpuStats(device);
        REQUIRE(s.vramUsedBytes[static_cast<u32>(MemoryClass::DeviceLocal)] == 64);
        REQUIRE(s.liveHandles == 1);
        REQUIRE(s.lastFrameGpuMs == 0.0);
        REQUIRE(s.uploadQueueDepth == 0);
        REQUIRE_FALSE(FrameSync_GpuStats_Dirty(device)); // 每帧拉取后清除
    }
    rig.Down();
}

TEST_CASE("stats_obs/正常：Profiler 上报钩子（单次快照写 + 未登记 no-op + 注销收口）",
          "[rahi][stats_obs]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    const BufHandle buf = MakeBuffer(device, 256);

    g_reportRec = ReportRec{};
    Stats_ProfilerHook_Register(&ReportSink); // 登记后缺席 no-op → 本次起生效
    REQUIRE(g_reportRec.count == 0);          // 登记动作本身零上报

    FrameEnd(device);
    const GpuStats s = QueryGpuStats(device); // 置备节拍内联上报（STS-1）
    REQUIRE(g_reportRec.count == 1);          // 单次触发（上报随置备节拍）
    REQUIRE(g_reportRec.last.vramUsedBytes[static_cast<u32>(MemoryClass::DeviceLocal)] ==
            s.vramUsedBytes[static_cast<u32>(MemoryClass::DeviceLocal)]);
    REQUIRE(g_reportRec.last.liveHandles == s.liveHandles);

    REQUIRE_FALSE(FrameSync_GpuStats_Dirty(device));
    (void)QueryGpuStats(device);
    REQUIRE(g_reportRec.count == 1); // Dirty 已清：无置备即无上报

    Stats_ProfilerHook_Register(nullptr); // 空登记 = no-op（不破坏既有槽）
    rig.Down();                           // Stats_Teardown 注销收口（注记-1）
}

// =============================================================================
// 压力 / 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("stats_obs/[stress]：QueryGpuStats 千级拉取循环（O(1) 无锁快照读 + 置备节拍稳定）",
          "[rahi][stats_obs][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    const BufHandle buf = MakeBuffer(device, 128);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (u32 i = 0; i < kStressRounds; ++i) {
        FrameEnd(device); // 逐帧置备标记 → 拉取 → 清除（节拍千级回归）
        const GpuStats s = QueryGpuStats(device);
        REQUIRE(s.vramUsedBytes[static_cast<u32>(MemoryClass::DeviceLocal)] == 128);
        REQUIRE(s.liveHandles == 1);
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    rig.Down();
}

TEST_CASE("stats_obs/并发：[Any] QueryGpuStats 多调方并发 + CAS 置备防重入无撕裂",
          "[rahi][stats_obs][concurrent]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    const BufHandle stable = MakeBuffer(device, 128); // 常驻账本基线

    std::atomic<bool> stop{false};
    std::atomic<bool> anomaly{false};
    std::atomic<bool> ran{false};
    auto reader = [&] { // [Any] 拉取/读面：撕裂检测（快照值域 ∈ 写侧可达上界）
        while (!stop.load(std::memory_order_relaxed)) {
            const GpuStats s = QueryGpuStats(device); // CAS provisioning 防并发重入
            if (s.vramUsedBytes[static_cast<u32>(MemoryClass::DeviceLocal)] > 192ull ||
                s.liveHandles > 2u || s.uploadQueueDepth != 0 || s.lastFrameGpuMs != 0.0) {
                anomaly.store(true, std::memory_order_relaxed);
            }
            ran.store(true, std::memory_order_relaxed);
        }
    };
    std::thread t1(reader);
    std::thread t2(reader);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    BufferDesc transientDesc{};
    transientDesc.size = 64;
    u32 cycles = 0;
    while (std::chrono::steady_clock::now() < deadline) { // [Render]/[Game] 写侧（截止守卫）
        auto transient = CreateBuffer(device, transientDesc); // 账本波动：128B ↔ 192B
        REQUIRE(transient.IsOk());
        Destroy(device, transient.value);
        FrameEnd(device);
        ++cycles;
    }
    stop.store(true, std::memory_order_relaxed);
    t1.join();
    t2.join();
    REQUIRE(ran.load());
    REQUIRE(cycles > 0);
    REQUIRE_FALSE(anomaly.load());
    Destroy(device, stable);
    REQUIRE(Resource_SafeQueue_Drain(device, std::span<const u32>{}) >= 1); // 排空收口
    rig.Down();
}

// =============================================================================
// DEBUG 断言触发类（独立编译段；默认二进制不编译本段）
// =============================================================================

#if defined(RAHI_TEST_ASSERT_TRAP)

TEST_CASE("trap: QueryGpuStats 空指针断言", "[rahi][stats_obs][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    (void)QueryGpuStats(nullptr); // KASSERT → abort（stats_obs.cpp:118）
    rig.Down();
}

TEST_CASE("trap: Profiler 上报钩子重复登记断言（覆盖拒绝）", "[rahi][stats_obs][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    Stats_ProfilerHook_Register(&ReportSink);
    Stats_ProfilerHook_Register(&ReportSink); // 重复登记 → KASSERT abort（stats_obs.cpp:139）
    rig.Down();
}

#endif // RAHI_TEST_ASSERT_TRAP
