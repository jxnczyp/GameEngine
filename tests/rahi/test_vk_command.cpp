// =============================================================================
// VK-3 Vulkan 命令与同步（vk_command）叶单元测试——stub 档（无 Vulkan SDK 编译口径）
// 详设 docs/rahi/vk_command_detailed_design.md（v1.0 §8 单元测试清单）；
// 簇批 vk_* 批 A（vk_device / vk_command / vk_resource），叶 vk_command。
//
// 【档位口径（强制）】本机无 Vulkan SDK：编译**不加** -DVKR_VULKAN_AVAILABLE，
// vk_command.cpp 走 #else stub 段（vk_command.cpp:587 起）。stub 档可测面 = 本文件
// 全部范围：Vk_Command_Init 具名拒绝 / VkCmd_Acquire 恒 null / Record 面防御 no-op /
// Submit·UploadCopy·TransferSubmit 恒 NotSupported / fence·semaphore 原语 stub 口径 /
// TimestampRawRead 恒 0 / 具名错误码 ABI 锚点。真实档行为测试见文件尾挂账。
//
// 契约锚点：vk_command 详设 §2（门面承接签名）/ §4.2 每帧主循环 / §5 失败映射 /
//           §8 清单；src/rahi/rahi_backend.h（IBackend Cmd_* 落点）；
//           include/rahi/rahi_abi.h §2.2 错误码冻结值。
//
// 被测头（只读禁改）：internal 面（本叶零对外公共 API，全部经 VK-1 门面承接）经
//           相对路径 "../src/rahi/backends/vulkan/vk_command.h"（vk_common.h 零 SDK
//           依赖，stub 档头链可编译——vk_command.cpp:587 登记同源）。
//
// 编译（无 SDK 口径：不加 -DVKR_VULKAN_AVAILABLE，vk_* 六叶为 stub 一起链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_vk_command.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_vk_command
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_vk_command --order decl   # 整进程限时 60s（TIMEOUT）
//   bash tools/run_test.sh ./test_vk_command --per-case     # 逐用例隔离限时 30s/用例
//   （本文件用例互相独立：stub 全局态仅 Init 收敛一次，无跨用例顺序依赖。）
//
// 【真实档登记挂账】VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活。
//   激活条件：本机安装 Vulkan SDK（vulkan/vulkan.h 可达）+ 编译命令追加
//   -DVKR_VULKAN_AVAILABLE + 同一 clang++ 命令行重编本文件。激活后须补测：
//   VKC-ACC-1 三队列录制提交执行全链路（详设 §8 正常行）
//   VKC-ACC-2 GPU-R02 跨队列 sem 衔接执行（详设 §8 正常行）
//   VKC-ACC-3 fence 回收配平（详设 §8 正常行）
//   VKC-ACC-4 悬亡 CB → kErrorRhiInvalidHandle(0x0003'0006)（vk_command.cpp:388-390
//             真实档 FindCb 分支；stub 档恒 NotSupported 不可区分——见 GAP-VKC-1）
//   VKC-ACC-5 跨帧缓存 DEBUG 断言（父 §3.3 禁令；独立 RAHI_TEST_ASSERT_TRAP 编译段）
//   VKC-ACC-6 Shared 退化跨族 semaphore no-op 执行验证（详设 §5.4）
//   VKC-ACC-7 ≤16 CB 满载 / query pool 满载（详设 §8 边界行）
//   （文件尾挂账用例以 SKIP 占位，真实档编译后可见。）
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   GAP-VKC-1（挂账，非 stub 缺陷）派发口径「悬亡 CB 返 kErrorRhiInvalidHandle」
//          属真实档行为（vk_command.cpp:389 Submit / :527 UploadCopy / :568
//          TransferSubmit 的 FindCb 失败分支）；stub 段（vk_command.cpp:587-644）
//          对一切入参恒返 kErrorRhiNotSupported，stub 档无法覆盖，挂 VKC-ACC-4。
//   GAP-VKC-2（挂账）Record 面悬亡 ref 防御：真实档 FindCb no-op 静默（非返回值
//          通道），stub 档恒 no-op——两档行为可观测面一致（不崩溃），但真实档
//          vkCmd* 直译执行路径需 SDK 档补验，挂 VKC-ACC-4/5。
//   GAP-VKC-3（挂账）VKC-ACC-6/7 详设 §8 边界/并发行 stub 档不可构造，回传。
//   观察项-OBS1（非 stub 档缺陷，回传核验）真实档 VkCmd_Submit（vk_command.cpp:412）
//          对 fence.id 无 0/上界校验（`g_reg.fences[fence.id - 1]` 直接索引），
//          依赖 RAHI-4 前置 fence 绑定校验（rahi_backend.h:117 注记自洽）——
//          建议实现侧补 DEBUG 断言锚（KASSERT）后回传确认口径。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include "rahi/rahi.hpp"

// internal 面（本叶唯一可测面；相对路径先例 = tests/rahi/test_device.cpp:68）
#include "../src/rahi/backends/vulkan/vk_command.h"

using namespace engine::rahi;

namespace {

// ---- v1-frozen ABI 具名错误码锚点（对照 include/rahi/rahi_abi.h §2.2，编译期定稿）--
static_assert(kErrorRhiDeviceLost == 0x0003'0001,
              "kErrorRhiDeviceLost 契约：0x0003'0001（vkQueueSubmit 失败映射，详设 §5）");
static_assert(kErrorRhiInvalidHandle == 0x0003'0006,
              "kErrorRhiInvalidHandle 契约：0x0003'0006（真实档悬亡 CB 具名码，VKC-ACC-4）");
static_assert(kErrorRhiInvalidFence == 0x0003'0007,
              "kErrorRhiInvalidFence 契约：0x0003'0007（真实档悬亡 fence 具名码）");
static_assert(kErrorRhiNotImplemented == 0x0003'000A,
              "kErrorRhiNotImplemented 契约：0x0003'000A 分发表未登记");
static_assert(kErrorRhiNotSupported == 0x0001'0007,
              "kErrorRhiNotSupported 契约：0x0001'0007（stub 段具名拒绝码）");
static_assert(kErrorRhiInvalidParam == 0x0001'0002,
              "kErrorRhiInvalidParam 契约：0x0001'0002 通用段镜像");

// ---- [stress] 规模常量（调试档千级；全量档 -DSTRESS_SCALE=10 重编）------------
#ifndef STRESS_SCALE
#define STRESS_SCALE 1
#endif
inline constexpr u32 kStressRounds = 1000u * static_cast<u32>(STRESS_SCALE);

// stub 档全零上下文（stub 实现不消费内容；显式默认构造守卫 u64 编码契约）
const VkCtxView kStubCtx{};

} // namespace

// =============================================================================
// 正常场景（stub 档唯一可测面）
// =============================================================================

TEST_CASE("vk_command/stub：Vk_Command_Init 恒 NotSupported 具名拒绝（stub 档装配入口）",
          "[rahi][vk_command]") {
    // 契约：stub 段（vk_command.cpp:595）任何上下文 → kErrorRhiNotSupported；
    // 幂等可重复（无状态残留）。
    REQUIRE(Vk_Command_Init(kStubCtx) == kErrorRhiNotSupported);
    REQUIRE(Vk_Command_Init(kStubCtx) == kErrorRhiNotSupported);
}

TEST_CASE("vk_command/stub：VkCmd_Acquire 恒 null 引用（BackendCmdBufferRef.id==0）",
          "[rahi][vk_command]") {
    // 契约：stub 段（vk_command.cpp:597）恒返 {}；索引型引用判空 = id==0 /
    // IsValid()==false（rahi_backend.h:22-25）。槽位/队列参数任意值均不外泄句柄。
    const BackendCmdBufferRef a = VkCmd_Acquire(kStubCtx, 0, QueueType::Graphics);
    REQUIRE(a.IsValid() == false);
    REQUIRE(a.id == 0);
    const BackendCmdBufferRef b = VkCmd_Acquire(kStubCtx, 2, QueueType::Transfer);
    REQUIRE(b.IsValid() == false);
}

TEST_CASE("vk_command/stub：全 Record 面悬亡/零值 ref 防御 no-op 不崩溃",
          "[rahi][vk_command]") {
    // 契约：stub 段 Record*（vk_command.cpp:598-619）一切入参恒 no-op；
    // 悬亡（id 越界形状）与零值 ref 均不得崩溃（句柄类 API 防御惯例）。
    const BackendCmdBufferRef dangling{1};   // id 非零但 stub 档无任何存活 CB
    const BackendCmdBufferRef nullRef{0};    // 0 = null

    VkCmd_Begin(kStubCtx, dangling);
    VkCmd_Begin(kStubCtx, nullRef);
    VkCmd_End(kStubCtx, dangling);
    VkCmd_End(kStubCtx, nullRef);
    VkCmd_Release(kStubCtx, dangling); // M6-EVO 弃用归还原语：stub no-op
    VkCmd_Release(kStubCtx, nullRef);

    BackendPipelineHandle pipe{0x1234}; // id 形状值（stub 不解析）
    VkCmd_RecordBindPipeline(kStubCtx, dangling, pipe);
    VkCmd_RecordBindPipeline(kStubCtx, nullRef, BackendPipelineHandle{});

    const BackendEntityRef fakeEntity = 0xABCDull; // u64 裸别名形状值（stub 不解析）
    const BackendEntityRef entities[2] = {fakeEntity, 0};
    VkCmd_RecordBindVertexBuffers(kStubCtx, dangling, std::span<const BackendEntityRef>(entities));
    VkCmd_RecordBindVertexBuffers(kStubCtx, nullRef, {});
    VkCmd_RecordBindIndexBuffer(kStubCtx, dangling, fakeEntity, 0);
    VkCmd_RecordSetViewport(kStubCtx, dangling, Rect{0, 0, 8, 8});
    VkCmd_RecordSetScissor(kStubCtx, dangling, Rect{0, 0, 8, 8});
    VkCmd_RecordDraw(kStubCtx, dangling, 3, 1, 0, 0);
    VkCmd_RecordDrawIndexed(kStubCtx, dangling, 3, 1, 0, 0, 0);
    VkCmd_RecordBindResources(kStubCtx, dangling, {});
    VkCmd_RecordCopyBuffer(kStubCtx, dangling, fakeEntity, fakeEntity, 0, 0, 16);
    VkCmd_RecordCopyTexture(kStubCtx, dangling, fakeEntity, fakeEntity);
    BarrierDesc barrier{};
    VkCmd_RecordBarrier(kStubCtx, dangling, barrier, 0);        // 全局内存屏障形状
    VkCmd_RecordBarrier(kStubCtx, dangling, barrier, fakeEntity); // 图像屏障形状
    VkCmd_RecordTimestamp(kStubCtx, dangling, 0x1234);
    VkCmd_RecordDebugLabel(kStubCtx, dangling, "stub-label");
    VkCmd_RecordDebugLabel(kStubCtx, dangling, "");
    const u8 pushData[4] = {1, 2, 3, 4};
    VkCmd_RecordPushConstants(kStubCtx, dangling, std::span<const u8>(pushData), 0);
    REQUIRE(true); // 到此未崩溃即防御口径达成
}

TEST_CASE("vk_command/stub：VkCmd_Submit 恒 NotSupported（stub 档不区分悬亡 CB——GAP-VKC-1）",
          "[rahi][vk_command]") {
    // 契约锚定（逐函数读代码，vk_command.cpp:620-624）：stub 段对一切入参恒返
    // kErrorRhiNotSupported。真实档「悬亡 CB → kErrorRhiInvalidHandle(0x0003'0006)」
    // （vk_command.cpp:388-390）stub 档不可达，挂账 VKC-ACC-4（文件头 GAP-VKC-1）。
    const BackendCmdBufferRef dangling{1};
    const BackendSemaphoreRef sems[1] = {BackendSemaphoreRef{}};
    auto r1 = VkCmd_Submit(kStubCtx, dangling, {}, {}, BackendFenceRef{});
    REQUIRE(r1.IsErr());
    REQUIRE(r1.error == kErrorRhiNotSupported);
    auto r2 = VkCmd_Submit(kStubCtx, BackendCmdBufferRef{},
                           std::span<const BackendSemaphoreRef>(sems),
                           std::span<const BackendSemaphoreRef>(sems), BackendFenceRef{1});
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorRhiNotSupported);
}

TEST_CASE("vk_command/stub：fence/semaphore 原语 stub 口径（创建恒 null / 等待拒绝 / 查询 false）",
          "[rahi][vk_command]") {
    // 契约锚定（vk_command.cpp:625-633）：FenceCreate/SemaphoreCreate 恒 {}；
    // FenceWait 恒 kErrorRhiNotSupported；FenceIsSignaled 恒 false；
    // FenceDestroy/FenceReset/SemaphoreDestroy 恒 no-op 不崩溃。
    const BackendFenceRef fence = VkCmd_FenceCreate(kStubCtx, 0);
    REQUIRE(fence.IsValid() == false);
    REQUIRE(VkCmd_FenceWait(kStubCtx, fence, 0) == kErrorRhiNotSupported);
    REQUIRE(VkCmd_FenceWait(kStubCtx, BackendFenceRef{1}, 1000000ull) == kErrorRhiNotSupported);
    REQUIRE(VkCmd_FenceIsSignaled(kStubCtx, fence) == false);
    REQUIRE(VkCmd_FenceIsSignaled(kStubCtx, BackendFenceRef{1}) == false);
    VkCmd_FenceReset(kStubCtx, BackendFenceRef{1}); // no-op 不崩溃
    VkCmd_FenceDestroy(kStubCtx, BackendFenceRef{1});
    VkCmd_FenceDestroy(kStubCtx, BackendFenceRef{});

    const BackendSemaphoreRef sem = VkCmd_SemaphoreCreate(kStubCtx, 0);
    REQUIRE(sem.IsValid() == false);
    VkCmd_SemaphoreDestroy(kStubCtx, BackendSemaphoreRef{1}); // no-op 不崩溃
    VkCmd_SemaphoreDestroy(kStubCtx, sem);
}

TEST_CASE("vk_command/stub：VkCmd_TimestampRawRead 恒 0（V-1 供给 stub 档零计数）",
          "[rahi][vk_command]") {
    // 契约：V-1 仅供给不上报（详设 §1.2）；stub 档零 query 游标 → 恒 0
    // （vk_command.cpp:634）。重复读取幂等。
    REQUIRE(VkCmd_TimestampRawRead(kStubCtx) == 0ull);
    REQUIRE(VkCmd_TimestampRawRead(kStubCtx) == 0ull);
}

TEST_CASE("vk_command/stub：VK-6 消费面 UploadCopy/TransferSubmit 恒 NotSupported",
          "[rahi][vk_command]") {
    // 契约锚定（vk_command.cpp:635-642）：后端内唯一平级边 {VK-6→VK-3} 执行面
    // stub 档具名拒绝；悬亡 CB 与零 dst 实体均不越权返回 Ok。
    const BackendCmdBufferRef dangling{1};
    REQUIRE(VkCmd_UploadCopy(kStubCtx, dangling, 0, {}) == kErrorRhiNotSupported);
    auto r = VkCmd_TransferSubmit(kStubCtx, dangling, BackendSemaphoreRef{});
    REQUIRE(r.IsErr());
    REQUIRE(r.error == kErrorRhiNotSupported);
}

TEST_CASE("vk_command/stub：Vk_Command_Shutdown 未装配态 no-op 幂等",
          "[rahi][vk_command]") {
    // 契约：stub 段（vk_command.cpp:596）Shutdown 恒 no-op；重复调用不崩溃，
    // 不产生可观测状态（无池/原语对象可残留）。
    Vk_Command_Shutdown(kStubCtx);
    Vk_Command_Shutdown(kStubCtx);
    REQUIRE(VkCmd_TimestampRawRead(kStubCtx) == 0ull); // 零残留旁证
}

// =============================================================================
// 压力 / 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("vk_command/[stress]：stub 面千级 Acquire/Submit/FenceWait 往返恒拒绝 + 截止守卫",
          "[rahi][vk_command][stress]") {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    const auto t0 = std::chrono::steady_clock::now();
    for (u32 i = 0; i < kStressRounds; ++i) {
        const BackendCmdBufferRef cb = VkCmd_Acquire(kStubCtx, i % 3, QueueType::Graphics);
        REQUIRE(cb.IsValid() == false);
        auto r = VkCmd_Submit(kStubCtx, cb, {}, {}, BackendFenceRef{});
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorRhiNotSupported);
        REQUIRE(VkCmd_FenceWait(kStubCtx, BackendFenceRef{}, 0) == kErrorRhiNotSupported);
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    REQUIRE(elapsed < std::chrono::seconds(10)); // 时间上限断言（超时即失败）
}

TEST_CASE("vk_command/并发：stub 面多线程并发 Acquire/Timestamp/原语查询无竞态",
          "[rahi][vk_command][concurrent]") {
    constexpr auto kDeadline = std::chrono::milliseconds(300);
    std::atomic<bool> mismatch{false};
    std::atomic<bool> ran{false};
    auto reader = [&](std::chrono::steady_clock::time_point until) {
        while (std::chrono::steady_clock::now() < until) {
            const BackendCmdBufferRef cb = VkCmd_Acquire(kStubCtx, 0, QueueType::Graphics);
            if (cb.IsValid()) {
                mismatch.store(true, std::memory_order_relaxed);
            }
            if (VkCmd_TimestampRawRead(kStubCtx) != 0ull) {
                mismatch.store(true, std::memory_order_relaxed);
            }
            if (VkCmd_FenceIsSignaled(kStubCtx, BackendFenceRef{1})) {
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

TEST_CASE("vk_command/挂账：VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活",
          "[rahi][vk_command][pending]") {
#if defined(VKR_VULKAN_AVAILABLE)
    SKIP("真实档已编译：stub 断言不适用；VKC-ACC-1~7 行为测试随 SDK 就绪激活（激活条件见文件头）");
#else
    // stub 档守门：确认当前确为 stub 编译档（挂账用例不误报绿色）
    REQUIRE(Vk_Command_Init(kStubCtx) == kErrorRhiNotSupported);
#endif
}
