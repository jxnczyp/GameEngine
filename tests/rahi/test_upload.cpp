// =============================================================================
// RAHI-5 上传队列（upload）叶单元测试（详设 docs/rahi/upload_detailed_design.md
// v1.0 §8 单元测试清单；簇批 rahi 平台 8 叶，叶 upload）
// 契约锚点：详设 §2 对外 API（EnqueueUpload/CancelUpload/回调契约 v1-frozen）/
//           §3 数据模型（代际票据/staging 失权）/ §4.2 上传并行流 / §5 失败表 /
//           §8 清单；rules/engine_rules.yaml（GPU-R02/GPU-R05/R-ARB-5/R-ARB-6/UPL-3）
// 被测头（只读禁改）：include/rahi/rahi.hpp（-Iinclude）；internal 消费面
//           （Upload_SubmitPoint/Upload_QueueDepth）经相对路径
//           "../src/rahi/rahi_upload_internal.h"。
//
// 编译（无 SDK 口径；vk stub 叶必须参与链接——device.cpp 引用 VkBackend_Create）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_upload.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_upload
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_upload --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_upload --per-case     # 逐用例隔离限时 30s/用例
//   [stress] 用例默认调试档；全量档加 -DSTRESS_FULL 重编。
//
// 测试 harness：DEF-RAHI-1（见 test_device.cpp 文件头登记）使 CreateDevice 全路径
// 装配在 Swapchain 段必败；本叶经 internal 装配钩子直组（Resource+FrameSync+Command
// +Upload 四段；TransferFace/GPU-R02 衔接依赖 RAHI-4 面）。
//
// 缺陷/覆盖缺口登记（回传 module-implementer）：
//   DEF-RAHI-4（高，阻断级）Command_Init 于 MemAlloc 裸内存对多态池对象做赋值构造
//          （command.cpp:266 `st->pool[i] = CommandBufferImpl{}`）：池对象 vptr 未
//          初始化 → Upload_SubmitPoint 内 TransferFace Acquire 的 cb->Begin()/End()
//          虚分发解引用垃圾/零 vptr → SIGSEGV（upload.cpp:339/365 经 RAHI-4 面）。
//          契约与返修建议见 test_command.cpp 文件头登记（同一缺陷，登记不重复立案，
//          本文件为受阻断面）。本文件各用例经哨兵探测（TransferFace_Abort 守恒
//          归还），缺陷在场即 SKIP，返修后自动激活。
//   DEF-RAHI-3（中）Null 后端 fence 槽预算 64 < 上传批次上界 128：kMaxPendingBatches
//          =128（upload.cpp:27）× 每 batch 一枚自管 fence（upload.cpp:368），而 Null
//          kFenceSlots=64（null_backend.cpp:235）——单次 Upload_SubmitPoint 处理 >64
//          个排队批次时第 65 次 FenceCreate 触发 Null 槽耗尽 DEBUG 断言中止（真实
//          后端亦暴露 RAHI-5 排队批量的 fence 常驻假设：两段循环使 create 全部先于
//          destroy）。本文件不构造该路径（DEBUG 必 abort）；返修建议：SubmitPoint
//          内逐批 create/submit/轮询/destroy fence，或 kFenceSlots ≥ 批量上界。回传。
//   GAP-1  「已开始批次取消 → false」（UPL-3 录制段起点为界）：NB-1 方案 A 下批次
//          在单次 SubmitPoint 内完成 Queued→InFlight→回收全迁移，外部无法观测
//          Recording/InFlight 中间态窗口，无法构造，回传（NB-1 方案 B 落地后补）。
//   GAP-2  执行失败回调归因（0x0003 段 vs Asset 0006 边界用例，详设 §8）：Null 后端
//          UploadCopyRecord/UploadTransferSubmit 恒成功，无注入点，回传。
//   GAP-3  「入队与 [Render] 提交段并行无竞态」（详设 §8 并发行）：全链路 [Game]
//          单线程契约（R-ARB-5 当前契约）下无并行构造点；并发断言设施缺位，回传。
//   注记-1 1GB/s 吞吐基准（详设 §6）：Null 后端无真实传输，不可承载；归实现侧
//          M1 基准（GPU-R05），回传。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "rahi/rahi.hpp"
#include "core/eventbus.hpp" // EventBusInit/Shutdown（internal 面，叶内周期复位用）

#include "../src/rahi/rahi_upload_internal.h"

using namespace engine::rahi;
namespace core = engine::core;

namespace {

// ---- v1-frozen ABI 布局锚点 ---------------------------------------------------
static_assert(sizeof(UploadTicket) == 8, "UploadTicket 契约：u64 代际票据");
static_assert(kUploadMaxChunkBytes == (16ull << 20), "GPU-R05：单块 ≤16MB");
static_assert(kStagingBlockBytes == (1ull << 20) && kStagingBlockCount == 16,
              "UPL-2 staging 参数单一定义源（叶内 1MB×16 常驻）");

#ifdef STRESS_FULL
inline constexpr u32 kStressRounds = 1000u; // 全量档
#else
inline constexpr u32 kStressRounds = 100u;  // 调试档（16MB 载荷千级成本过高，取百级）
#endif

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
    bool uploadUp = false;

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
        REQUIRE(Resource_Init(device, ctx) == core::kErrorOk);
        resourceUp = true;
        REQUIRE(FrameSync_Init(device, ctx) == core::kErrorOk);
        frameSyncUp = true;
        REQUIRE(Command_Init(device, ctx) == core::kErrorOk);
        commandUp = true;
        REQUIRE(Upload_Init(device, ctx) == core::kErrorOk);
        uploadUp = true;
        return true;
    }

    void Down() {
        if (device != nullptr) {
            if (uploadUp) {
                Upload_Teardown(device);
                uploadUp = false;
            }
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

struct UploadRecord { // 回调观测（单次触发保证）
    u64 ticket = 0;
    u32 code = 0xFFFFFFFFu;
    int count = 0;
};

void RecordCallback(UploadTicket ticket, core::ErrorCode result, void* userData) {
    auto* rec = static_cast<UploadRecord*>(userData);
    rec->ticket = ticket.batchId;
    rec->code = result;
    ++rec->count;
}

BufHandle MakeBuffer(RhiDevice* device, u64 size) {
    BufferDesc desc{};
    desc.size = size;
    auto r = CreateBuffer(device, desc);
    REQUIRE(r.IsOk());
    return r.value;
}

TexHandle MakeTexture(RhiDevice* device, u32 w, u32 h, u32 mips) {
    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.mips = mips;
    auto r = CreateTexture(device, desc);
    REQUIRE(r.IsOk());
    return r.value;
}

// DEF-RAHI-4 哨兵（见文件头登记）：Transfer 列取一枚命令池对象，只读其头 8B
// （vptr 槽），随即经 TransferFace_Abort 归还（零虚函数触碰、池账本守恒）。
// DEF-RAHI-4 在场（MemAlloc 新页清零档）vptr == nullptr；placement new 返修后放行。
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

TEST_CASE("upload/正常：Buffer 上传全链路（入队→提交点完成→回调单次触发→深度回落）",
          "[rahi][upload]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const BufHandle dst = MakeBuffer(device, 4096);

    UploadRecord rec{};
    std::vector<core::u8> payload(1024, 0xAB);
    UploadDesc desc{};
    desc.dstBuffer = dst;
    desc.srcData = std::span<const core::u8>(payload);
    desc.onComplete = &RecordCallback;
    desc.userData = &rec;
    auto ticket = EnqueueUpload(device, desc);
    REQUIRE(ticket.IsOk());
    REQUIRE(ticket.value.IsValid());
    REQUIRE(Upload_QueueDepth(device) == 1);

    // Null 后端 NB-1 方案 A：Submit 立即完成 + fence 立即信号 → 同一提交点回调
    REQUIRE(Upload_SubmitPoint(device) == 1);
    REQUIRE(rec.count == 1); // 单次触发保证（GPU-R05）
    REQUIRE(rec.ticket == ticket.value.batchId);
    REQUIRE(rec.code == core::kErrorOk);
    REQUIRE(Upload_QueueDepth(device) == 0);
    rig.Down();
}

TEST_CASE("upload/正常：Ticket 代际单调递增不复用（防重放）+ 已完成票据再取消 false",
          "[rahi][upload]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const BufHandle dst = MakeBuffer(device, 256);

    std::vector<core::u8> payload(16, 1);
    UploadDesc desc{};
    desc.dstBuffer = dst;
    desc.srcData = std::span<const core::u8>(payload);
    auto t1 = EnqueueUpload(device, desc);
    auto t2 = EnqueueUpload(device, desc);
    REQUIRE((t1.IsOk() && t2.IsOk()));
    REQUIRE(t1.value.batchId != 0);
    REQUIRE(t2.value.batchId == t1.value.batchId + 1); // 代际单调递增

    REQUIRE(Upload_SubmitPoint(device) == 2);                            // 全部完成回收
    REQUIRE_FALSE(CancelUpload(device, t1.value));                       // 票据已回收
    REQUIRE_FALSE(CancelUpload(device, UploadTicket{t1.value.batchId})); // 显式重放
    REQUIRE(Upload_QueueDepth(device) == 0);
    rig.Down();
}

TEST_CASE("upload/正常：取消未开始批次 → true、深度回落、无回调触发", "[rahi][upload]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const BufHandle dst = MakeBuffer(device, 128);

    UploadRecord rec{};
    std::vector<core::u8> payload(64, 2);
    UploadDesc desc{};
    desc.dstBuffer = dst;
    desc.srcData = std::span<const core::u8>(payload);
    desc.onComplete = &RecordCallback;
    desc.userData = &rec;
    auto ticket = EnqueueUpload(device, desc);
    REQUIRE(ticket.IsOk());
    REQUIRE(Upload_QueueDepth(device) == 1);

    REQUIRE(CancelUpload(device, ticket.value)); // Queued 态可取消（UPL-3：录制段起点前）
    REQUIRE(Upload_QueueDepth(device) == 0);
    REQUIRE(Upload_SubmitPoint(device) == 0); // 队列已空：无回调触发
    REQUIRE(rec.count == 0);
    rig.Down();
}

TEST_CASE("upload/异常：dst 执行前销毁 → 批次取消回调 Cancelled + 深度回落", "[rahi][upload]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const BufHandle dst = MakeBuffer(device, 128);

    UploadRecord rec{};
    std::vector<core::u8> payload(64, 3);
    UploadDesc desc{};
    desc.dstBuffer = dst;
    desc.srcData = std::span<const core::u8>(payload);
    desc.onComplete = &RecordCallback;
    desc.userData = &rec;
    auto ticket = EnqueueUpload(device, desc);
    REQUIRE(ticket.IsOk());

    Destroy(device, dst); // 中途销毁 dst（句柄入帧尾安全队列，批次尚 Queued）

    REQUIRE(Upload_SubmitPoint(device) == 1); // dst 再校验失败 → 取消路径
    REQUIRE(rec.count == 1);
    REQUIRE(rec.code == 0x0001'0004); // Cancelled（Core 通用段镜像；不抢注 Asset 0006）
    REQUIRE(rec.ticket == ticket.value.batchId);
    REQUIRE(Upload_QueueDepth(device) == 0); // 不写悬亡句柄 + 深度回落
    rig.Down();
}

TEST_CASE("upload/边界：恰 16MB 单块 / 16MB+1 拆分两块（均成功完成）[stress]", "[rahi][upload][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const BufHandle dst = MakeBuffer(device, kUploadMaxChunkBytes * 2);

    { // 恰 16MB：单块（无拆分）成功完成
        std::vector<core::u8> exact(static_cast<size_t>(kUploadMaxChunkBytes), 7);
        UploadDesc desc{};
        desc.dstBuffer = dst;
        desc.srcData = std::span<const core::u8>(exact);
        auto ticket = EnqueueUpload(device, desc);
        REQUIRE(ticket.IsOk());
        REQUIRE(Upload_SubmitPoint(device) == 1);
        REQUIRE_FALSE(CancelUpload(device, ticket.value)); // 已完成回收
    }
    { // 16MB+1：拆分为两块（16MB + 1B），Buffer 连续切分语义
        std::vector<core::u8> over(static_cast<size_t>(kUploadMaxChunkBytes) + 1, 9);
        UploadDesc desc{};
        desc.dstBuffer = dst;
        desc.srcData = std::span<const core::u8>(over);
        auto ticket = EnqueueUpload(device, desc);
        REQUIRE(ticket.IsOk());
        REQUIRE(Upload_SubmitPoint(device) == 1);
        REQUIRE_FALSE(CancelUpload(device, ticket.value));
    }
    REQUIRE(Upload_QueueDepth(device) == 0);
    rig.Down();
}

TEST_CASE("upload/异常：单 mip 超 16MB 不可拆 → InvalidParam（mip = 最小不可拆单元）",
          "[rahi][upload]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const TexHandle big = MakeTexture(device, 8192, 8192, 1); // mip0 = 256MB > 16MB

    std::vector<core::u8> payload(kUploadMaxChunkBytes, 1); // 载荷大小与 mip 判定无关
    UploadDesc desc{};
    desc.dstTexture = big;
    desc.srcData = std::span<const core::u8>(payload);
    auto ticket = EnqueueUpload(device, desc);
    REQUIRE(ticket.IsErr());
    REQUIRE(ticket.error == kErrorRhiInvalidParam);
    REQUIRE(Upload_QueueDepth(device) == 0); // 批次回滚（staging 归还 + 深度回落）
    rig.Down();
}

TEST_CASE("upload/边界：mips 范围部分上传（firstMip/mipCount 窗口）+ 范围越界 InvalidParam",
          "[rahi][upload]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const TexHandle tex = MakeTexture(device, 64, 64, 4);
    // 紧密打包 mip 链（4B/texel、rowAlign=4）：mip0=16384 + mip1=4096 + mip2=1024
    std::vector<core::u8> chain(16384 + 4096 + 1024, 5);

    { // 部分窗口 [1,3)：两块 chunk（dstOffset = mip 下标），成功完成
        UploadDesc desc{};
        desc.dstTexture = tex;
        desc.firstMip = 1;
        desc.mipCount = 2;
        desc.srcData = std::span<const core::u8>(chain);
        auto ticket = EnqueueUpload(device, desc);
        REQUIRE(ticket.IsOk());
        REQUIRE(Upload_SubmitPoint(device) == 1);
    }
    { // 范围越界（mipEnd > meta.mips）→ InvalidParam
        UploadDesc desc{};
        desc.dstTexture = tex;
        desc.firstMip = 0;
        desc.mipCount = 5;
        desc.srcData = std::span<const core::u8>(chain);
        auto ticket = EnqueueUpload(device, desc);
        REQUIRE(ticket.IsErr());
        REQUIRE(ticket.error == kErrorRhiInvalidParam);
    }
    REQUIRE(Upload_QueueDepth(device) == 0);
    rig.Down();
}

TEST_CASE("upload/异常：dst 校验三态（双空 InvalidParam / 失效句柄 InvalidHandle / 空载荷 InvalidParam）",
          "[rahi][upload]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }

    std::vector<core::u8> payload(32, 1);
    UploadDesc noneDst{};
    noneDst.srcData = std::span<const core::u8>(payload);
    auto r1 = EnqueueUpload(device, noneDst);
    REQUIRE(r1.IsErr());
    REQUIRE(r1.error == kErrorRhiInvalidParam); // 双空 dst

    const BufHandle dst = MakeBuffer(device, 64);
    Destroy(device, dst);
    UploadDesc deadDst{};
    deadDst.dstBuffer = dst; // 失效票据（RAHI-2 TryGet 消费面校验）
    deadDst.srcData = std::span<const core::u8>(payload);
    auto r2 = EnqueueUpload(device, deadDst);
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorRhiInvalidHandle);

    UploadDesc emptyPayload{};
    const BufHandle liveDst = MakeBuffer(device, 64); // 注记-1（返修）：空载荷用例
    // 须持存活 dst——原实现误复用 r2 已销毁的 dst 票据，先命中 InvalidHandle
    //（实现正确返回 0x0003'0006，测试预期错位）
    emptyPayload.dstBuffer = liveDst;
    auto r3 = EnqueueUpload(device, emptyPayload);
    REQUIRE(r3.IsErr());
    REQUIRE(r3.error == kErrorRhiInvalidParam);
    REQUIRE(Upload_QueueDepth(device) == 0);
    rig.Down();
}

TEST_CASE("upload/异常：排队满 128 → UploadQueueFull 具名拒绝；取消排空后可复用（不触碰 fence 面）",
          "[rahi][upload][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const BufHandle dst = MakeBuffer(device, 32);

    std::vector<core::u8> payload(4, 1);
    std::vector<UploadTicket> tickets;
    for (u32 i = 0; i < 128; ++i) { // kMaxPendingBatches 全部占满
        UploadDesc desc{};
        desc.dstBuffer = dst;
        desc.srcData = std::span<const core::u8>(payload);
        auto ticket = EnqueueUpload(device, desc);
        REQUIRE(ticket.IsOk());
        tickets.push_back(ticket.value);
    }
    UploadDesc desc{};
    desc.dstBuffer = dst;
    desc.srcData = std::span<const core::u8>(payload);
    auto overflow = EnqueueUpload(device, desc); // 第 129 个 → 排队拒绝
    REQUIRE(overflow.IsErr());
    REQUIRE(overflow.error == kErrorRhiUploadQueueFull); // M6-ARB-20261201 方案 A：
    // backpressure 具名上报（0x0003'0010），不再借用 UnsupportedFeature
    REQUIRE(Upload_QueueDepth(device) == 128);

    // 不经 SubmitPoint（规避 DEF-RAHI-3 fence 预算冲突）：逐批取消排空
    for (const auto& t : tickets) {
        REQUIRE(CancelUpload(device, t));
    }
    REQUIRE(Upload_QueueDepth(device) == 0);
    REQUIRE(Upload_SubmitPoint(device) == 0);
    rig.Down();
}

TEST_CASE("upload/异常：staging 槽耗尽 → StagingExhausted + 失败批次回滚 [stress]",
          "[rahi][upload][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    if (!CommandPoolSane(device)) {
        #if defined(__cpp_exceptions)
            SKIP("DEF-RAHI-4：Command_Init 裸内存赋值构造多态池对象（command.cpp:266，见文件头登记）——Upload_SubmitPoint 经 RAHI-4 面的 Begin/End 虚分发必 SIGSEGV；实现返修（placement new）后本用例自动激活");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G1 对账批直修 2026-12-03，mainloop 先例同族）
        #endif
    }
    const BufHandle dst = MakeBuffer(device, 32);

    // 注记-2（主会话闸门返修，实现侧参数事实）：批次表 kMaxPendingBatches=128 <
    // Null staging 记账槽 kHandleSlots ——纯小载荷连发先耗尽批次表（upload.cpp
    // AllocBatch 路径，现按 M6-ARB-20261201 方案 A 返回具名码
    // kErrorRhiUploadQueueFull 0x0003'0010，语义偏差已决议收口），Named 码
    // StagingExhausted 在该路径不可达。本用例改为后端面预占 staging 槽至 -1，
    // 使 EnqueueUpload 取块路径确定性命中 StagingExhausted
    //（具名码契约：rahi_abi.h 0x0003'000B）+ 失败回滚路径（无半占批残留）。
    u32 occupied = 0;
    std::vector<u64> held;
    for (u32 i = 0; i < 512; ++i) { // kHandleSlots 上界内预占至耗尽
        auto block = device->backend->StagingAcquireBlock(1024);
        if (block.IsErr()) {
            REQUIRE(block.error == kErrorRhiStagingExhausted); // 后端面具名耗尽
            break;
        }
        held.push_back(block.value);
        ++occupied;
    }
    REQUIRE(occupied > 0);
    REQUIRE(occupied < 512); // 确实有限容量（耗尽可达）

    std::vector<core::u8> payload(8, 1);
    UploadDesc desc{};
    desc.dstBuffer = dst;
    desc.srcData = std::span<const core::u8>(payload);
    auto ticket = EnqueueUpload(device, desc); // 取块失败 → 具名码透传
    REQUIRE(ticket.IsErr());
    REQUIRE(ticket.error == kErrorRhiStagingExhausted);
    REQUIRE(Upload_QueueDepth(device) == 0); // 失败批次回滚：无半占批残留

    // 归还一枚槽位 → 入队恢复（耗尽→回滚→恢复闭环）
    REQUIRE(!held.empty());
    device->backend->StagingReleaseBlock(held.back());
    held.pop_back();
    auto ticket2 = EnqueueUpload(device, desc);
    REQUIRE(ticket2.IsOk());
    REQUIRE(CancelUpload(device, ticket2.value));
    for (const auto& blk : held) { // 余槽归还（staging 零残留，随 rig.Down 核销）
        device->backend->StagingReleaseBlock(blk);
    }
    Destroy(device, dst); // 句柄表零残留（防 DestroyDevice 泄漏登记）
    REQUIRE(Upload_QueueDepth(device) == 0);
    rig.Down();
}

// __UPLOAD_PART6__
