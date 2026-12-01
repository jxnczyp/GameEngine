// =============================================================================
// VK-5 Vulkan 管线与绑定（vk_pipeline）叶单元测试——stub 档（2026-11-30 批 B）
// 详设：docs/rahi/vk_pipeline_detailed_design.md v1.0 §8 单元测试清单
// 关键档位口径：本机无 Vulkan SDK（glslc/spirv 工具链缺位）——编译**不加**
// -DVKR_VULKAN_AVAILABLE，vk_pipeline.cpp 全部走 #else stub 段
// （vk_pipeline.cpp:311-331）；stub 档可测面 = 各函数 stub 返回值与防御口径
// （逐函数按 #else 段实际代码锚定，非臆测）。
//
// 编译（无 SDK 口径；vk 全部 stub 叶必须参与链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_vk_pipeline.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_vk_pipeline
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_vk_pipeline --order decl   # 整进程限时 60s
//   bash tools/run_test.sh ./test_vk_pipeline --per-case     # 逐用例隔离限时 30s/用例
//   [stress] 用例默认调试档；全量档加 -DSTRESS_SCALE=10 重编。
//
// ============================================================================
// 挂账登记（真实档：VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活；
// shader 编译工具链 glslc/spirv 亦须就绪）
// ============================================================================
// GAP-VKP-1 详设 §8「正常：SPIR-V 消费→创建→Resolve→销毁全链路；layout/兼容表
//            正确组装」——真实档专属（vkCreateShaderModule/vkCreatePipelineLayout/
//            vkCreateGraphicsPipelines，vk_pipeline.cpp:121-272），stub 档结构性
//            不可达，SDK+shaderc 就绪后激活。
// GAP-VKP-2 详设 §8「异常：非法字节码早失败（InvalidBytecode）；创建失败日志
//            完整性（ShaderCompileFailed 含日志）」——stub 档 VkPlp_Create 不做
//            SPIR-V 魔数校验（见 DIF-VKP-1），两分支不可达；SDK 后激活。
// GAP-VKP-3 详设 §8「异常：悬亡 EntityRef 断言；resolve 期间销毁竞态防护」——
//            真实档 DEBUG KASSERT 面（vk_pipeline.cpp:277/288）stub 档不存在；
//            SDK 后激活。
// GAP-VKP-4 详设 §8「边界：blend×depth×topology 状态参数表抽样全覆盖；
//            PushConstants 恰达能力上限（128B）」——真实档专属（状态组装
//            参数表 vk_pipeline.cpp:139-193），stub 档不消费 desc，SDK 后激活。
// GAP-VKP-5 详设 §8「并发：[Game] 创建与 [Render] Resolve 并发（EntityRef 发布
//            后只读）；同帧多管线绑定」——真实档实体表并发面，SDK 后激活。
// GAP-VKP-6 详设 §8「合规：shader 编译/缓存持久化零实现扫描；VK-3 零直连扫描；
//            Profiler 零引用（V-1）」——合规扫描归主会话闸门，本文件不承载。
//
// ============================================================================
// stub 档与详设差异登记（回传 module-implementer；格式=契约条款+实现行号）
// ============================================================================
// DIF-VKP-1（stub 档固有，非缺陷）详设 §5「非法字节码 → InvalidBytecode 早失败」
//            ——stub 档 VkPlp_Create（vk_pipeline.cpp:321-323）不消费 desc、
//            恒返回 kErrorRhiNotSupported：合法魔数字节码与空/3 字节非法字节码
//            同域拒绝，kErrorRhiInvalidBytecode(0x0003'000D) 分支（真实档
//            vk_pipeline.cpp:124-129）stub 档不可达。
// DIF-VKP-2（stub 档固有）详设 §2「PushConstantsLayout_Get → LayoutSpec」——
//            stub 档 VkPlp_PushConstantsLayout（vk_pipeline.cpp:326）恒 false 且
//            不写 out 参数；真实档活实体写 {0, 128}（vk_pipeline.cpp:294-303，
//            kPushConstantsBytes 能力上限内保守段）。
// DIF-VKP-3（stub 档固有）详设 §9 R-ARB-3/VKP-1「BindShape_Register 占位登记
//            不实现」——stub 档返回 kErrorRhiNotSupported（vk_pipeline.cpp:327）；
//            真实档同名占位返回 kErrorOk（vk_pipeline.cpp:305-307，占位即受理
//            语义）。两档位返回值不一致已登记，落定 R-ARB-3 时收口。
// DIF-VKP-4（stub 档固有）详设 §5「EntityRef 悬亡（Resolve 阶段）→ DEBUG 断言/
//            Release 空 handle」——stub 档 VkPlp_Resolve（vk_pipeline.cpp:325）
//            对任意 ref（含悬亡）静默返回空 handle，无断言、无告警面。
// 注：kErrorRhiInvalidBytecode=0x0003'000D / kErrorRhiShaderCompileFailed=
//     0x0003'0003 在 stub 档不可达，仅作 static_assert 具名码冻结锚点。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <type_traits>

#include "../src/rahi/backends/vulkan/vk_pipeline.h"

using namespace engine::rahi;
namespace core = engine::core;

// ---- v1-frozen ABI 具名码/布局冻结锚点（对照 include/rahi/rahi_abi.h，编译期定稿）----
static_assert(kErrorRhiInvalidBytecode == 0x0003'000D,
              "InvalidBytecode 具名码冻结（RAHI 段 000D，vk_pipeline §2 登记）");
static_assert(kErrorRhiShaderCompileFailed == 0x0003'0003,
              "ShaderCompileFailed 具名码冻结（RAHI 段 0003，父 §5 表映射目标）");
static_assert(kErrorRhiInvalidHandle == 0x0003'0006,
              "InvalidHandle 具名码冻结（RAHI 段 0006，实体表耗尽码）");
static_assert(kErrorRhiNotSupported == 0x0001'0007,
              "NotSupported 具名码冻结（Core 通用段 0007，stub 档全域特征码）");
static_assert(std::is_same_v<BackendEntityRef, u64>,
              "BackendEntityRef = u64 裸别名契约（0=null，无 .id/.IsValid 成员——"
              "vk_pipeline §3「EntityRef 为纯数值」）");
static_assert(sizeof(BackendEntityRef) == 8, "EntityRef 8B 纯数值契约");
static_assert(sizeof(BackendPipelineHandle) == 8,
              "BindEntity_Resolve 产物 8B {id} 契约（vk_pipeline §2）");

#ifdef STRESS_SCALE
inline constexpr u32 kStressScale = static_cast<u32>(STRESS_SCALE);
#else
inline constexpr u32 kStressScale = 1u; // 调试档；全量档 -DSTRESS_SCALE=10 重编
#endif

namespace {

// ---- 测试 harness（stub 档：VkCtxView 零值视图即合法入参——stub 函数不消费
// 视图字段；无装配依赖，不触碰抽象面）----
struct StubRig {
    VkCtxView ctx{};
};

// 合法形态 SPIR-V 字节码（魔数 0x07230203 起头）——stub 档不消费（DIF-VKP-1），
// 真实档激活时即合法早失败对照基准（GAP-VKP-2）
constexpr u32 kSpirvMagicWords[] = {0x07230203u, 0x00010000u, 0x0008000Au, 0x00000005u};

} // namespace

// =============================================================================
// 正常场景（stub 档契约锚定：恒 NotSupported 拒绝面）
// =============================================================================

TEST_CASE("vk_pipeline/stub正常：Init → NotSupported 具名拒绝（实体表 stub 档不构造）",
          "[rahi][vk][vk_pipeline]") {
    StubRig rig;
    const core::ErrorCode r = Vk_Pipeline_Init(rig.ctx);
    REQUIRE(r == kErrorRhiNotSupported); // vk_pipeline.cpp:319
    // 真实档 kErrorOk + kPipelineSlots=2048 槽清零（vk_pipeline.cpp:102-108）
    // ——挂账 GAP-VKP-1
    Vk_Pipeline_Shutdown(rig.ctx); // stub 档 no-op（vk_pipeline.cpp:320）——零崩溃收口
}

TEST_CASE("vk_pipeline/stub正常：Create 全域恒 NotSupported（合法魔数/空/非法字节码同域拒绝）",
          "[rahi][vk][vk_pipeline]") {
    StubRig rig;
    { // 合法形态 SPIR-V（魔数起头）——stub 不做魔数校验（DIF-VKP-1），同域拒绝
        PipelineDesc ok{};
        ok.shaderBytecode = std::span<const u8>(reinterpret_cast<const u8*>(kSpirvMagicWords),
                                                sizeof(kSpirvMagicWords));
        auto r = VkPlp_Create(rig.ctx, ok);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorRhiNotSupported); // vk_pipeline.cpp:321-323
    }
    { // 空字节码——真实档 → InvalidBytecode 早失败（详设 §5；stub 档不可达，挂账 GAP-VKP-2）
        PipelineDesc empty{};
        auto r = VkPlp_Create(rig.ctx, empty);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorRhiNotSupported);
    }
    { // 非魔数短字节码（3 字节 < 4 字节下限）——真实档 InvalidBytecode 分支（挂账 GAP-VKP-2）
        const u8 junk[3] = {0xDE, 0xAD, 0xBE};
        PipelineDesc bad{};
        bad.shaderBytecode = std::span<const u8>(junk, sizeof(junk));
        auto r = VkPlp_Create(rig.ctx, bad);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorRhiNotSupported);
    }
    { // 非魔数 4B+ 字节码——真实档魔数校验失败分支（挂账 GAP-VKP-2）
        const u8 junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        PipelineDesc bad2{};
        bad2.shaderBytecode = std::span<const u8>(junk, sizeof(junk));
        auto r = VkPlp_Create(rig.ctx, bad2);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorRhiNotSupported);
    }
}

TEST_CASE("vk_pipeline/stub正常：Resolve 恒空 handle（ref 0/任意非零悬亡 ref 同域）",
          "[rahi][vk][vk_pipeline]") {
    StubRig rig;
    // stub 契约（DIF-VKP-4）：静态返回 BackendPipelineHandle{}（vk_pipeline.cpp:325），
    // 实体表不存在 → 任意 ref 均空 handle；真实档悬亡 ref DEBUG KASSERT 面
    // 不在场（挂账 GAP-VKP-3）
    const BackendPipelineHandle r0 = VkPlp_Resolve(rig.ctx, 0ull);
    REQUIRE(r0.id == 0);
    REQUIRE_FALSE(r0.IsValid());
    const BackendPipelineHandle rJunk = VkPlp_Resolve(rig.ctx, 0xCAFEBABEull);
    REQUIRE(rJunk.id == 0);
    REQUIRE_FALSE(rJunk.IsValid());
}

TEST_CASE("vk_pipeline/stub正常：PushConstantsLayout 恒 false 且不写 out 参数（哨兵守卫）",
          "[rahi][vk][vk_pipeline]") {
    StubRig rig;
    // stub 契约（DIF-VKP-2）：恒 false，out 参数零写入（vk_pipeline.cpp:326）——
    // 哨兵值不被扰动（真实档活实体写 {offset=0, size=128}，挂账 GAP-VKP-4）
    constexpr u32 kSentinel = 0xDEAD'BEEFu;
    u32 offset = kSentinel;
    u32 size = kSentinel;
    const bool ok = VkPlp_PushConstantsLayout(rig.ctx, 0x1234ull, offset, size);
    REQUIRE_FALSE(ok);
    REQUIRE(offset == kSentinel);
    REQUIRE(size == kSentinel);
}

// =============================================================================
// 异常场景（stub 档：防御断言面不在场，销毁/绑定占位防御口径锚定）
// =============================================================================

TEST_CASE("vk_pipeline/stub异常：Destroy 吞没任意 EntityRef 零崩溃（0/悬亡/重复销毁）",
          "[rahi][vk][vk_pipeline]") {
    StubRig rig;
    // stub 契约：no-op（vk_pipeline.cpp:324）——悬亡/双重销毁不触发真实档
    // DEBUG KASSERT（vk_pipeline.cpp:277，挂账 GAP-VKP-3）；锚定「任意票据
    // 安全吞没」防御面
    VkPlp_Destroy(rig.ctx, 0ull);
    VkPlp_Destroy(rig.ctx, 0xDEADull);
    VkPlp_Destroy(rig.ctx, 0xDEADull); // 双重销毁同域吞没
    REQUIRE(true); // 到达即防御面成立
}

TEST_CASE("vk_pipeline/stub异常：BindShapeRegister → NotSupported（R-ARB-3 占位 stub 档口径）",
          "[rahi][vk][vk_pipeline]") {
    StubRig rig;
    // DIF-VKP-3：stub 档具名拒绝（vk_pipeline.cpp:327）；真实档同名占位返回
    // kErrorOk（vk_pipeline.cpp:305-307）——两档位差异已登记，R-ARB-3 落定时收口
    const core::ErrorCode r = VkPlp_BindShapeRegister(rig.ctx, 0u);
    REQUIRE(r == kErrorRhiNotSupported);
    const core::ErrorCode r2 = VkPlp_BindShapeRegister(rig.ctx, 7u);
    REQUIRE(r2 == kErrorRhiNotSupported); // shape 值不消费
}

// =============================================================================
// [stress]（STRESS_SCALE 常量 + steady_clock 截止守卫）
// =============================================================================

TEST_CASE("vk_pipeline/[stress]：stub 面 Create/Resolve/Destroy 万级往返契约恒定",
          "[rahi][vk][vk_pipeline][stress]") {
    StubRig rig;
    constexpr u32 kRounds = 1000u; // × kStressScale 全量放大（详设 §6 千级口径）
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    u64 drift = 0;
    for (u32 i = 0; i < kRounds * kStressScale; ++i) {
        PipelineDesc desc{};
        desc.shaderBytecode = std::span<const u8>(reinterpret_cast<const u8*>(kSpirvMagicWords),
                                                  sizeof(kSpirvMagicWords));
        auto created = VkPlp_Create(rig.ctx, desc);
        if (!created.IsErr() || created.error != kErrorRhiNotSupported) {
            ++drift; // stub 契约漂移计数
        }
        const BackendPipelineHandle resolved = VkPlp_Resolve(rig.ctx, i + 1ull);
        if (resolved.IsValid()) {
            ++drift;
        }
        VkPlp_Destroy(rig.ctx, i + 1ull);
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    REQUIRE(drift == 0); // 万级往返 stub 契约零漂移（详设 §6「1000 次往返无泄漏」
                         // stub 档等价面：无实体表驻留）
}

// =============================================================================
// 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("vk_pipeline/并发：stub 面 Create/Resolve/Destroy 多线程并发无崩溃无契约漂移",
          "[rahi][vk][vk_pipeline][concurrent]") {
    StubRig rig;
    std::atomic<bool> ran{false};
    std::atomic<u64> drift{0};
    auto hammer = [&](std::chrono::steady_clock::time_point until) {
        u64 local = 0;
        while (std::chrono::steady_clock::now() < until) {
            PipelineDesc desc{};
            desc.shaderBytecode = std::span<const u8>(reinterpret_cast<const u8*>(kSpirvMagicWords),
                                                      sizeof(kSpirvMagicWords));
            auto created = VkPlp_Create(rig.ctx, desc);
            if (!created.IsErr() || created.error != kErrorRhiNotSupported) {
                ++local;
            }
            const BackendPipelineHandle resolved = VkPlp_Resolve(rig.ctx, 0x1234ull);
            if (resolved.IsValid()) {
                ++local;
            }
            VkPlp_Destroy(rig.ctx, 0x1234ull);
            ran.store(true, std::memory_order_relaxed);
        }
        drift.fetch_add(local, std::memory_order_relaxed);
    };
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    std::thread t1(hammer, until); // 模拟 [Game] 创建线程
    std::thread t2(hammer, until); // 模拟 [Render] Resolve 执行线程
    std::thread t3(hammer, until);
    t1.join();
    t2.join();
    t3.join();
    REQUIRE(ran.load());
    REQUIRE(drift.load() == 0); // stub 档无共享可变态（g_reg 不编译），并发零漂移
    // GAP-VKP-5 挂账：真实档实体表 [Game]×[Render] 并发面，SDK 后激活
}
