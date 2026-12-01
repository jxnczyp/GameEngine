// =============================================================================
// VK-4 Vulkan 交换链与呈现（vk_swapchain）叶单元测试——stub 档（2026-11-30 批 B）
// 详设：docs/rahi/vk_swapchain_detailed_design.md v1.1 §8 单元测试清单
// 关键档位口径：本机无 Vulkan SDK——编译**不加** -DVKR_VULKAN_AVAILABLE，
// vk_swapchain.cpp 全部走 #else stub 段（vk_swapchain.cpp:327-354）；stub 档
// 可测面 = 各函数 stub 返回值与防御口径（逐函数按 #else 段实际代码锚定，
// 非臆测）。抽象面 RAHI-6 状态机（PresentRaw 消费）归 abstract swapchain 叶
// 测试（test_swapchain.cpp），本文件不重复承载。
//
// 编译（无 SDK 口径；vk 全部 stub 叶必须参与链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_vk_swapchain.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_vk_swapchain
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_vk_swapchain --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_vk_swapchain --per-case     # 逐用例隔离限时 30s/用例
//   [stress] 用例默认调试档；全量档加 -DSTRESS_SCALE=10 重编。
//
// ============================================================================
// 挂账登记（真实档：VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活）
// ============================================================================
// GAP-VKS-1 详设 §8「正常：创建→Acquire→Present→重建→登记刷新全链路；images
//            列表与 imageIndex 环配平」——真实档专属（vkCreateSwapchainKHR/
//            vkAcquireNextImageKHR/vkQueuePresentKHR，vk_swapchain.cpp:87-323），
//            stub 档结构性不可达，SDK 就绪后激活。
// GAP-VKS-2 详设 §8「边界：Outdated 恰在 Acquire 前后两时点注入；present 配对
//            sem 缺失拒绝；最小/最大 imageCount」——真实档注入面（VkResult
//            mock/验证层），stub 档不可达，SDK+注入面就绪后激活。
// GAP-VKS-3 详设 §8「异常：SurfaceLost 注入 → 原始码透传且无处置痕迹；
//            DeviceLost 透传；重建中在途 image 访问防护」——stub 档全域
//            kErrorRhiNotSupported / PresentRaw::Ok（见 DIF-VKS-1/2/3），
//            SurfaceLost/DeviceLost 透传分支不可达，SDK 后激活。
// GAP-VKS-4 详设 §8「并发：Present/Acquire 跨线程 DEBUG 断言；Surface_Create
//            （[Game]）与帧路径隔离」——真实档断言面 stub 档不存在，SDK 后
//            激活；本文件仅承载 stub 档多线程无崩溃面。
// GAP-VKS-5 详设 §6「resize 风暴 1000 次重建回归（执行侧）；iOS 前后台模拟」
//            ——真实档专属，SDK 后激活。
//
// ============================================================================
// stub 档与详设差异登记（回传 module-implementer；格式=契约条款+实现行号）
// ============================================================================
// DIF-VKS-1（stub 档固有，非缺陷）详设 §5「Recreate 执行失败 = 原始错误上抛；
//            Acquire 悬亡 swapchain → SurfaceLost」——stub 档 VkSwp_Create/
//            VkSwp_Recreate/VkSwp_Acquire（vk_swapchain.cpp:335-344）恒返回
//            kErrorRhiNotSupported：悬亡 ref（id=0/越界）不命中真实档
//            kErrorRhiSurfaceLost(0x0003'0004) 映射分支（vk_swapchain.cpp:237/254）
//            ——stub 档仅锚定 NotSupported 拒绝面，SurfaceLost 透传挂账 GAP-VKS-3。
// DIF-VKS-2（stub 档固有）详设 §2「Present_Execute → 原始结果码透传」——stub 档
//            VkSwp_Present（vk_swapchain.cpp:345-347）**恒返回 PresentRaw::Ok**：
//            悬亡 ref（真实档 → PresentRaw::SurfaceLost，vk_swapchain.cpp:283-285）
//            在 stub 档不产生原始码差异。⚠ 此为 stub 档与本叶真实档行为偏差
//            最显著处（其余 stub 函数均为恒 NotSupported 拒绝面，本函数为恒
//            成功面）——真实档激活时本用例断言须随挂账清单翻转（GAP-VKS-3）。
// DIF-VKS-3（stub 档固有）详设 §2「Images_Get → span<EntityRef>」——stub 档
//            VkSwp_ImagesGet（vk_swapchain.cpp:348-350）恒空 span；VKS-1 路线③
//            门面中转注册协作在 stub 档零执行，挂账 GAP-VKS-1。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <span>
#include <thread>

#include "../src/rahi/backends/vulkan/vk_swapchain.h"

using namespace engine::rahi;
namespace core = engine::core;

// ---- v1-frozen ABI 布局/具名码冻结锚点（对照 include/rahi/rahi_abi.h，编译期定稿）----
static_assert(kErrorRhiSurfaceLost == 0x0003'0004,
              "SurfaceLost 具名码冻结（RAHI 段 0004，vk_swapchain §5 原始结果列）");
static_assert(kErrorRhiDeviceLost == 0x0003'0001,
              "DeviceLost 具名码冻结（RAHI 段 0001，Acquire 兜底透传码）");
static_assert(kErrorRhiNotSupported == 0x0001'0007,
              "NotSupported 具名码冻结（Core 通用段 0007，stub 档全域特征码）");
static_assert(static_cast<u8>(PresentRaw::Ok) == 0 && static_cast<u8>(PresentRaw::DeviceLost) == 3,
              "PresentRaw v1-frozen 四值序（GPU-R06 原始结果透传面，与 test_swapchain 同锚）");
static_assert(sizeof(BackendSwapchainRef) == 8 && sizeof(BackendSemaphoreRef) == 8,
              "swapchain/sem 票据 8B 纯数值 id 契约");
static_assert(sizeof(BackendEntityRef) == 8, "images EntityRef 8B 纯数值契约");

#ifdef STRESS_SCALE
inline constexpr u32 kStressScale = static_cast<u32>(STRESS_SCALE);
#else
inline constexpr u32 kStressScale = 1u; // 调试档；全量档 -DSTRESS_SCALE=10 重编
#endif

namespace {

// ---- 测试 harness（stub 档：VkCtxView 零值视图即合法入参——stub 函数不消费
// 视图字段；无装配依赖，不触碰抽象面/RAHI-6 状态机）----
struct StubRig {
    VkCtxView ctx{};
};

} // namespace

// =============================================================================
// 正常场景（stub 档契约锚定）
// =============================================================================

TEST_CASE("vk_swapchain/stub正常：Create → NotSupported 具名拒绝（任意窗口/尺寸全域）",
          "[rahi][vk][vk_swapchain]") {
    StubRig rig;
    // stub 契约：surface/swapchain 创建不执行（vk_swapchain.cpp:335-337）；
    // 真实档 surface 失败映射 SurfaceLost（vk_swapchain.cpp:79）stub 档不可达，
    // 挂账 GAP-VKS-3
    auto r1 = VkSwp_Create(rig.ctx, core::OpaqueHandle{}, 1280u, 720u);
    REQUIRE(r1.IsErr());
    REQUIRE(r1.error == kErrorRhiNotSupported);
    auto r2 = VkSwp_Create(rig.ctx, core::OpaqueHandle{}, 0u, 0u); // 零尺寸同域拒绝
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorRhiNotSupported);
}

TEST_CASE("vk_swapchain/stub正常：Recreate → NotSupported（悬亡 ref 不触发真实档 SurfaceLost 映射）",
          "[rahi][vk][vk_swapchain]") {
    StubRig rig;
    // DIF-VKS-1：stub 档不解析 ref（vk_swapchain.cpp:338-340），悬亡票据与
    // 任意票据同域 NotSupported；真实档悬亡 → SurfaceLost（vk_swapchain.cpp:237）
    auto r1 = VkSwp_Recreate(rig.ctx, BackendSwapchainRef{0}, 800u, 600u);
    REQUIRE(r1.IsErr());
    REQUIRE(r1.error == kErrorRhiNotSupported);
    auto r2 = VkSwp_Recreate(rig.ctx, BackendSwapchainRef{3}, 800u, 600u);
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorRhiNotSupported);
}

TEST_CASE("vk_swapchain/stub正常：Acquire → NotSupported（ref 0/悬亡全域；sem 票据不消费）",
          "[rahi][vk][vk_swapchain]") {
    StubRig rig;
    // stub 契约：vkAcquireNextImageKHR 不执行（vk_swapchain.cpp:342-344）；
    // 真实档 OutOfDate/SurfaceLost/DeviceLost 原始结果映射（vk_swapchain.cpp:268-277）
    // stub 档不可达，挂账 GAP-VKS-2/3
    auto r1 = VkSwp_Acquire(rig.ctx, BackendSwapchainRef{0}, BackendSemaphoreRef{1});
    REQUIRE(r1.IsErr());
    REQUIRE(r1.error == kErrorRhiNotSupported);
    auto r2 = VkSwp_Acquire(rig.ctx, BackendSwapchainRef{2}, BackendSemaphoreRef{0});
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorRhiNotSupported);
}

TEST_CASE("vk_swapchain/stub正常：ImagesGet 恒空 span（VKS-1 路线③ stub 档零执行）",
          "[rahi][vk][vk_swapchain]") {
    StubRig rig;
    // stub 契约（DIF-VKS-3）：恒空 span（vk_swapchain.cpp:348-350）；真实档
    // imageIds 列表供给 + 门面中转 RAHI-2 注册挂账 GAP-VKS-1
    const std::span<const BackendEntityRef> s0 = VkSwp_ImagesGet(rig.ctx, BackendSwapchainRef{0});
    REQUIRE(s0.empty());
    const std::span<const BackendEntityRef> s1 = VkSwp_ImagesGet(rig.ctx, BackendSwapchainRef{1});
    REQUIRE(s1.empty());
    REQUIRE(s1.size() == 0);
}

// =============================================================================
// 异常场景（stub 档防御口径锚定）
// =============================================================================

TEST_CASE("vk_swapchain/stub异常：Destroy 吞没任意 ref 零崩溃（0/悬亡/重复销毁）",
          "[rahi][vk][vk_swapchain]") {
    StubRig rig;
    // stub 契约：no-op（vk_swapchain.cpp:341）——无实体记录可查（Find 不编译进
    // stub 档），任意票据安全吞没；真实档悬亡销毁静默返回（vk_swapchain.cpp:243-248）
    VkSwp_Destroy(rig.ctx, BackendSwapchainRef{0});
    VkSwp_Destroy(rig.ctx, BackendSwapchainRef{1});
    VkSwp_Destroy(rig.ctx, BackendSwapchainRef{1}); // 双重销毁同域吞没
    REQUIRE(true); // 到达即防御面成立
}

TEST_CASE("vk_swapchain/stub异常：Present 恒 PresentRaw::Ok（悬亡 ref 无 SurfaceLost 原始码）",
          "[rahi][vk][vk_swapchain]") {
    StubRig rig;
    // ⚠ DIF-VKS-2（stub 档恒成功面）：stub 契约直返 Ok（vk_swapchain.cpp:345-347）
    // ——悬亡 ref/越界 imageIndex/零 sem 全域同值；真实档悬亡 ref → SurfaceLost
    // 原始码（vk_swapchain.cpp:283-285，GPU-R06 透传面），stub 档不产生——
    // 本断言锚定 stub 档实测行为，真实档激活时随 GAP-VKS-3 翻转
    const PresentRaw p1 = VkSwp_Present(rig.ctx, BackendSwapchainRef{0}, 0u, BackendSemaphoreRef{0});
    REQUIRE(p1 == PresentRaw::Ok);
    const PresentRaw p2 = VkSwp_Present(rig.ctx, BackendSwapchainRef{2}, 3u, BackendSemaphoreRef{1});
    REQUIRE(p2 == PresentRaw::Ok);
    const PresentRaw p3 = VkSwp_Present(rig.ctx, BackendSwapchainRef{9}, 99u, BackendSemaphoreRef{9});
    REQUIRE(p3 == PresentRaw::Ok); // ref/imageIndex/sem 全越界域同值（stub 不消费入参）
}

// =============================================================================
// [stress]（STRESS_SCALE 常量 + steady_clock 截止守卫）
// =============================================================================

TEST_CASE("vk_swapchain/[stress]：stub 面 Create/Acquire/Present/Recreate 万级往返契约恒定",
          "[rahi][vk][vk_swapchain][stress]") {
    StubRig rig;
    constexpr u32 kRounds = 1000u; // × kStressScale 全量放大（详设 §6 千级重建口径
                                   // 的 stub 档等价面）
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    u64 drift = 0;
    for (u32 i = 0; i < kRounds * kStressScale; ++i) {
        auto created = VkSwp_Create(rig.ctx, core::OpaqueHandle{}, 1280u, 720u);
        if (!created.IsErr() || created.error != kErrorRhiNotSupported) {
            ++drift;
        }
        auto acquired = VkSwp_Acquire(rig.ctx, BackendSwapchainRef{1}, BackendSemaphoreRef{1});
        if (!acquired.IsErr() || acquired.error != kErrorRhiNotSupported) {
            ++drift;
        }
        if (VkSwp_Present(rig.ctx, BackendSwapchainRef{1}, i % 8u, BackendSemaphoreRef{1}) !=
            PresentRaw::Ok) {
            ++drift; // stub 恒 Ok 契约漂移计数（DIF-VKS-2）
        }
        auto recreated = VkSwp_Recreate(rig.ctx, BackendSwapchainRef{1}, 800u, 600u);
        if (!recreated.IsErr() || recreated.error != kErrorRhiNotSupported) {
            ++drift;
        }
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    REQUIRE(drift == 0); // 万级往返 stub 契约零漂移（真实档 1000 次重建无泄漏挂账 GAP-VKS-5）
}

// =============================================================================
// 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("vk_swapchain/并发：stub 面 Acquire/Present/ImagesGet 多线程并发无崩溃无契约漂移",
          "[rahi][vk][vk_swapchain][concurrent]") {
    StubRig rig;
    std::atomic<bool> ran{false};
    std::atomic<u64> drift{0};
    auto hammer = [&](std::chrono::steady_clock::time_point until) {
        u64 local = 0;
        while (std::chrono::steady_clock::now() < until) {
            auto acquired = VkSwp_Acquire(rig.ctx, BackendSwapchainRef{1}, BackendSemaphoreRef{1});
            if (!acquired.IsErr() || acquired.error != kErrorRhiNotSupported) {
                ++local;
            }
            if (VkSwp_Present(rig.ctx, BackendSwapchainRef{1}, 0u, BackendSemaphoreRef{1}) !=
                PresentRaw::Ok) {
                ++local;
            }
            if (!VkSwp_ImagesGet(rig.ctx, BackendSwapchainRef{1}).empty()) {
                ++local;
            }
            ran.store(true, std::memory_order_relaxed);
        }
        drift.fetch_add(local, std::memory_order_relaxed);
    };
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    std::thread t1(hammer, until); // 模拟 [Render] 帧路径线程
    std::thread t2(hammer, until);
    std::thread t3(hammer, until);
    t1.join();
    t2.join();
    t3.join();
    REQUIRE(ran.load());
    REQUIRE(drift.load() == 0); // stub 档无共享可变态（g_sc 不编译），并发零漂移
    // GAP-VKS-4 挂账：真实档 Present/Acquire 跨线程 DEBUG 断言面，SDK 后激活
}
