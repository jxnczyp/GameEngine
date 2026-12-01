// =============================================================================
// RAHI-B2 Null 后端（null_backend）叶单元测试（详设
// docs/rahi/null_backend_detailed_design.md v1.1 §2 清单逐项镜像；
// 簇批 rahi 平台 8 叶，叶 null_backend——前批上下文超限中断缺失件，2026-11-30 补齐）
// 契约锚点：详设 §2 清单（Init 恒成功 / Caps 全 false 保守表 / 记账透传递增 id /
//           QueueMap 三族→单虚拟队列 Shared / 全 no-op 提交呈现 / FrameBegin 零阻塞 /
//           fence 立即信号 NB-1 方案 A / Timestamp 恒 0 / VramActual 全 0 /
//           ImagesGet 空列表透传 NB-3）/ §3 记账模型 / §5 失败码映射空集防御断言；
//           rules/engine_rules.yaml（MEM-R01/DEP-R05）
// 被测面（只读禁改）：src/rahi/rahi_backend.h 接缝 + src/rahi/backends/null/*；
//           公共面经 include/rahi/rahi.hpp（-Iinclude）。本叶零 RhiDevice 依赖
//           （IBackend 独立接缝实例），零事件总线依赖。
//
// 编译（无 SDK 口径：不加 -DVKR_VULKAN_AVAILABLE，vk_* 六叶为 stub 一起链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_null_backend.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_null_backend
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_null_backend --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_null_backend --per-case     # 逐用例隔离限时 30s/用例
//   [stress] 用例默认调试档千级（STRESS_SCALE 常量）；全量档 -DSTRESS_SCALE=10 重编。
//
// 闸门注记（2026-12-01 更新）：
//   本叶直测后端接缝实例，全用例运行。
//   DEF-RAHI-1 已决议（方案 B，2026-12-01）：Null ImagesGet 改返回 1 枚稳定伪
//   实体（null_backend.cpp），NB-3「空列表透传」口径废止留档；本文件用例断言
//   已同步翻转（原空列表断言 = 返修前契约证据，现按方案 B 新契约锚定）。
//   DEF-RAHI-4（command.cpp 池对象 vptr，登记见 test_command.cpp 文件头）与本叶
//   无交集（零 CB 池依赖），不阻断本文件。
//
// static_assert ABI 锚点（对照 include/rahi/rahi_abi.h，编译期定稿）
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "rahi/rahi.hpp"

#include "../src/rahi/rahi_backend.h"

using namespace engine::rahi;
namespace core = engine::core;

// ---- v1-frozen ABI 布局锚点 ---------------------------------------------------
static_assert(sizeof(TexHandle) == 8 && alignof(TexHandle) == 4,
              "TexHandle 契约：8B {index,gen} / align 4（MEM-R04 冻结面）");
static_assert(RhiBackend::Null != RhiBackend::Vulkan,
              "RhiBackend v1-frozen 两分支（DEV-4 不设 Metal 残桩）");
static_assert(kGpuFeatureCount >= 5, "GpuFeature v1-frozen 能力位面（含 RayTracingQuery 预留）");
static_assert(sizeof(BackendFenceRef) == 8 && sizeof(BackendSemaphoreRef) == 8 &&
                  sizeof(BackendCmdBufferRef) == 8 && sizeof(BackendSwapchainRef) == 8,
              "后端 opaque 数值引用统一 8B（fence/sem/CB/swapchain 不出 RAHI 边界）");

#ifndef STRESS_SCALE
#define STRESS_SCALE 1 // 调试档（千级）；全量档 -DSTRESS_SCALE=10 重编
#endif
inline constexpr u32 kStressRounds = 1000u * static_cast<u32>(STRESS_SCALE);

namespace {

// ---- 测试 harness（裸接缝实例；每用例独立 Init/Shutdown 往返）------------------
struct BackendRig {
    IBackend* backend = nullptr;

    bool Boot() {
        backend = Backend_Select(RhiBackend::Null);
        if (backend == nullptr) {
            return false;
        }
        return backend->Init(core::OpaqueHandle{}, {}).IsOk(); // 恒成功契约（详设 §2 条目 1）
    }

    void Down() {
        if (backend != nullptr) {
            backend->Shutdown(); // 哑 staging 释放（重复幂等由 MemFree(nullptr) 安全）
            Backend_Release(backend);
            backend = nullptr;
        }
    }
};

} // namespace

// =============================================================================
// 能力面 / 记账面（详设 §2 清单条目镜像）
// =============================================================================

TEST_CASE("null_backend/正常：Caps 保守能力表冻结镜像 + QueueMap Shared 退化（§2/§5.4）",
          "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    const GpuCaps caps = be->QueryCaps();
    REQUIRE(caps.maxTextureSize == 4096);
    REQUIRE(caps.maxPushConstantsSize == 0);        // PushConstants 全拒绝口径
    REQUIRE(caps.texelRowAlignment == 4);
    REQUIRE(caps.minUniformOffsetAlignment == 256);
    REQUIRE(caps.timestampPeriod == 0.0);           // Timestamp 恒 0 镜像
    for (u32 i = 0; i < kGpuFeatureCount; ++i) {
        REQUIRE_FALSE(caps.features[i]);            // 全 false 保守能力面（C7 上游）
    }
    REQUIRE(caps.supportedFormatsMask ==
            ((1ull << static_cast<u32>(TextureFormat::RGBA8Unorm)) |
             (1ull << static_cast<u32>(TextureFormat::BGRA8Unorm)))); // 保守格式表两值
    REQUIRE(caps.queueMap.access == QueueAccess::Shared); // 三族 → 单虚拟队列退化
    for (u32 q = 0; q < 3; ++q) {
        REQUIRE(caps.queueMap.family[q] == 0);
    }
    const QueueFamilyMap qm = be->QueueMap(); // 快照一致
    REQUIRE(qm.access == caps.queueMap.access);

    const VramPerClass vram = be->VramActual(); // V-1 对账基线：全 0
    for (u32 i = 0; i < kMemoryClassCount; ++i) {
        REQUIRE(vram.bytes[i] == 0);
    }
    rig.Down();
}

TEST_CASE("null_backend/正常：记账透传实体 id 单调递增不复用 + Destroy 幂等（§3 记账模型）",
          "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    BufferDesc bd{};
    auto buf = be->CreateBuffer(bd);
    REQUIRE(buf.IsOk());
    REQUIRE(buf.value != 0); // 0 = null 实体保留值
    TextureDesc td{};
    auto tex = be->CreateTexture(td);
    REQUIRE(tex.IsOk());
    REQUIRE(tex.value == buf.value + 1); // 单调递增（Buffer/Texture 共享实体 id 空间）
    SamplerDesc sd{};
    auto samp = be->CreateSampler(sd);
    REQUIRE(samp.IsOk());
    REQUIRE(samp.value == tex.value + 1);
    auto pipe = be->PipelineCreate(PipelineDesc{});
    REQUIRE(pipe.IsOk());
    REQUIRE(pipe.value == samp.value + 1);

    be->DestroyEntity(buf.value);
    be->DestroyEntity(buf.value); // 幂等：重复销毁 no-op（无 id 回收重用）
    auto buf2 = be->CreateBuffer(bd);
    REQUIRE(buf2.IsOk());
    REQUIRE(buf2.value == pipe.value + 1); // 记账透传：销毁不回滚 id 空间

    REQUIRE(be->BindEntityResolve(pipe.value).id == pipe.value); // handle = 实体 id 透传
    rig.Down();
}

TEST_CASE("null_backend/正常：fence NB-1 立即信号生命周期（初始已信号→Reset→Submit 重信号）",
          "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    const BackendFenceRef f = be->FenceCreate(0);
    REQUIRE(f.IsValid());
    REQUIRE(be->FenceIsSignaled(f));                     // 初始已信号（NB-1 方案 A）
    REQUIRE(be->FenceWait(f, 1000) == core::kErrorOk);   // 零阻塞退化（GPU-R01）

    be->FenceReset(f); // FrameBegin 复位语义：待本帧 Submit 重信号
    REQUIRE_FALSE(be->FenceIsSignaled(f));
    REQUIRE(be->Submit(BackendCmdBufferRef{}, {}, {}, f).IsOk()); // Submit 立即重信号
    REQUIRE(be->FenceIsSignaled(f));
    REQUIRE(be->FenceWait(f, 1000) == core::kErrorOk);

    be->FenceDestroy(f);
    const BackendFenceRef recycled = be->FenceCreate(0);
    REQUIRE(recycled.IsValid());
    REQUIRE(recycled.id == f.id); // 销毁往返零残留：首空槽原位复用（used 位收口证明）
    be->FenceDestroy(recycled);
    rig.Down();
}

TEST_CASE("null_backend/正常：semaphore 槽位创建/销毁往返零残留 + id 空间独立", "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    const BackendSemaphoreRef s0 = be->SemaphoreCreate(0);
    const BackendSemaphoreRef s1 = be->SemaphoreCreate(1);
    REQUIRE(s0.IsValid());
    REQUIRE(s1.IsValid());
    REQUIRE(s0.id != s1.id); // 对内互异
    be->SemaphoreDestroy(s0);
    const BackendSemaphoreRef s2 = be->SemaphoreCreate(0);
    REQUIRE(s2.id == s0.id); // 首空槽复用（零残留）

    // id 空间独立：semaphore 槽位与 fence 槽位互不侵占（详设 §3 独立记账空间）
    const BackendFenceRef f = be->FenceCreate(0);
    REQUIRE(f.IsValid());
    REQUIRE(f.id == 1); // fence 首槽独立分配（未受 semaphore 槽位占用影响）
    be->FenceDestroy(f);
    be->SemaphoreDestroy(s1);
    be->SemaphoreDestroy(s2);
    rig.Down();
}

TEST_CASE("null_backend/正常：命令面全 no-op 幂等 + CB 记账槽 Submit 后原位归还",
          "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    BackendCmdBufferRef cb = be->CmdAcquire(0, QueueType::Graphics);
    REQUIRE(cb.IsValid());
    // 全 Record 面空跑 ×2 轮（幂等：无状态变化、无崩溃；NB-2 口径写即弃）
    for (u32 round = 0; round < 2; ++round) {
        be->CmdBegin(cb);
        be->RecordBindPipeline(cb, BackendPipelineHandle{7});
        const BackendEntityRef vbs[2] = {7, 8};
        be->RecordBindVertexBuffers(cb, std::span<const BackendEntityRef>(vbs, 2));
        be->RecordBindIndexBuffer(cb, 7, 1);
        const Rect vp{0, 0, 64, 64};
        be->RecordSetViewport(cb, vp);
        be->RecordSetScissor(cb, vp);
        be->RecordDraw(cb, 3, 1, 0, 0);
        be->RecordDrawIndexed(cb, 6, 1, 0, 0, 0);
        const ResourceBinding bindings[1]{};
        be->RecordBindResources(cb, std::span<const ResourceBinding>(bindings, 1));
        be->RecordCopyBuffer(cb, 7, 8, 0, 0, 64);
        be->RecordCopyTexture(cb, 7, 8);
        be->RecordBarrier(cb, BarrierDesc{}, 0);
        be->RecordTimestamp(cb, 42);
        be->RecordDebugLabel(cb, "null-pass");
        be->RecordPushConstants(cb, std::span<const u8>{}, 0);
        be->CmdEnd(cb);
    }
    REQUIRE(be->Submit(cb, {}, {}, BackendFenceRef{}).IsOk()); // CB 记账注销（fence id 0 → no-op 安全）

    const BackendCmdBufferRef recycled = be->CmdAcquire(1, QueueType::Transfer);
    REQUIRE(recycled.IsValid());
    REQUIRE(recycled.id == cb.id); // Submit 后首槽原位归还（往返零残留）
    REQUIRE(be->Submit(recycled, {}, {}, BackendFenceRef{}).IsOk());

    const GpuCaps after = be->QueryCaps();
    REQUIRE(after.maxTextureSize == 4096); // 空跑前后能力面不变（无状态外泄）
    rig.Down();
}

TEST_CASE("null_backend/正常：上传面哑缓冲（Acquire→Ptr 恒非空→Release 复用；NB-2）",
          "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    auto blk = be->StagingAcquireBlock(1024);
    REQUIRE(blk.IsOk());
    REQUIRE(blk.value != 0);
    REQUIRE(be->StagingBlockPtr(blk.value) != nullptr); // 持久映射哑缓冲（写即弃）
    be->StagingReleaseBlock(blk.value);
    auto again = be->StagingAcquireBlock(64);
    REQUIRE(again.IsOk());
    REQUIRE(again.value == blk.value); // 首空槽复用（零残留）
    REQUIRE(be->UploadCopyRecord(BackendCmdBufferRef{}, 7, {}).IsOk()); // 恒成功（空跑基线）
    REQUIRE(be->UploadTransferSubmit(BackendCmdBufferRef{}, BackendSemaphoreRef{}).IsOk());
    be->StagingReleaseBlock(again.value);
    be->StagingReleaseBlock(again.value); // 幂等：重复归还 no-op（越界/悬亡守卫）
    rig.Down();
}

TEST_CASE("null_backend/正常：交换链面空跑（Create→ImagesGet 伪实体→Acquire→Present→Recreate→Destroy）",
          "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    // M6-ARB-20261201 验收①（DEF-RAHI-1 返修核心回归）：实体 id 空间不相交——
    // 伪实体构造期从统一记账计数器取号入账，先于本用例一切 Create* 发号；禁
    // 固定伪实体值（曾用 1，与首笔 CreateBuffer 撞号，污染记账配平）。
    auto preBuf = be->CreateBuffer(BufferDesc{});
    REQUIRE(preBuf.IsOk());
    REQUIRE(preBuf.value != 0); // BackendEntityRef = u64 别名（0 = null）

    auto sc = be->SwapchainCreate(core::OpaqueHandle{}, 1280, 720);
    REQUIRE(sc.IsOk());
    REQUIRE(sc.value.IsValid());

    const std::span<const BackendEntityRef> images = be->ImagesGet(sc.value);
    REQUIRE(images.size() == 1); // DEF-RAHI-1 方案 B 新契约：1 枚稳定伪实体（非空，
    // 满足 RegisterImages 校验与 AcquireImage 恒 0 槽位索引面）
    REQUIRE(images[0] != 0);
    REQUIRE(images[0] != preBuf.value); // 验收①：与 Create* 发号不相交
    REQUIRE(images[0] < preBuf.value); // 构造期取号先于用例内 Create（入账锚点）

    auto img = be->AcquireImage(sc.value, BackendSemaphoreRef{});
    REQUIRE(img.IsOk());
    REQUIRE(img.value == 0u); // 恒 0 槽位
    REQUIRE(be->PresentExecute(sc.value, 0, BackendSemaphoreRef{}) == PresentRaw::Ok); // 恒成功基线

    auto rec = be->SwapchainRecreate(sc.value, 640, 480);
    REQUIRE(rec.IsOk());
    REQUIRE(rec.value.id == sc.value.id); // Null 重建透传（同 ref）
    const std::span<const BackendEntityRef> imagesAfter = be->ImagesGet(rec.value);
    REQUIRE(imagesAfter.size() == 1); // 重建后仍单伪实体
    REQUIRE(imagesAfter[0] == images[0]); // 伪实体稳定（Null 重建透传语义）
    be->SwapchainDestroy(sc.value);
    rig.Down();
}

TEST_CASE("null_backend/正常：Shutdown/Init 往返幂等（哑缓冲重建 + 能力面稳定）",
          "[rahi][null_backend]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    const GpuCaps first = rig.backend->QueryCaps();

    rig.backend->Shutdown();
    REQUIRE(rig.backend->Init(core::OpaqueHandle{}, {}).IsOk()); // 二次 Init 恒成功
    const GpuCaps second = rig.backend->QueryCaps();
    REQUIRE(second.maxTextureSize == first.maxTextureSize);
    REQUIRE(second.minUniformOffsetAlignment == first.minUniformOffsetAlignment);
    REQUIRE(second.queueMap.access == first.queueMap.access);
    REQUIRE(rig.backend->StagingAcquireBlock(16).IsOk()); // 哑缓冲已随 Init 重建
    rig.Down();
    REQUIRE(rig.backend == nullptr); // Backend_Release 收口（Down 内置空）

    REQUIRE(rig.Boot()); // 全周期可重复（无进程级残留）
    REQUIRE(rig.backend->QueryCaps().maxTextureSize == 4096);
    rig.Down();
}

// =============================================================================
// 压力 / 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("null_backend/[stress]：fence/semaphore/staging 千级 Create/Destroy 往返零槽位残留",
          "[rahi][null_backend][stress]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (u32 i = 0; i < kStressRounds; ++i) {
        const BackendFenceRef f = be->FenceCreate(0);
        REQUIRE(f.IsValid());
        REQUIRE(f.id == 1); // 每轮销毁后首槽恒复用（零残留强口径）
        be->FenceDestroy(f);

        const BackendSemaphoreRef s = be->SemaphoreCreate(0);
        REQUIRE(s.IsValid());
        REQUIRE(s.id == 1);
        be->SemaphoreDestroy(s);

        auto blk = be->StagingAcquireBlock(8);
        REQUIRE(blk.IsOk());
        REQUIRE(blk.value == 1);
        be->StagingReleaseBlock(blk.value);

        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    rig.Down();
}

TEST_CASE("null_backend/[stress]：staging 记账槽 256 全占 → 耗尽具名 StagingExhausted → 全量归还恢复",
          "[rahi][null_backend][stress]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;

    constexpr u32 kSlots = 256; // kHandleSlots（null_backend.cpp:234）
    std::vector<u64> blocks;
    blocks.reserve(kSlots);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (u32 i = 0; i < kSlots; ++i) {
        auto blk = be->StagingAcquireBlock(4);
        REQUIRE(blk.IsOk()); // 耗尽前全部成功
        blocks.push_back(blk.value);
        REQUIRE(std::chrono::steady_clock::now() < deadline);
    }
    auto exhausted = be->StagingAcquireBlock(4);
    REQUIRE(exhausted.IsErr());
    REQUIRE(exhausted.error == kErrorRhiStagingExhausted); // 具名拒绝（0x0003'000B）
    for (u64 b : blocks) {
        be->StagingReleaseBlock(b); // 全量归还
    }
    auto recovered = be->StagingAcquireBlock(4);
    REQUIRE(recovered.IsOk());
    REQUIRE(recovered.value == 1); // 归还后首槽恢复（无永久泄漏）
    be->StagingReleaseBlock(recovered.value);
    rig.Down();
}

TEST_CASE("null_backend/并发：QueryCaps/QueueMap/VramActual 只读面并发安全（[Any]）",
          "[rahi][null_backend][concurrent]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    IBackend* be = rig.backend;
    const GpuCaps reference = be->QueryCaps();

    constexpr auto kDeadline = std::chrono::milliseconds(300);
    std::atomic<bool> mismatch{false};
    std::atomic<bool> ran{false};
    auto reader = [&](std::chrono::steady_clock::time_point until) {
        while (std::chrono::steady_clock::now() < until) {
            const GpuCaps snap = be->QueryCaps();
            const QueueFamilyMap qm = be->QueueMap();
            if (snap.maxTextureSize != reference.maxTextureSize ||
                snap.queueMap.access != reference.queueMap.access || qm.access != QueueAccess::Shared) {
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
    rig.Down();
}

// =============================================================================
// DEBUG 断言触发类（独立编译段；默认二进制不编译本段）
// =============================================================================

#if defined(RAHI_TEST_ASSERT_TRAP)

TEST_CASE("trap: FenceWait 未信号 fence 断言（NB-1 结构性不可达防御，§5）",
          "[rahi][null_backend][trap]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    const BackendFenceRef f = rig.backend->FenceCreate(0);
    rig.backend->FenceReset(f); // 复位 → 未信号（模拟装配态外泄的非法等待）
    (void)rig.backend->FenceWait(f, 1000); // KASSERT → abort（null_backend.cpp:158）
    rig.Down();
}

TEST_CASE("trap: FenceReset 悬亡/越界 id 断言", "[rahi][null_backend][trap]") {
    BackendRig rig;
    REQUIRE(rig.Boot());
    rig.backend->FenceReset(BackendFenceRef{999999}); // KASSERT → abort（null_backend.cpp:164）
    rig.Down();
}

#endif // RAHI_TEST_ASSERT_TRAP
