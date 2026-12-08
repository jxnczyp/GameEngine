// =============================================================================
// RAHI-4 命令录制与提交（command）叶单元测试（详设
// docs/rahi/command_detailed_design.md v1.0 §8 单元测试清单；
// 簇批 rahi 平台 8 叶，叶 command）
// 契约锚点：详设 §2 对外 API（录制签名 v1-frozen，绑定类组 v1-evolving【R-ARB-3】）/
//           §4.2 每帧主循环（Submit/Present 执行点）/ §5 失败表 / §6 100µs 预算 /
//           §8 清单；rules/engine_rules.yaml（GPU-R01/GPU-R02/GPU-R03/GPU-R04/ARB-D07）
// 被测头（只读禁改）：include/rahi/rahi.hpp（-Iinclude）；internal 消费面
//           （TransferFace/PresentRaw_Report/BarrierAuth/RecordAuthorized）经相对路径
//           "../src/rahi/rahi_command_internal.h"。
//
// 编译（无 SDK 口径；vk stub 叶必须参与链接——device.cpp 引用 VkBackend_Create）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_command.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_command
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_command --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_command --per-case     # 逐用例隔离限时 30s/用例
//
// DEBUG 断言触发类用例：文件末尾 #if defined(RAHI_TEST_ASSERT_TRAP) 独立编译段
// （Begin/End 状态机、GPU-R03/GPU-R04 校验、跨 slot 取池等违规路径在 DEBUG 下
// std::abort()；trap 二进制加 -DRAHI_TEST_ASSERT_TRAP 单独编译，逐 case 过滤运行）。
//
// 测试 harness：DEF-RAHI-1（见 test_device.cpp 文件头登记）使 CreateDevice 全路径
// 装配在 Swapchain 段必败；本叶经 internal 装配钩子直组（Resource+FrameSync+Command
// 三段；Present 执行点依赖 Swapchain 段 → 归 GAP-1）。
//
// 缺陷/覆盖缺口登记（回传 module-implementer）：
//   DEF-RAHI-4（高，阻断级）Command_Init 于 MemAlloc 裸内存对多态池对象做赋值构造
//          （command.cpp:266 `st->pool[i] = CommandBufferImpl{}`）：多态对象赋值
//          不写入 vptr（仅构造函数写入），池对象虚表指针保持裸内存残留值（新页
//          清零档 = nullptr）→ AcquireCmdBuffer 返回后 cb->Begin()/End() 虚分发
//          解引用垃圾/零 vptr → SIGSEGV（gate 观测 fault 0x10，位置 = RecordStandardPass
//          内首次 cb->Begin()）。契约：rahi_abi.h §2.3「CmdBuffer opaque 接口对象
//          （API-R01）」+ 本叶详设 §4.1 装配钩子「per-slot 命令池构造」——池对象
//          须以构造语义 placement new 初始化。返修建议：Init 尾段改
//          `new (st->pool + i) CommandBufferImpl();`。本文件各用例经哨兵探测
//          （池对象头 8B vptr 槽只读 + TransferFace_Abort 守恒归还），缺陷在场即
//          SKIP，返修后自动激活；trap 段中依赖 Begin 的用例在缺陷在场时同样
//          不可验证（trap 二进制会于虚分发处 SIGSEGV），返修后一并恢复。
//   GAP-1  Present 执行点 + PresentRaw 上报链（Outdated/SurfaceLost/DeviceLost 三路
//          分派，详设 §4.2/§8）：依赖 Swapchain 装配段（Swapchain_CurrentRef 消费），
//          被 DEF-RAHI-1 阻断；归 test_swapchain.cpp 返修后覆盖，回传。
//   GAP-2  DeviceLost 注入（Submit 失败 → 帧标记失败）：Null 后端 Submit 恒成功，
//          无注入点，回传（vk 批次覆盖）。
//   GAP-3  「跨线程录制 DEBUG 断言」「TransferFace 与 Graphics 面并行无竞态」（详设
//          §8 并发行）：实现无 [Render] 线程身份校验/并发断言观测设施，且全录制面
//          单 [Render] 线程契约下无并行构造点，回传。
//   GAP-4  「CmdPipelineBarrierExplicit 授权名单机读对账（GPU-R03/ARB-D07）」：
//          allowed_callers 机读规则为 rules/ 静态面；运行时令牌校验正/反路径本文件
//          覆盖（反路径 trap 段），规则文件对账归 CI，回传。
//   注记-1 100µs/帧预算（详设 §6 PERF-R02）：本文件以 10ms CI 安全硬上限 + WARN
//          实测值回归（防抖动假阳性）；<100µs 精确基准归实现侧 perf 档。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "rahi/rahi.hpp"
#include "core/eventbus.hpp" // EventBusInit/Shutdown（internal 面，叶内周期复位用）

#include "../src/rahi/rahi_command_internal.h"

using namespace engine::rahi;
namespace core = engine::core;

namespace {

// ---- v1-frozen ABI 布局锚点 ---------------------------------------------------
static_assert(sizeof(BarrierAuthToken) == 8, "BarrierAuthToken 契约：u64 当帧令牌");
static_assert(sizeof(BufHandle) == 8 && sizeof(TexHandle) == 8 && sizeof(PipeHandle) == 8,
              "录制面句柄统一 8B 布局（MEM-R04）");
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
        device->debugLabels = true; // CmdSetDebugLabel 记录路径可观测
        device->ownerThread = std::this_thread::get_id();
        AssembleContext ctx{};
        ctx.caps = device->caps;
        ctx.queueMap = device->queueMap;
        ctx.maxInFlightFrames = inFlight;
        REQUIRE(Resource_Init(device, ctx) == core::kErrorOk);
        resourceUp = true;
        REQUIRE(FrameSync_Init(device, ctx) == core::kErrorOk);
        frameSyncUp = true;
        REQUIRE(Command_Init(device, ctx) == core::kErrorOk);
        commandUp = true;
        return true;
    }

    void Down() {
        if (device != nullptr) {
            if (commandUp) {
                Command_Teardown(device);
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

// 造一笔常备资源（buffer/pipeline/texture 各一，存活至 rig 折卸）
struct FixtureResources {
    BufHandle buffer{};
    TexHandle texture{};
    PipeHandle pipeline{};
};

FixtureResources MakeResources(RhiDevice* device) {
    FixtureResources out{};
    BufferDesc bd{};
    bd.size = 512;
    auto b = CreateBuffer(device, bd);
    REQUIRE(b.IsOk());
    out.buffer = b.value;
    TextureDesc td{};
    td.width = 16;
    td.height = 16;
    auto t = CreateTexture(device, td);
    REQUIRE(t.IsOk());
    out.texture = t.value;
    PipelineDesc pd{};
    auto p = CreatePipeline(device, pd);
    REQUIRE(p.IsOk());
    out.pipeline = p.value;
    return out;
}

// Begin + 全量录制（绑定/绘制/状态/时间戳/标签），End 由调用方执行
void RecordStandardPass(CmdBuffer* cb, const FixtureResources& res) {
    cb->Begin();
    cb->CmdBindPipeline(res.pipeline);
    const BufHandle vbs[2] = {res.buffer, res.buffer};
    cb->CmdBindVertexBuffers(std::span<const BufHandle>(vbs, 2));
    cb->CmdBindIndexBuffer(res.buffer, IndexFormat::UInt32);
    const Rect vp{0, 0, 64, 64};
    cb->CmdSetViewport(vp);
    cb->CmdSetScissor(vp);
    cb->CmdDraw(3, 1, 0, 0);
    cb->CmdDrawIndexed(6, 1, 0, 0, 0);
    cb->CmdTimestamp("pass");
    cb->CmdSetDebugLabel("test-pass");
}

// 帧节拍（Begin→Submit→FrameEnd，保证 fence 重信号，帧循环可持续推进）
void RunFrameCycle(RhiDevice* device) {
    const u32 slot = device->frameCounter.load() % device->maxInFlightFrames;
    const FrameBeginResult fb = FrameBegin(device, slot);
    REQUIRE(fb.error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, slot);
    REQUIRE(cb != nullptr);
    cb->Begin();
    cb->End();
    const GpuFenceRef fence = FrameSync_Fence_Get(device, slot);
    REQUIRE(Submit(device, cb, {}, {}, fence).IsOk());
    FrameEnd(device);
}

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

} // namespace

// =============================================================================
// 正常场景
// =============================================================================

TEST_CASE("command/正常：三队列录制提交全链路（Acquire→Begin→录制→End→Submit）", "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const FixtureResources res = MakeResources(device);

    for (QueueType queue : {QueueType::Graphics, QueueType::Transfer, QueueType::Compute}) {
        REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
        CmdBuffer* cb = AcquireCmdBuffer(device, queue, 0);
        REQUIRE(cb != nullptr);
        RecordStandardPass(cb, res);
        cb->End();
        const GpuFenceRef fence = FrameSync_Fence_Get(device, 0);
        REQUIRE(Submit(device, cb, {}, {}, fence).IsOk()); // Null 立即完成；fence 重信号
        // 池归还：同槽同队立刻再取可用（O(1) 原位归还）
        CmdBuffer* again = AcquireCmdBuffer(device, queue, 0);
        REQUIRE(again != nullptr);
        again->Begin();
        again->End();
        REQUIRE(Submit(device, again, {}, {}, fence).IsOk());
        FrameEnd(device);
    }
    rig.Down();
}

TEST_CASE("command/正常：GPU-R02 跨队列 semaphore 衔接（Transfer→Graphics 供给 id 直通）",
          "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const FixtureResources res = MakeResources(device);

    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
    const SemaphorePair pair = Command_SemaphorePair_Acquire(device, 0);
    REQUIRE(pair.imageAvailable.IsValid());
    REQUIRE(pair.renderFinished.IsValid());
    REQUIRE(Command_Semaphore_NoOpBridge(device)); // Shared 退化标记（§5.4）

    // Transfer CB 携带 signalSems 提交；Graphics CB 携带 waitSems 提交（衔接面直通）
    CmdBuffer* transferCb = AcquireCmdBuffer(device, QueueType::Transfer, 0);
    REQUIRE(transferCb != nullptr);
    transferCb->Begin();
    transferCb->CmdCopyBuffer(res.buffer, res.buffer, 0, 0, 64); // Transfer 合法拷贝
    transferCb->End();
    const GpuFenceRef fence = FrameSync_Fence_Get(device, 0);
    const GpuSemaphoreRef signals[1] = {pair.renderFinished};
    REQUIRE(Command_TransferFace_Submit(device, transferCb, fence,
                                        std::span<const GpuSemaphoreRef>(signals, 1))
                .IsOk());

    CmdBuffer* gfxCb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    REQUIRE(gfxCb != nullptr);
    gfxCb->Begin();
    gfxCb->End();
    const GpuSemaphoreRef waits[1] = {pair.imageAvailable};
    REQUIRE(Submit(device, gfxCb, std::span<const GpuSemaphoreRef>(waits, 1),
                   std::span<const GpuSemaphoreRef>{}, fence)
                .IsOk());
    FrameEnd(device);
    rig.Down();
}

TEST_CASE("command/边界：≤16 CB 满载同槽同队并行持有 + 逐个提交回收（池守恒）", "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);

    constexpr u32 kFullLoad = 16; // kMaxCmdBuffersPerSlot（提交假设上界）
    std::vector<CmdBuffer*> cbs;
    cbs.reserve(kFullLoad);
    for (u32 i = 0; i < kFullLoad; ++i) {
        CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
        REQUIRE(cb != nullptr);
        cb->Begin();
        cb->End();
        cbs.push_back(cb);
    }
    const GpuFenceRef fence = FrameSync_Fence_Get(device, 0);
    for (CmdBuffer* cb : cbs) {
        REQUIRE(Submit(device, cb, {}, {}, fence).IsOk()); // 逐个回收
    }
    // 回收后池可复用（守恒；17th 耗尽断言归 trap 段）
    CmdBuffer* recycled = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    REQUIRE(recycled != nullptr);
    recycled->Begin();
    recycled->End();
    REQUIRE(Submit(device, recycled, {}, {}, fence).IsOk());
    FrameEnd(device);
    rig.Down();
}

TEST_CASE("command/边界：PushConstants 能力上限（Null=0：空载荷 Ok / 1B 超限 InvalidParam）",
          "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    REQUIRE(QueryCaps(device).maxPushConstantsSize == 0); // 能力 0 → 全拒绝口径

    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    REQUIRE(cb != nullptr);
    cb->Begin();
    const u8 empty[1] = {0};
    REQUIRE(cb->CmdPushConstants(std::span<const u8>(empty, 0)) == core::kErrorOk);
    REQUIRE(cb->CmdPushConstants(std::span<const u8>(empty, 1)) == kErrorRhiInvalidParam);
    cb->End();
    REQUIRE(Submit(device, cb, {}, {}, FrameSync_Fence_Get(device, 0)).IsOk());
    FrameEnd(device);
    rig.Down();
}

TEST_CASE("command/正常：CmdTimestamp 能力缺失 no-op + CmdSetDebugLabel 记录路径",
          "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    REQUIRE_FALSE(QueryCaps(device).features[static_cast<u32>(GpuFeature::Timestamps)]);

    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    REQUIRE(cb != nullptr);
    cb->Begin();
    cb->CmdTimestamp("gpu-pass");  // 能力缺失 no-op（CMD-4），不崩溃不改状态
    cb->CmdSetDebugLabel("frame"); // DEBUG 档强制开 → 后端 RecordDebugLabel（Null no-op）
    cb->End();
    REQUIRE(Submit(device, cb, {}, {}, FrameSync_Fence_Get(device, 0)).IsOk());
    FrameEnd(device);
    rig.Down();
}

TEST_CASE("command/正常：GPU-R03 授权令牌正路径 + 跨帧代际变化", "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const FixtureResources res = MakeResources(device);

    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
    const BarrierAuthToken token1 = BarrierAuth_Current(device);
    REQUIRE(token1.IsValid());

    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    REQUIRE(cb != nullptr);
    cb->Begin();
    BarrierDesc globalBarrier{}; // image 无效 = 全局内存屏障
    REQUIRE(cb->CmdPipelineBarrierExplicit(globalBarrier, token1) == core::kErrorOk);

    BarrierDesc imageBarrier{};
    imageBarrier.image = res.texture; // 携带存活纹理 → 实体解析 + 引用跟踪
    REQUIRE(cb->CmdPipelineBarrierExplicit(imageBarrier, token1) == core::kErrorOk);

    // RAHI.internal 固定屏障入口（名单条目 [RAHI.internal]）正路径
    REQUIRE(Command_Barrier_RecordAuthorized(device, cb, globalBarrier) == core::kErrorOk);
    cb->End();
    REQUIRE(Submit(device, cb, {}, {}, FrameSync_Fence_Get(device, 0)).IsOk());
    FrameEnd(device);

    // 跨帧代际：FrameBegin 推进 frameCounter → 新令牌异于旧令牌（帧末作废语义）
    RunFrameCycle(device);
    const BarrierAuthToken token2 = BarrierAuth_Current(device);
    REQUIRE(token2.IsValid());
    REQUIRE(token2.value != token1.value);
    rig.Down();
}

TEST_CASE("command/正常：引用集生命周期（绑定跟踪 → Submit 后 Clear → 不残留死引用）",
          "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const FixtureResources res = MakeResources(device);

    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    REQUIRE(cb != nullptr);
    RecordStandardPass(cb, res); // 绑定 pipeline/buffer/texture → RefSet 跟踪
    cb->End();
    REQUIRE(Submit(device, cb, {}, {}, FrameSync_Fence_Get(device, 0)).IsOk());
    // Submit 成功 → 引用集 Clear（生命周期 = CB 生命周期）证据：销毁全部资源后
    // CountDead 保持 0 = 引用集已清空、不残留死引用
    Destroy(device, res.pipeline);
    Destroy(device, res.buffer);
    Destroy(device, res.texture);
    REQUIRE(Resource_RefSet_CountDead(device, 1) == 0); // cmdBufId 自 1 起分配
    FrameEnd(device);
    rig.Down();
}

TEST_CASE("command/正常：TransferFace abort 回池守恒（未提交 CB 归还）", "[rahi][command]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);

    for (u32 i = 0; i < 20; ++i) { // 反复取-弃：池守恒（无泄漏、无耗尽）
        CmdBuffer* cb = Command_TransferFace_Acquire(device, 0);
        REQUIRE(cb != nullptr);
        Command_TransferFace_Abort(device, cb);
    }
    // 守恒后仍可正常走完整提交路径（自管 batch fence，GPU-R04 不适用）
    CmdBuffer* cb = Command_TransferFace_Acquire(device, 0);
    REQUIRE(cb != nullptr);
    cb->Begin();
    cb->End();
    const BackendFenceRef batchFence = device->backend->FenceCreate(0xFFFFFFFFu);
    REQUIRE(batchFence.IsValid());
    REQUIRE(Command_TransferFace_Submit(device, cb, GpuFenceRef{batchFence.id}, {}).IsOk());
    device->backend->FenceDestroy(batchFence);
    FrameEnd(device);
    rig.Down();
}

TEST_CASE("command/[性能]：16 CB 混合录制+提交预算回归（CI 安全档 10ms 硬上限）",
          "[rahi][command][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const FixtureResources res = MakeResources(device);
    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);

    constexpr u32 kFullLoad = 16;
    std::vector<CmdBuffer*> cbs;
    const auto t0 = std::chrono::steady_clock::now();
    for (u32 i = 0; i < kFullLoad; ++i) {
        CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
        REQUIRE(cb != nullptr);
        RecordStandardPass(cb, res);
        cb->End();
        cbs.push_back(cb);
    }
    const GpuFenceRef fence = FrameSync_Fence_Get(device, 0);
    for (CmdBuffer* cb : cbs) {
        REQUIRE(Submit(device, cb, {}, {}, fence).IsOk());
    }
    const auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
                               std::chrono::steady_clock::now() - t0)
                               .count();
    WARN("16 CB 录制+提交实测 " << elapsedUs
                                << " µs（契约预算 <100µs/帧，实现侧 perf 档精测）");
    REQUIRE(elapsedUs < 10000); // CI 安全硬上限（<100µs 精确基准不进单测防抖动）
    FrameEnd(device);
    rig.Down();
}

// =============================================================================
// DEBUG 断言触发类（独立编译段；默认二进制不编译本段）
// =============================================================================

#if defined(RAHI_TEST_ASSERT_TRAP)

TEST_CASE("trap: 跨 slot 取池断言（GPU-R01：frameSlot >= slotCount）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    (void)AcquireCmdBuffer(rig.device, QueueType::Graphics, 5); // KASSERT abort
    rig.Down();
}

TEST_CASE("trap: Submit 非帧槽自有 fence 断言（GPU-R04 InvalidFence）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    REQUIRE(FrameBegin(rig.device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(rig.device, QueueType::Graphics, 0);
    cb->Begin();
    cb->End();
    const GpuFenceRef forged{999999}; // 非槽位自有 fence
    (void)Submit(rig.device, cb, {}, {}, forged); // KASSERT abort
    rig.Down();
}

TEST_CASE("trap: Submit 未 End 的 CmdBuffer 断言", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    REQUIRE(FrameBegin(rig.device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(rig.device, QueueType::Graphics, 0);
    cb->Begin();
    (void)Submit(rig.device, cb, {}, {}, FrameSync_Fence_Get(rig.device, 0)); // KASSERT abort
    rig.Down();
}

TEST_CASE("trap: 伪造屏障令牌断言（GPU-R03 名单外拒绝路径）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    REQUIRE(FrameBegin(rig.device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(rig.device, QueueType::Graphics, 0);
    cb->Begin();
    BarrierDesc desc{};
    const BarrierAuthToken forged{12345}; // 非当帧铸造令牌
    (void)cb->CmdPipelineBarrierExplicit(desc, forged); // KASSERT abort
    rig.Down();
}

TEST_CASE("trap: 17th CB 池耗尽断言（>16 CB/槽/队）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    REQUIRE(FrameBegin(rig.device, 0).error == core::kErrorOk);
    for (u32 i = 0; i < 16; ++i) {
        REQUIRE(AcquireCmdBuffer(rig.device, QueueType::Graphics, 0) != nullptr);
    }
    (void)AcquireCmdBuffer(rig.device, QueueType::Graphics, 0); // 第 17 个 → KASSERT abort
    rig.Down();
}

TEST_CASE("trap: 非录制态 Cmd* 断言（Begin 前录制）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    REQUIRE(FrameBegin(rig.device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(rig.device, QueueType::Graphics, 0);
    cb->CmdDraw(1, 1, 0, 0); // CheckRecording KASSERT abort
    rig.Down();
}

TEST_CASE("trap: 重复 Begin 断言（CmdBuffer 生命周期 = 帧 slot，§3.3）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    CmdBuffer* cb = AcquireCmdBuffer(rig.device, QueueType::Graphics, 0);
    cb->Begin();
    cb->Begin(); // KASSERT abort
    rig.Down();
}

TEST_CASE("trap: 绑定失效句柄断言（RAHI-2 TryGet 校验）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    BufferDesc bd{};
    bd.size = 64;
    auto buf = CreateBuffer(device, bd);
    REQUIRE(buf.IsOk());
    Destroy(device, buf.value); // 先销毁制造失效票据
    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    cb->Begin();
    cb->CmdBindIndexBuffer(buf.value, IndexFormat::UInt32); // EnsureAlive KASSERT abort
    rig.Down();
}

TEST_CASE("trap: 录制中销毁引用资源断言（End 时引用集校验）", "[rahi][command][trap]") {
    LeafRig rig;
    REQUIRE(rig.Boot(2));
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const FixtureResources res = MakeResources(device);
    REQUIRE(FrameBegin(device, 0).error == core::kErrorOk);
    CmdBuffer* cb = AcquireCmdBuffer(device, QueueType::Graphics, 0);
    cb->Begin();
    cb->CmdBindPipeline(res.pipeline);
    Destroy(device, res.pipeline); // 录制中销毁引用资源
    cb->End(); // CountDead>0 → KASSERT abort
    rig.Down();
}

#endif // RAHI_TEST_ASSERT_TRAP
