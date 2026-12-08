// =============================================================================
// RAHI-3 帧槽与同步（framesync）叶单元测试（详设
// docs/rahi/framesync_detailed_design.md v1.0 §8 单元测试清单；
// 簇批 rahi 平台 8 叶，叶 framesync）
// 契约锚点：详设 §2 对外 API（FrameBegin/FrameEnd/FlushIdle v1-frozen）/
//           §4.2 每帧主循环（GPU-R01 唯一等待点）/ §5 失败表 / §6 背压口径 /
//           §8 清单；rules/engine_rules.yaml（GPU-R01/THR-R01/FSY-1/FSY-2）
// 被测头（只读禁改）：include/rahi/rahi.hpp（-Iinclude）；internal 消费面
//           （Fence_Get/SemaphorePair/NoOpBridge/GpuStats 拉取面）经相对路径
//           "../src/rahi/rahi_framesync_internal.h"。
//
// 编译（无 SDK 口径；vk stub 叶必须参与链接——device.cpp 引用 VkBackend_Create）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_framesync.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_framesync
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_framesync --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_framesync --per-case     # 逐用例隔离限时 30s/用例
//
// DEBUG 断言触发类用例：文件末尾 #if defined(RAHI_TEST_ASSERT_TRAP) 独立编译段
// （触发即 std::abort()）。验证方式：单独 TU + 本叶专属宏，DEBUG 编译，逐 case
// 名称过滤运行（trap 二进制源文件集同上，加 -DRAHI_TEST_ASSERT_TRAP）：
//   bash tools/run_test.sh ./test_framesync_asserts "trap: <case 名>"
//
// 测试 harness：DEF-RAHI-1（见 test_device.cpp 文件头登记）使 CreateDevice 全路径
// 装配在 Swapchain 段必败；本叶经 internal 装配钩子直组（RhiDevice 壳 + Null 后端 +
// Resource_Init + FrameSync_Init + Command_Init；FrameEnd 排空触发依赖 RAHI-2 状态，
// 帧节拍 Submit 重信号驱动依赖 RAHI-4 CB 面——初版缺失 Command 段导致
// AcquireCmdBuffer 于空状态槽解引用 SIGSEGV，2026-11-30 返修复）。
//
// Null 后端时序语义（NB-1 方案 A）：fence 初始已信号；FrameBegin 复位后须由
// Submit 立即重信号——所有帧循环用例遵循 Begin→Submit(fence)→End 节拍，否则
// FenceWait 触发 Null 结构性断言（该断言路径归 trap 段验证）。
//
// 缺陷/覆盖缺口登记（回传 module-implementer）：
//   DEF-RAHI-4（高，阻断级）Command_Init 于 MemAlloc 裸内存对多态池对象做赋值构造
//          （command.cpp:266 `st->pool[i] = CommandBufferImpl{}`）：多态对象赋值
//          不写入 vptr（仅构造函数写入），池对象虚表指针保持裸内存残留值（新页
//          清零档 = nullptr）→ AcquireCmdBuffer 返回后 cb->Begin()/End() 虚分发
//          解引用垃圾/零 vptr → SIGSEGV（gate 观测 fault 0x10）。契约：rahi_abi.h
//          §2.3「CmdBuffer opaque 接口对象（API-R01）」+ command 详设 §4.1 装配
//          钩子「per-slot 命令池构造」——池对象须以构造语义 placement new 初始化。
//          返修建议：Init 尾段改 `new (st->pool + i) CommandBufferImpl();`。
//          阻断面：本文件帧节拍用例 + test_command/test_upload 全链路用例。
//          本文件经哨兵探测（池对象头 8B vptr 槽只读 + TransferFace_Abort 守恒
//          归还），缺陷在场即 SKIP，返修后自动激活。
//   GAP-1  fence 等待返回 DeviceLost → 隔离帧 + 槽位重建（详设 §5/§8）：Null 后端
//          失败码映射空集，FenceWait 恒成功，无注入点；TW-FSY-1 重建策略在实现中
//          亦无机制落点（frameFailed 唯一置位点不可达），回传（vk 后端批次覆盖 +
//          FSY-4 决议后补）。
//   GAP-2  GPU 背压 >4ms×3 帧告警（详设 §6/FSY-1）：Null 后端 FrameBegin 零等待
//          （方案 A），waitedMs 恒 ~0，告警线不可达；需 NB-1 方案 B 虚拟延迟后端
//          或注入点后补，回传。
//   GAP-3  「in-flight 切换后旧槽引用断言」（详设 §8 边界行）：maxInFlightFrames
//          为装配期定值（DeviceDesc 校验 {2,3}），无运行期切换 API/断言设施，回传。
//   GAP-4  「FrameBegin/End 跨线程调用 DEBUG 断言」（详设 §8 并发行）：实现无
//          [Render] 线程身份校验设施，无法覆盖，回传。
//   注记-1 「FlushIdle 与 FrameBegin 互斥」（详设 §8 并发行）：互斥由线程标注契约
//          保证而非运行期锁；本文件覆盖 FlushIdle 白名单（Owner 线程）正路径，
//          白名单外跨线程反路径归 trap 段。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include "rahi/rahi.hpp"
#include "core/eventbus.hpp" // EventBusInit/Shutdown（internal 面，叶内周期复位用）

#include "../src/rahi/rahi_framesync_internal.h"
#include "../src/rahi/rahi_command_internal.h" // 帧节拍 Submit 驱动面（RAHI-4 CB 池）

using namespace engine::rahi;
namespace core = engine::core;

namespace {

// ---- v1-frozen ABI 布局锚点 ---------------------------------------------------
static_assert(sizeof(GpuFenceRef) == 8 && sizeof(GpuSemaphoreRef) == 8,
              "fence/semaphore opaque 数值引用 u64（fence/sem 不出 RAHI 边界）");
static_assert(alignof(FrameBeginResult) >= 4, "FrameBeginResult v1-evolving 字段面可对齐");
static_assert(kUploadMaxChunkBytes == (16ull << 20), "GPU-R05：单块 ≤16MB（ABI 锚点联检）");

// ---- 测试 harness（叶级直组；背景见文件头）------------------------------------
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
    bool frameSyncUp = false;
    bool commandUp = false;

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
        REQUIRE(Resource_Init(device, ctx) == core::kErrorOk); // FrameEnd→Drain 依赖
        resourceUp = true;
        REQUIRE(FrameSync_Init(device, ctx) == core::kErrorOk);
        frameSyncUp = true;
        REQUIRE(Command_Init(device, ctx) == core::kErrorOk); // 帧节拍 Submit 驱动（RAHI-4 CB 池）
        commandUp = true;
        return true;
    }

    void Down() {
        if (device != nullptr) {
            if (commandUp) {
                Command_Teardown(device); // 装配逆序：Command → FrameSync → Resource
                commandUp = false;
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

// DEF-RAHI-4 哨兵（见文件头登记）：Transfer 列取一枚池对象，只读其头 8B（vptr 槽），
// 随即经 TransferFace_Abort 归还（零虚函数触碰、池账本守恒，Teardown 不残留 inUse）。
// DEF-RAHI-4 在场（MemAlloc 新页清零档）vptr == nullptr；placement new 返修后非零放行。
bool CommandPoolSane(RhiDevice* device) {
    CmdBuffer* sentinel = Command_TransferFace_Acquire(device, 0);
    REQUIRE(sentinel != nullptr); // AcquireCmdBuffer 空返回具名失败（禁裸解引用）
    const void* vptr = *reinterpret_cast<void* const*>(sentinel);
    INFO("DEF-RAHI-4 诊断：命令池哨兵槽位=0/Transfer 列，池对象头 vptr="
         << vptr << (vptr == nullptr ? "（nullptr = 裸内存未构造，缺陷在场）"
                                     : "（非零 = 池对象已构造，放行）"));
    Command_TransferFace_Abort(device, sentinel); // 池守恒归还
    return vptr != nullptr;
}

// 单帧节拍：FrameBegin(slot) → 空 Graphics CB → Submit（帧槽自有 fence 重信号）→
// FrameEnd。Null 后端 NB-1 方案 A 下全程零阻塞。
void RunFrameCycle(RhiDevice* device, u32 slot) {
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const FrameBeginResult fb = FrameBegin(device, slot);
    REQUIRE(fb.error == core::kErrorOk);
    REQUIRE_FALSE(fb.frameFailed);
    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, slot);
    REQUIRE(cb != nullptr);
    cb->Begin();
    cb->End();
    const GpuFenceRef fence = FrameSync_Fence_Get(device, slot);
    REQUIRE(fence.IsValid());
    auto submitted = Submit(device, cb, std::span<const GpuSemaphoreRef>{},
                            std::span<const GpuSemaphoreRef>{}, fence);
    REQUIRE(submitted.IsOk());
    FrameEnd(device);
}

} // namespace

// =============================================================================
// 正常场景
// =============================================================================

TEST_CASE("framesync/正常：初始 fence 已信号 → FrameBegin 零等待通过（GPU-R01/NB-1）", "[rahi][framesync]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;

    const auto t0 = std::chrono::steady_clock::now();
    const FrameBeginResult fb = FrameBegin(device, 0);
    const auto waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - t0)
                              .count();

    REQUIRE(fb.error == core::kErrorOk);
    REQUIRE_FALSE(fb.frameFailed);
    REQUIRE(fb.gpuBackpressureMs < 1.0f);     // 零阻塞退化：无真实等待
    REQUIRE(waitedMs < 100);                  // 截止守卫：装配后首帧应即时
    REQUIRE(device->frameCounter.load() == 1); // 帧计数推进
    REQUIRE(device->currentFrameSlot == 0);    // 当前槽位登记（RAHI-2 记账消费）
    rig.Down();
}

TEST_CASE("framesync/正常：2/3 槽双配置全帧循环（Begin→Submit 重信号→End）", "[rahi][framesync]") {
    for (u32 inFlight : {2u, 3u}) {
        LeafRig rig;
        REQUIRE(rig.Boot(inFlight));
        RhiDevice* device = rig.device;

        for (u32 round = 0; round < 6; ++round) { // ≥3 轮覆盖槽位环绕复用
            for (u32 slot = 0; slot < inFlight; ++slot) {
                RunFrameCycle(device, slot);
            }
        }
        REQUIRE(device->frameCounter.load() == 6 * inFlight);
        rig.Down();
    }
}

TEST_CASE("framesync/边界：slot=0 与 slot=max-1 均可达（槽位环两端）", "[rahi][framesync]") {
    LeafRig rig;
    REQUIRE(rig.Boot(3));
    RhiDevice* device = rig.device;

    RunFrameCycle(device, 0); // 下界
    REQUIRE(device->currentFrameSlot == 0);
    RunFrameCycle(device, 2); // 上界 max-1
    REQUIRE(device->currentFrameSlot == 2);
    RunFrameCycle(device, 1); // 环绕中点
    REQUIRE(device->currentFrameSlot == 1);
    rig.Down();
}

TEST_CASE("framesync/正常：semaphore 对供给配平 + Shared 退化 NoOpBridge（§5.4）", "[rahi][framesync]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;

    for (u32 slot = 0; slot < 2; ++slot) {
        const SemaphorePair pairA = FrameSync_SemaphorePair_Acquire(device, slot);
        REQUIRE(pairA.imageAvailable.IsValid());
        REQUIRE(pairA.renderFinished.IsValid());
        REQUIRE(pairA.imageAvailable.id != pairA.renderFinished.id); // 对内互异
        const SemaphorePair pairB = FrameSync_SemaphorePair_Acquire(device, slot);
        REQUIRE(pairB.imageAvailable.id == pairA.imageAvailable.id); // per-slot 稳定
        REQUIRE(pairB.renderFinished.id == pairA.renderFinished.id);
    }
    const SemaphorePair s0 = FrameSync_SemaphorePair_Acquire(device, 0);
    const SemaphorePair s1 = FrameSync_SemaphorePair_Acquire(device, 1);
    REQUIRE(s0.imageAvailable.id != s1.imageAvailable.id); // 跨槽互异

    REQUIRE(FrameSync_Semaphore_NoOpBridge(device)); // Null QueueMap=Shared → 跨族 sem no-op 化
    rig.Down();
}

TEST_CASE("framesync/正常：FlushIdle 白名单（Owner 线程）两态均 kErrorOk（THR-R09）", "[rahi][framesync]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;

    // 态①：装配后（fence 初始已信号）——全量等待即时通过
    REQUIRE(FlushIdle(device) == core::kErrorOk);

    // 态②：一轮全槽位提交循环后（全部 fence 由 Submit 重信号）
    RunFrameCycle(device, 0);
    RunFrameCycle(device, 1);
    REQUIRE(FlushIdle(device) == core::kErrorOk); // 成功证明：已提交 GPU 工作全部完成

    REQUIRE_NOTHROW(FlushIdle(nullptr)); // 空设备 → kErrorRhiInvalidHandle（无断言路径）
    rig.Down();
}

TEST_CASE("framesync/正常：GpuStats_Dirty 置备生命周期（FrameEnd 置备 / Clear 清除）", "[rahi][framesync]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;

    REQUIRE_FALSE(FrameSync_GpuStats_Dirty(device)); // 装配后未置备
    RunFrameCycle(device, 0);
    REQUIRE(FrameSync_GpuStats_Dirty(device));       // FrameEnd 置备（RAHI-7 拉取口径）
    FrameSync_ClearDirty(device);
    REQUIRE_FALSE(FrameSync_GpuStats_Dirty(device)); // RAHI-7 拉取后清除
    rig.Down();
}

TEST_CASE("framesync/正常：FSY-2 顺序契约证据（先排空后置备）+ timestamp 能力缺失恒 0",
          "[rahi][framesync]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;

    // 造一笔待排空项（frameSlot=0）
    BufferDesc desc{};
    desc.size = 256;
    auto buf = CreateBuffer(device, desc);
    REQUIRE(buf.IsOk());
    Destroy(device, buf.value);

    REQUIRE_FALSE(FrameSync_GpuStats_Dirty(device));
    RunFrameCycle(device, 0); // FrameBegin(0) → Submit 重信号 slot0 fence → FrameEnd

    // 顺序证据：FrameEnd 返回时排空已发生（账本归零）且 Dirty 已置备（排空之后置备）
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 0);
    REQUIRE(FrameSync_GpuStats_Dirty(device));
    REQUIRE(FrameSync_Timestamp_Frame_Get(device) == 0.0); // Timestamps=false → 恒 0（CMD-4 上游一致）

    FrameSync_ClearDirty(device);
    RunFrameCycle(device, 1);
    REQUIRE(FrameSync_Timestamp_Frame_Get(device) == 0.0); // 能力缺失路径稳定
    rig.Down();
}

// =============================================================================
// 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("framesync/并发：Dirty/Timestamp [Any] 读面与 [Render] 帧循环并发安全",
          "[rahi][framesync][concurrent]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;

    std::atomic<bool> stop{false};
    std::atomic<bool> ran{false};
    auto watcher = [&] { // [Any] 观测线程（RAHI-7 拉取面镜像）
        while (!stop.load(std::memory_order_relaxed)) {
            (void)FrameSync_GpuStats_Dirty(device);
            (void)FrameSync_Timestamp_Frame_Get(device);
            ran.store(true, std::memory_order_relaxed);
        }
    };
    std::thread t(watcher);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < deadline) { // [Render] 帧节拍（截止时间守卫）
        RunFrameCycle(device, device->frameCounter.load() % 2);
    }
    stop.store(true, std::memory_order_relaxed);
    t.join();
    REQUIRE(ran.load());
    rig.Down();
}

// =============================================================================
// DEBUG 断言触发类（独立编译段；默认二进制不编译本段）
// =============================================================================

#if defined(RAHI_TEST_ASSERT_TRAP)

TEST_CASE("trap: FrameBegin slot 越界断言（DEBUG；RELEASE 钳制 0 + 告警）", "[rahi][framesync][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    (void)FrameBegin(rig.device, 2); // slotCount=2 → KASSERT abort
    rig.Down();
}

TEST_CASE("trap: Fence_Get slot 越界断言", "[rahi][framesync][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    (void)FrameSync_Fence_Get(rig.device, 5); // KASSERT abort
    rig.Down();
}

TEST_CASE("trap: FlushIdle 白名单外（非 [Game] Owner 线程）断言", "[rahi][framesync][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    std::thread t([&] { FlushIdle(rig.device); }); // 非 Owner 线程 → KASSERT abort
    t.join();
    rig.Down();
}

#endif // RAHI_TEST_ASSERT_TRAP
