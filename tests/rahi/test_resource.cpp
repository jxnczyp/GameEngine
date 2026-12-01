// =============================================================================
// RAHI-2 资源句柄与生命周期（resource）叶单元测试（详设
// docs/rahi/resource_detailed_design.md v1.0 §8 单元测试清单；
// 簇批 rahi 平台 8 叶，叶 resource）
// 契约锚点：详设 §2 对外 API / §3 数据模型（HandleTable/安全队列/账本/引用集）/
//           §4.3 销毁全链路 / §5 失败表 / §6 压测口径 / §8 清单；
//           rules/engine_rules.yaml（MEM-R01/MEM-R04/MEM-R06/MEM-R07/R-ARB-2/R-ARB-6）
// 被测头（只读禁改）：include/rahi/rahi.hpp（-Iinclude）；internal 消费面
//           （IsAlive/Resolve/RefSet/Drain/Occupancy/backbuffer 协作）经相对路径
//           "../src/rahi/rahi_resource_internal.h"（tools/rahi_compile_check_tu.cpp 先例）。
//
// 编译（无 SDK 口径；vk stub 叶必须参与链接——device.cpp 引用 VkBackend_Create）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_resource.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_resource
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_resource --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_resource --per-case     # 逐用例隔离限时 30s/用例
//   [stress] 用例默认调试档千级；全量档加 -DSTRESS_FULL 重编。
//
// 测试 harness：DEF-RAHI-1（见 test_device.cpp 文件头登记）使 CreateDevice 全路径
// 装配在 Swapchain 段必败，故本叶经 internal 装配钩子直组（LeafRig：RhiDevice 壳 +
// Null 后端 + Resource_Init），装配次序镜像 device.cpp §4.1；不触碰冲突段。
//
// 缺陷/覆盖缺口登记（回传 module-implementer）：
//   GAP-1  OOM 注入路径（详设 §8「OOM 注入 → 失败返回且账本不变」）：Core MemAlloc
//          无测试注入点（分配器无 fail-at-N 设施），无法覆盖，回传。
//   GAP-2  「Drain 与 Enqueue 不重叠断言（FrameEnd 单线程）」（详设 §8 并发行）：
//          实现无线程标注断言设施可观测该重叠，无法覆盖，回传。
//   GAP-3  「录制中销毁 = 违规断言（RAHI-4 执行）」断言执行面归 RAHI-4：本文件仅
//          覆盖数据面正确性（CountDead），断言触发用例在 test_command.cpp trap 段。
//   注记-1 gen 回绕（详设 §8 边界）：单槽第 2^32 次释放才回绕，千级压力档不可达
//          （实现 Release 已按回绕重置 1 编写，resource.cpp:111，与契约一致）；
//          路径级覆盖归实现侧白盒，回传。
//   注记-2 安全队列环容量 65536 溢出路径（resource.cpp:272-280，立即销毁最老项 +
//          KASSERT，违 MEM-R06 时序已自登记待 guardian）：构造需 65536 常驻待销毁
//          项且 DEBUG 必 abort，归 trap 级范畴；本文件覆盖 4096 分批线，环溢出
//          路径回传实现侧自证。
//   注记-3 「并发」用例写侧初版每轮重复 CreateBuffer(descA) 且从不销毁（live/账本
//          无界增长 → anomaly 上界 live>2/total>256B 必然越界，gate 观测确定性
//          失败）——测试侧缺陷，2026-11-30 返修：常驻对照面改为循环外单次创建、
//          终局销毁 + 排空收口（上界语义不变：稳定 64B + 瞬态 192B = 256B/2 句柄）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "rahi/rahi.hpp"
#include "core/eventbus.hpp" // EventBusInit/Shutdown（internal 面，叶内周期复位用）

#include "../src/rahi/rahi_resource_internal.h"

using namespace engine::rahi;
namespace core = engine::core;

namespace {

// 槽位表便捷构造（span 无 initializer-list 构造；消费均在调用表达式内即时完成，
// thread_local 缓冲复用安全）
inline std::span<const u32> Slots(std::initializer_list<u32> v) {
    thread_local u32 buf[16];
    u32 n = 0;
    for (u32 x : v) {
        buf[n++] = x;
    }
    return {buf, n};
}

// ---- v1-frozen ABI 布局锚点 ---------------------------------------------------
static_assert(sizeof(TexHandle) == 8 && alignof(TexHandle) == 4,
              "TexHandle 契约：8B {index,gen} / align 4（MEM-R04）");
static_assert(sizeof(BufHandle) == 8 && sizeof(PipeHandle) == 8 && sizeof(SamplerHandle) == 8,
              "四类句柄统一 8B 布局");
static_assert(sizeof(GenericResourceRef) == 12, "internal：12B 紧凑登记单元（引用集/安全队列共用）");
static_assert(kUploadMaxChunkBytes == (16ull << 20), "GPU-R05：单块 ≤16MB");

#ifdef STRESS_FULL
inline constexpr u32 kStressRounds = 10000u; // 全量档
#else
inline constexpr u32 kStressRounds = 1000u;  // 调试档千级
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
        return true;
    }

    void Down() {
        if (device != nullptr) {
            if (resourceUp) {
                Resource_Teardown(device); // 全量排空 + 账本/表收口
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

// 纹理 mip 链账本估算口径（resource.cpp EstimateTextureBytes 同式：4B/texel）
u64 ExpectedTextureBytes(u32 w, u32 h, u32 depth, u32 mips) {
    u64 total = 0;
    u64 cw = w, ch = h, cd = depth;
    for (u32 i = 0; i < mips; ++i) {
        total += cw * ch * cd * 4ull;
        cw = cw > 1 ? cw / 2 : 1;
        ch = ch > 1 ? ch / 2 : 1;
        cd = cd > 1 ? cd / 2 : 1;
    }
    return total;
}

} // namespace

// =============================================================================
// 正常场景：四类句柄全链路 + 账本一致性
// =============================================================================

TEST_CASE("resource/正常：四类句柄 Create 全链路 + IsAlive/Resolve/GpuBytes 账本一致", "[rahi][resource]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc bufDesc{};
    bufDesc.size = 1024;
    auto buf = CreateBuffer(device, bufDesc);
    REQUIRE(buf.IsOk());
    REQUIRE(buf.value.IsValid());
    REQUIRE(Resource_IsAlive(device, buf.value));
    REQUIRE(GpuBytes(device, buf.value) == 1024);
    REQUIRE(Resource_Resolve(device, buf.value) != 0); // Null 后端记账透传 id

    TextureDesc texDesc{};
    texDesc.width = 64;
    texDesc.height = 32;
    texDesc.mips = 3;
    auto tex = CreateTexture(device, texDesc);
    REQUIRE(tex.IsOk());
    const u64 texBytes = ExpectedTextureBytes(64, 32, 1, 3);
    REQUIRE(GpuBytes(device, tex.value) == texBytes); // mips 几何级数求和口径

    PipelineDesc pipeDesc{};
    auto pipe = CreatePipeline(device, pipeDesc);
    REQUIRE(pipe.IsOk());
    REQUIRE(Resource_Resolve(device, pipe.value) != 0);

    SamplerDesc sampDesc{};
    auto samp = CreateSampler(device, sampDesc);
    REQUIRE(samp.IsOk());
    REQUIRE(Resource_GpuBytes(device, pipe.value) == 0); // Pipeline/Sampler 记 0
    REQUIRE(Resource_GpuBytes(device, samp.value) == 0);

    // 账本按 memoryClass 分列一致（MEM-R07 数据源口径）
    const VramPerClass occ = Resource_Occupancy_Snapshot(device);
    REQUIRE(occ.bytes[static_cast<u32>(MemoryClass::DeviceLocal)] == 1024 + texBytes);
    REQUIRE(occ.bytes[static_cast<u32>(MemoryClass::UploadHostVisible)] == 0);
    REQUIRE(Resource_LiveHandleCount(device) == 4);

    // TextureMeta 查询（RAHI-5 上传拆分消费面）
    TextureMeta meta{};
    REQUIRE(Resource_LookupTexture(device, tex.value, meta));
    REQUIRE(meta.width == 64);
    REQUIRE(meta.height == 32);
    REQUIRE(meta.mips == 3);

    rig.Down(); // Teardown 收口：全量排空 + 账本清零 + 表销毁（无残留即本行可达）
}

TEST_CASE("resource/正常：Destroy → gen 递增立即失效 + 失效句柄三态（MEM-R04/R06）", "[rahi][resource]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc desc{};
    desc.size = 512;
    auto created = CreateBuffer(device, desc);
    REQUIRE(created.IsOk());
    const BufHandle stale = created.value; // Destroy 后的失效票据

    Destroy(device, stale); // gen 递增立即失效（后端实体入帧尾安全队列，延迟释放）
    REQUIRE_FALSE(Resource_IsAlive(device, stale));        // 三态① IsAlive → false
    REQUIRE(GpuBytes(device, stale) == 0);                 // 三态② GpuBytes → 0
    REQUIRE_NOTHROW(Destroy(device, stale));               // 三态③ 重复 Destroy no-op（告警不崩溃）
    REQUIRE_NOTHROW(Destroy(device, BufHandle::Null()));   // Null 句柄安全（TryGet 守卫）

    // 槽位复用 + 代际递增：新句柄同 index、gen+1（MEM-R04 核心语义）
    auto recreated = CreateBuffer(device, desc);
    REQUIRE(recreated.IsOk());
    REQUIRE(recreated.value.index == stale.index);
    REQUIRE(recreated.value.generation == stale.generation + 1u);
    REQUIRE_FALSE(Resource_IsAlive(device, stale)); // 旧代际票据对新代际槽位不可见
    rig.Down();
}

TEST_CASE("resource/正常：排空后账本扣减 + 后端实体释放（MEM-R06 全链路）", "[rahi][resource]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc desc{};
    desc.size = 4096;
    auto created = CreateBuffer(device, desc);
    REQUIRE(created.IsOk());
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 4096);

    Destroy(device, created.value);
    // Destroy 仅失效句柄；账本扣减发生在 Drain（帧尾安全队列语义）
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 4096);
    const u32 slot = device->currentFrameSlot;
    REQUIRE(Resource_SafeQueue_Drain(device, std::span<const u32>{&slot, 1}) == 1);
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 0); // 排空扣减
    REQUIRE(Resource_LiveHandleCount(device) == 0);
    REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 0); // 空队列幂等
    rig.Down();
}

// =============================================================================
// 边界场景
// =============================================================================

TEST_CASE("resource/边界：Desc 校验（size 0 / 尺寸 0 → InvalidParam，账本不变）", "[rahi][resource]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc badBuf{};
    badBuf.size = 0;
    auto r1 = CreateBuffer(device, badBuf);
    REQUIRE(r1.IsErr());
    REQUIRE(r1.error == kErrorRhiInvalidParam);

    TextureDesc badTex{};
    badTex.width = 0;
    badTex.height = 32;
    auto r2 = CreateTexture(device, badTex);
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorRhiInvalidParam);

    REQUIRE(Resource_LiveHandleCount(device) == 0);
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 0);
    rig.Down();
}

TEST_CASE("resource/边界：Drain 部分槽位信号保序 + 全量排空（空 span = 销毁路径口径）", "[rahi][resource]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc desc{};
    desc.size = 100;
    BufHandle handles[3]{};
    for (auto& h : handles) {
        auto r = CreateBuffer(device, desc);
        REQUIRE(r.IsOk());
        h = r.value;
    }
    for (auto h : handles) {
        Destroy(device, h); // 全部入队于 currentFrameSlot = 0
    }

    // 未信号槽位：Drain({1}) → 队首 frameSlot=0 不匹配 → 0 释放（保序阻塞）
    REQUIRE(Resource_SafeQueue_Drain(device, Slots({1u})) == 0);
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 300);

    // 已信号槽位 {0}：逐项释放
    REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 3);
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 0);

    // 全量排空（空 span = Teardown/FlushIdle 销毁口径）对空队列幂等
    REQUIRE(Resource_SafeQueue_Drain(device, std::span<const u32>{}) == 0);
    rig.Down();
}

TEST_CASE("resource/边界：单帧释放上限 4096 → 跨帧分批（R-ARB-2）[stress]", "[rahi][resource][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc desc{};
    desc.size = 16;
    constexpr u32 kCount = 4097; // 4096（恰好单帧上限）+ 1（分批触发）
    std::vector<BufHandle> handles;
    handles.reserve(kCount);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (u32 i = 0; i < kCount; ++i) {
        auto r = CreateBuffer(device, desc);
        REQUIRE(r.IsOk());
        handles.push_back(r.value);
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    for (auto h : handles) {
        Destroy(device, h);
    }
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 16ull * kCount);

    // 第一帧恰释放 4096，残余 1 项留待下帧（跨帧分批 + 告警口径）
    REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 4096);
    REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 1);
    REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 0);
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 0);
    rig.Down();
}

TEST_CASE("resource/边界：句柄表耗尽 8192 → 错误返回 + 后端实体回滚 [stress]", "[rahi][resource][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc desc{};
    desc.size = 8;
    constexpr u32 kCapacity = 8192; // kTableCapacityDefault（resource.cpp:28）
    std::vector<BufHandle> handles;
    handles.reserve(kCapacity);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (u32 i = 0; i < kCapacity; ++i) {
        auto r = CreateBuffer(device, desc);
        REQUIRE(r.IsOk()); // 表满前全部成功
        handles.push_back(r.value);
        REQUIRE(std::chrono::steady_clock::now() < deadline);
    }
    auto exhausted = CreateBuffer(device, desc); // 第 8193 个 → 耗尽路径
    REQUIRE(exhausted.IsErr());
    REQUIRE(exhausted.error == kErrorRhiInvalidHandle); // Null 句柄 + 告警契约
    REQUIRE(Resource_LiveHandleCount(device) == kCapacity);

    // 释放一个后即刻可再创建（空闲链复用 + 代际递增）
    Destroy(device, handles[0]);
    auto recycled = CreateBuffer(device, desc);
    REQUIRE(recycled.IsOk());
    REQUIRE(recycled.value.index == handles[0].index);
    REQUIRE(recycled.value.generation == handles[0].generation + 1u);
    rig.Down(); // Teardown 分批循环全量排空（4096 上限不适用销毁路径）
}

// =============================================================================
// 异常场景：引用集数据面（断言执行归 RAHI-4）
// =============================================================================

TEST_CASE("resource/异常：引用集 Track/Untrack/CountDead/Clear 数据正确性", "[rahi][resource]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;
    constexpr u64 kCmdBufId = 42;

    BufferDesc bufDesc{};
    bufDesc.size = 64;
    auto buf = CreateBuffer(device, bufDesc);
    REQUIRE(buf.IsOk());
    TextureDesc texDesc{};
    texDesc.width = 8;
    texDesc.height = 8;
    auto tex = CreateTexture(device, texDesc);
    REQUIRE(tex.IsOk());

    Resource_RefSet_Track(device, kCmdBufId, buf.value);
    Resource_RefSet_Track(device, kCmdBufId, tex.value);
    Resource_RefSet_Track(device, kCmdBufId, buf.value); // 重复登记去重
    REQUIRE(Resource_RefSet_CountDead(device, kCmdBufId) == 0);

    Destroy(device, buf.value); // 录制中销毁引用资源 → CountDead 供 RAHI-4 断言
    REQUIRE(Resource_RefSet_CountDead(device, kCmdBufId) == 1);
    Resource_RefSet_Untrack(device, kCmdBufId, buf.value);
    REQUIRE(Resource_RefSet_CountDead(device, kCmdBufId) == 0);

    Resource_RefSet_Clear(device, kCmdBufId);
    REQUIRE(Resource_RefSet_CountDead(device, kCmdBufId) == 0);
    Resource_RefSet_Track(device, kCmdBufId, tex.value); // Clear 后可重新登记
    REQUIRE(Resource_RefSet_CountDead(device, kCmdBufId) == 0);

    // 未登记 cmdBufId 查询 = 0（无集合）
    REQUIRE(Resource_RefSet_CountDead(device, 9999) == 0);
    rig.Down();
}

TEST_CASE("resource/内部：backbuffer 注册/注销协作（非 backbuffer 纹理不受波及）", "[rahi][resource]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    TextureDesc texDesc{};
    texDesc.width = 16;
    texDesc.height = 16;
    auto regular = CreateTexture(device, texDesc); // 常规纹理（对照面）
    REQUIRE(regular.IsOk());

    TextureDesc bbDesc{};
    bbDesc.width = 1280;
    bbDesc.height = 720;
    TexHandle bb = Resource_RegisterBackbuffer(device, 7777, bbDesc);
    REQUIRE(bb.IsValid());
    REQUIRE(Resource_IsAlive(device, bb));
    REQUIRE(GpuBytes(device, bb) == ExpectedTextureBytes(1280, 720, 1, 1)); // 账本入账
    REQUIRE(Resource_LiveHandleCount(device) == 2);

    Resource_UnregisterBackbuffers(device); // 重建/销毁协作：句柄全量注销（实体不销毁）
    REQUIRE_FALSE(Resource_IsAlive(device, bb));
    REQUIRE(Resource_IsAlive(device, regular.value)); // 对照面不受波及
    REQUIRE(Resource_LiveHandleCount(device) == 1);
    REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == ExpectedTextureBytes(16, 16, 1, 1));
    rig.Down();
}

// =============================================================================
// 压力 / 并发 / 合规
// =============================================================================

TEST_CASE("resource/[stress]：Create/Destroy 往返千级无句柄泄漏（-DSTRESS_FULL 万级）",
          "[rahi][resource][stress]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    BufferDesc bufDesc{};
    bufDesc.size = 128;
    TextureDesc texDesc{};
    texDesc.width = 8;
    texDesc.height = 8;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    for (u32 i = 0; i < kStressRounds; ++i) {
        auto buf = CreateBuffer(device, bufDesc);
        REQUIRE(buf.IsOk());
        auto tex = CreateTexture(device, texDesc);
        REQUIRE(tex.IsOk());
        REQUIRE(Resource_LiveHandleCount(device) == 2);
        Destroy(device, buf.value);
        Destroy(device, tex.value);
        REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 2);
        REQUIRE(Resource_LiveHandleCount(device) == 0); // 往返零泄漏
        REQUIRE(Resource_Occupancy_Snapshot(device).bytes[0] == 0);
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    rig.Down();
}

TEST_CASE("resource/并发：[Game] 写与 [Any] Occupancy/LiveCount 快照并发安全", "[rahi][resource][concurrent]") {
    LeafRig rig;
    REQUIRE(rig.Boot());
    RhiDevice* device = rig.device;

    std::atomic<bool> stop{false};
    std::atomic<bool> anomaly{false};
    std::atomic<bool> ran{false};
    auto reader = [&] { // [Any] 读线程：无锁快照读，不出现越界值（写侧上界 2 句柄/256B）
        while (!stop.load(std::memory_order_relaxed)) {
            const VramPerClass occ = Resource_Occupancy_Snapshot(device);
            const u32 live = Resource_LiveHandleCount(device);
            u64 total = 0;
            for (u32 i = 0; i < kMemoryClassCount; ++i) {
                total += occ.bytes[i];
            }
            if (live > 2 || total > 256ull) {
                anomaly.store(true, std::memory_order_relaxed);
            }
            ran.store(true, std::memory_order_relaxed);
        }
    };

    BufferDesc descA{};
    descA.size = 64;
    BufferDesc descB{};
    descB.size = 192;
    // 常驻对照面：循环外单次创建（注记-3 返修；每轮重复创建从不销毁会令 live/账本
    // 无界增长，anomaly 上界必然越界）
    auto stable = CreateBuffer(device, descA);
    REQUIRE(stable.IsOk());
    std::thread t(reader);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    u32 cycles = 0;
    while (std::chrono::steady_clock::now() < deadline) { // [Game] 写侧（创建即入账）
        auto b = CreateBuffer(device, descB);
        REQUIRE(b.IsOk());
        Destroy(device, b.value);
        REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 1);
        ++cycles;
    }
    stop.store(true, std::memory_order_relaxed);
    t.join();
    REQUIRE(ran.load());
    REQUIRE(cycles > 0);
    REQUIRE_FALSE(anomaly.load()); // 全程 live ≤ 2 / total ≤ 256B（64B 稳定 + 192B 瞬态）
    Destroy(device, stable.value);
    REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 1);
    REQUIRE(Resource_LiveHandleCount(device) == 0); // 往返零泄漏收口
    rig.Down();
}

TEST_CASE("resource/合规：自有内存 Tag=RAHI 抽查（R-ARB-6，MemQueryStats delta）", "[rahi][resource]") {
    // 表/安全队列/条目分配均在 MemTag::RAHI 归口（MEM-R01 通用堆零扫描的行为面抽查）
    const core::MemStats before = core::MemQueryStats(core::MemTag::RAHI);
    {
        LeafRig rig;
        REQUIRE(rig.Boot());
        RhiDevice* device = rig.device;
        const core::MemStats afterInit = core::MemQueryStats(core::MemTag::RAHI);
        REQUIRE(afterInit.liveBytes > before.liveBytes);        // 叶内自有内存入 RAHI 段
        REQUIRE(afterInit.liveCount > before.liveCount);        // 表/安全队列/状态壳均 Tag=RAHI

        BufferDesc desc{};
        desc.size = 16;
        auto buf = CreateBuffer(device, desc);
        REQUIRE(buf.IsOk());
        Destroy(device, buf.value);
        REQUIRE(Resource_SafeQueue_Drain(device, Slots({0u})) == 1);
        rig.Down();
    }
    const core::MemStats after = core::MemQueryStats(core::MemTag::RAHI);
    REQUIRE(after.liveBytes == before.liveBytes); // 全周期零 RAHI 段残留（MEM-R01 收口）
}
