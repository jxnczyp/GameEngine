// =============================================================================
// VK-6 Vulkan 上传执行（vk_upload）叶单元测试——stub 档（2026-11-30 批 B）
// 详设：docs/rahi/vk_upload_detailed_design.md v1.0 §8 单元测试清单
// 关键档位口径：本机无 Vulkan SDK——编译**不加** -DVKR_VULKAN_AVAILABLE，
// vk_upload.cpp 全部走 #else stub 段（vk_upload.cpp:169-195）；stub 档可测面 =
// 各函数 stub 返回值与防御口径（逐函数按 #else 段实际代码锚定，非臆测）。
//
// 编译（无 SDK 口径；vk 全部 stub 叶必须参与链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_vk_upload.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_vk_upload
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_vk_upload --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_vk_upload --per-case     # 逐用例隔离限时 30s/用例
//   [stress] 用例默认调试档；全量档加 -DSTRESS_SCALE=10 重编。
//
// ============================================================================
// 挂账登记（真实档：VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活）
// ============================================================================
// GAP-VKU-1 详设 §8「正常：Buffer/Texture 上传执行全链路；staging 复用命中；
//            GPU-R02 衔接执行验证」——真实档专属（vkCreateBuffer/vkMapMemory/
//            VK-3 执行面），stub 档结构性不可达，SDK 就绪后激活。
// GAP-VKU-2 详设 §8「边界：恰 16MB 块执行；行距非 4 对齐；复用池满载」——
//            同上，真实档专属（kBlockBytes/kBlockCount 块池行为），SDK 后激活。
// GAP-VKU-3 详设 §8「异常：池耗尽上抛（StagingExhausted）/DeviceLost 注入经
//            VK-3 链路」——stub 档 StagingAcquire/CopyRecord/TransferSubmit 恒
//            返回 kErrorRhiNotSupported，StagingExhausted(0x0003'000B)/
//            DeviceLost 路径不可达（见下方「stub 档与详设差异登记」③④），
//            SDK+注入面就绪后激活。
// GAP-VKU-4 详设 §8「并发：[Game] staging 写与 [Render] Copy 录制段流水无竞态」
//            ——真实档专属（staging mapped 写与 VK-3 录制并发），SDK 后激活。
// GAP-VKU-5 详设 §6「1GB/s 吞吐基准（M1）」——stub 无真实传输不可承载，归实现
//            侧基准（与 Null 档 upload 测试 注记-1 同口径），挂账。
//
// ============================================================================
// stub 档与详设差异登记（回传 module-implementer；格式=契约条款+实现行号）
// ============================================================================
// DIF-VKU-1（stub 档固有，非缺陷；真实档即消除）详设 §2「Staging_AcquireBlock:
//            0/超块尺寸拒绝、池耗尽 StagingExhausted」——stub 档 VkUpl_StagingAcquire
//            （vk_upload.cpp:179-181）不消费 sizeBytes、恒返回 kErrorRhiNotSupported；
//            真实档 0/超块 → InvalidParam（vk_upload.cpp:114-116）、池耗尽 →
//            StagingExhausted（vk_upload.cpp:123）。本文件按 stub 档实测行为断言，
//            真实档差异挂账 GAP-VKU-3。
// DIF-VKU-2（stub 档固有）详设 §5「dst/块账破坏 → 防御断言」——stub 档
//            VkUpl_CopyRecord（vk_upload.cpp:184-187）不触碰块账/KASSERT，悬亡
//            stagingBlock 票据同样恒返回 kErrorRhiNotSupported；真实档悬亡块
//            → DEBUG KASSERT + kErrorRhiInternalUnexpected（vk_upload.cpp:151-152）。
// DIF-VKU-3（stub 档固有）详设 §2「CopyRecord/TransferSubmit 经 VK-3 执行面」
//            ——stub 档不消费任何入参（vk_upload.cpp:184-191），VK-3 平级边在
//            stub 档零执行，本文件仅锚定返回值契约。
// 注：stub 档全部具名码为 kErrorRhiNotSupported=0x0001'0007（Core 通用段 required
//     缺失具名上报）——kErrorRhiStagingExhausted=0x0003'000B /
//     kErrorRhiInvalidHandle=0x0003'0006 在 stub 档不可达，仅作 static_assert
//     具名码冻结锚点（下方 ABI 锚点段）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <type_traits>

#include "../src/rahi/backends/vulkan/vk_upload.h"

using namespace engine::rahi;
namespace core = engine::core;

// ---- v1-frozen ABI 具名码冻结锚点（对照 include/rahi/rahi_abi.h，编译期定稿）----
static_assert(kErrorRhiStagingExhausted == 0x0003'000B,
              "StagingExhausted 具名码冻结（RAHI 段 000B，vk_upload §2 登记）");
static_assert(kErrorRhiInvalidHandle == 0x0003'0006,
              "InvalidHandle 具名码冻结（RAHI 段 0006）");
static_assert(kErrorRhiInternalUnexpected == 0x0003'000F,
              "结构性违约具名码冻结（RAHI 段 000F，块账破坏防御码）");
static_assert(kErrorRhiNotSupported == 0x0001'0007,
              "NotSupported 具名码冻结（Core 通用段 0007，stub 档全域特征码）");
static_assert(std::is_same_v<BackendEntityRef, u64>,
              "BackendEntityRef = u64 裸别名契约（0=null，无 .id/.IsValid 成员）");
static_assert(sizeof(BackendCmdBufferRef) == 8 && sizeof(BackendSemaphoreRef) == 8,
              "cb/sem 票据 8B 纯数值 id 契约");

#ifdef STRESS_SCALE
inline constexpr u32 kStressScale = static_cast<u32>(STRESS_SCALE);
#else
inline constexpr u32 kStressScale = 1u; // 调试档；全量档 -DSTRESS_SCALE=10 重编
#endif

namespace {

// ---- 测试 harness（stub 档：VkCtxView 零值视图即合法入参——stub 函数不消费
// 视图字段（vk_upload.cpp stub 段逐函数签名 `(const VkCtxView&, ...)`），无装配
// 依赖；不触碰抽象面/Null 后端，天然规避 DEF-RAHI-4 受阻断面）----
struct StubRig {
    VkCtxView ctx{}; // 零值视图（stub 档契约：全字段不消费）
};

} // namespace

// =============================================================================
// 正常场景（stub 档契约锚定：恒 NotSupported 拒绝面）
// =============================================================================

TEST_CASE("vk_upload/stub正常：Init → NotSupported 具名拒绝（stub 段唯一返回）",
          "[rahi][vk][vk_upload]") {
    StubRig rig;
    const core::ErrorCode r = Vk_Upload_Init(rig.ctx);
    REQUIRE(r == kErrorRhiNotSupported); // vk_upload.cpp:177——staging 块池 stub 档
    // 不构造（真实档 kErrorOk + 16 块预热，挂账 GAP-VKU-1）
    const core::ErrorCode shutdownGuard = kErrorRhiNotSupported;
    (void)shutdownGuard;
    Vk_Upload_Shutdown(rig.ctx); // stub 档 no-op（vk_upload.cpp:178）——零崩溃收口
}

TEST_CASE("vk_upload/stub正常：StagingAcquire 全域恒 NotSupported（0/超块/常规尺寸同域拒绝）",
          "[rahi][vk][vk_upload]") {
    StubRig rig;
    // stub 契约（DIF-VKU-1）：不消费 sizeBytes，全域 kErrorRhiNotSupported——
    // 真实档 0/超块 → InvalidParam、池耗尽 → StagingExhausted 的分支在 stub 档
    // 不可达，此处锚定 stub 档「恒失败」契约面
    const u64 sizes[] = {0ull, 1ull, 64ull, (1ull << 20), (1ull << 20) + 1,
                         (16ull << 20), (1ull << 40)};
    for (const u64 sz : sizes) {
        auto r = VkUpl_StagingAcquire(rig.ctx, sz);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorRhiNotSupported); // vk_upload.cpp:179-181
    }
}

TEST_CASE("vk_upload/stub正常：StagingPtr 恒 nullptr（blockId 0/合法域 1..16/越界全域）",
          "[rahi][vk][vk_upload]") {
    StubRig rig;
    // stub 契约：FindBlock 不编译进 stub 档，VkUpl_StagingPtr 直返 nullptr
    // （vk_upload.cpp:182）——映射指针悬亡语义（详设 §3.3）在 stub 档无载体
    const u64 ids[] = {0ull, 1ull, 8ull, 16ull, 17ull, (1ull << 32)};
    for (const u64 id : ids) {
        void* p = VkUpl_StagingPtr(rig.ctx, id);
        REQUIRE(p == nullptr);
    }
}

TEST_CASE("vk_upload/stub正常：StagingRelease 吞没任意票据零崩溃（0/越界/悬亡 id 防御面）",
          "[rahi][vk][vk_upload]") {
    StubRig rig;
    // stub 契约：no-op（vk_upload.cpp:183）——票据不消费，无可观测返回值；
    // 本用例锚定「任意票据安全吞没」防御面（无断言触发、无崩溃），块池复用
    // 守恒语义（详设 §3）真实档专属，挂账 GAP-VKU-2
    VkUpl_StagingRelease(rig.ctx, 0ull);
    VkUpl_StagingRelease(rig.ctx, 1ull);
    VkUpl_StagingRelease(rig.ctx, 17ull);
    VkUpl_StagingRelease(rig.ctx, (1ull << 40));
    REQUIRE(true); // 到达即防御面成立
}

// =============================================================================
// 异常场景（stub 档：VK-3 平级边零执行，悬亡票据不触发防御断言）
// =============================================================================

TEST_CASE("vk_upload/stub异常：CopyRecord 恒 NotSupported（悬亡 stagingBlock 不触发 DEBUG 断言路径）",
          "[rahi][vk][vk_upload]") {
    StubRig rig;
    // DIF-VKU-2：stub 档不解析块账（vk_upload.cpp:184-187），悬亡块票据走同一
    // NotSupported 返回；真实档悬亡块 → KASSERT + InternalUnexpected（0x0003'000F）
    // ——挂账 GAP-VKU-3
    UploadCopyRegion dead{};
    dead.stagingBlock = 999ull; // 合法域 1..16 之外
    dead.sizeBytes = 64;
    std::span<const UploadCopyRegion> regions(&dead, 1);
    auto r = VkUpl_CopyRecord(rig.ctx, BackendCmdBufferRef{1}, 0x1234ull, regions);
    REQUIRE(r.IsErr());
    REQUIRE(r.error == kErrorRhiNotSupported);

    auto rEmpty = VkUpl_CopyRecord(rig.ctx, BackendCmdBufferRef{0}, 0ull, {});
    REQUIRE(rEmpty.IsErr());
    REQUIRE(rEmpty.error == kErrorRhiNotSupported); // 空区域同域拒绝（stub 不消费 regions）
}

TEST_CASE("vk_upload/stub异常：TransferSubmit 恒 NotSupported（cb/sem 任意票据全域）",
          "[rahi][vk][vk_upload]") {
    StubRig rig;
    // stub 契约：GPU-R02 衔接执行在 stub 档零实现（vk_upload.cpp:188-191）
    auto r1 = VkUpl_TransferSubmit(rig.ctx, BackendCmdBufferRef{1}, BackendSemaphoreRef{1});
    REQUIRE(r1.IsErr());
    REQUIRE(r1.error == kErrorRhiNotSupported);
    auto r2 = VkUpl_TransferSubmit(rig.ctx, BackendCmdBufferRef{0}, BackendSemaphoreRef{0});
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorRhiNotSupported); // 零票据（悬亡域）同域拒绝
}

// =============================================================================
// [stress]（STRESS_SCALE 常量 + steady_clock 截止守卫）
// =============================================================================

TEST_CASE("vk_upload/[stress]：stub 面 Acquire/Ptr/Release/Submit 万级往返契约恒定",
          "[rahi][vk][vk_upload][stress]") {
    StubRig rig;
    constexpr u32 kRounds = 1000u; // × kStressScale 全量放大
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    u64 drift = 0;
    for (u32 i = 0; i < kRounds * kStressScale; ++i) {
        const u64 sz = 64ull + (i % 3);
        auto acq = VkUpl_StagingAcquire(rig.ctx, sz);
        if (!acq.IsErr() || acq.error != kErrorRhiNotSupported) {
            ++drift; // stub 契约漂移计数（恒 NotSupported 面）
        }
        if (VkUpl_StagingPtr(rig.ctx, (i % 20) + 1ull) != nullptr) {
            ++drift;
        }
        VkUpl_StagingRelease(rig.ctx, (i % 20) + 1ull);
        auto sub = VkUpl_TransferSubmit(rig.ctx, BackendCmdBufferRef{1}, BackendSemaphoreRef{1});
        if (!sub.IsErr() || sub.error != kErrorRhiNotSupported) {
            ++drift;
        }
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    REQUIRE(drift == 0); // 万级往返 stub 契约零漂移
}

// =============================================================================
// 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("vk_upload/并发：stub 面 Acquire/Submit 多线程并发调用无崩溃无契约漂移",
          "[rahi][vk][vk_upload][concurrent]") {
    StubRig rig;
    std::atomic<bool> ran{false};
    std::atomic<u64> drift{0};
    auto hammer = [&](std::chrono::steady_clock::time_point until) {
        while (std::chrono::steady_clock::now() < until) {
            auto acq = VkUpl_StagingAcquire(rig.ctx, 128);
            if (!acq.IsErr() || acq.error != kErrorRhiNotSupported) {
                drift.fetch_add(1, std::memory_order_relaxed);
            }
            auto sub = VkUpl_TransferSubmit(rig.ctx, BackendCmdBufferRef{1},
                                            BackendSemaphoreRef{1});
            if (!sub.IsErr() || sub.error != kErrorRhiNotSupported) {
                drift.fetch_add(1, std::memory_order_relaxed);
            }
            ran.store(true, std::memory_order_relaxed);
        }
    };
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    std::thread t1(hammer, until);
    std::thread t2(hammer, until);
    std::thread t3(hammer, until);
    t1.join();
    t2.join();
    t3.join();
    REQUIRE(ran.load());
    REQUIRE(drift.load() == 0); // stub 档无共享可变态（g_reg 不编译），并发零漂移
    // GAP-VKU-4 挂账：真实档 staging 写 × Copy 录制并发竞态面，SDK 后激活
}
