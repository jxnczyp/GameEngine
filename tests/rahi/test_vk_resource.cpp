// =============================================================================
// VK-2 Vulkan 内存与资源实体（vk_resource）叶单元测试——stub 档（无 Vulkan SDK 编译口径）
// 详设 docs/rahi/vk_resource_detailed_design.md（v1.0 §8 单元测试清单）；
// 簇批 vk_* 批 A（vk_device / vk_command / vk_resource），叶 vk_resource。
//
// 【档位口径（强制）】本机无 Vulkan SDK：编译**不加** -DVKR_VULKAN_AVAILABLE，
// vk_resource.cpp 走 #else stub 段（vk_resource.cpp:301 起）。stub 档可测面 = 本文件
// 全部范围：Vk_Resource_Init 具名拒绝 / CreateBuffer·Texture·Sampler 恒 NotSupported /
// VkRes_Destroy 悬亡 ref 防御 no-op / VramActual 恒全零 / Vk_Resource_Shutdown no-op /
// 实体引用 u64 裸别名与具名错误码 ABI 锚点。真实档行为测试见文件尾挂账。
//
// 契约锚点：vk_resource 详设 §2（门面承接签名）/ §4.2 创建链路 / §4.3 销毁链路
//           （MEM-R06 后端段）/ §5 异常表 / §8 清单；src/rahi/rahi_backend.h
//           （IBackend Resource_* 落点）；include/rahi/rahi_abi.h §2.2 错误码冻结值。
//
// 被测头（只读禁改）：internal 面（本叶零对外公共 API，全部经 VK-1 门面承接）经
//           相对路径 "../src/rahi/backends/vulkan/vk_resource.h"（vk_common.h 零 SDK
//           依赖，stub 档头链可编译——vk_resource.cpp:301 登记同源）。
//
// 编译（无 SDK 口径：不加 -DVKR_VULKAN_AVAILABLE，vk_* 六叶为 stub 一起链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/rahi/test_vk_resource.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/core/base_types.cpp src/core/eventbus.cpp src/core/chan/chan.cpp \
//     src/core/memory/memory.cpp src/core/platform/platform.cpp -o test_vk_resource
// 运行（强制时间限制口径，bash 调用）：
//   bash tools/run_test.sh ./test_vk_resource --order decl   # 整进程限时 60s（TIMEOUT）
//   bash tools/run_test.sh ./test_vk_resource --per-case     # 逐用例隔离限时 30s/用例
//   （本文件用例互相独立：stub 全局态恒零值，无跨用例顺序依赖。）
//
// 【真实档登记挂账】VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活。
//   激活条件：本机安装 Vulkan SDK（vulkan/vulkan.h 可达）+ 编译命令追加
//   -DVKR_VULKAN_AVAILABLE + 同一 clang++ 命令行重编本文件。激活后须补测：
//   VKR-ACC-1 三 memoryClass 实体创建/销毁全链路（详设 §8 正常行）
//   VKR-ACC-2 账本分列增减与 VramActual 一致（详设 §8 正常行；V-1 供给对账）
//   VKR-ACC-3 OOM 注入 → OutOfDeviceMemory 映射且账本不变、不驱逐（详设 §5）
//   VKR-ACC-4 非 4 对齐行距纹理（MoltenVK 特例）+ FormatUnsupported 映射（详设 §5）
//   VKR-ACC-5 双重销毁/悬亡 EntityRef DEBUG 断言（vk_resource.cpp:270 KASSERT；
//             独立 RAHI_TEST_ASSERT_TRAP 编译段）+ Release no-op 告警
//   VKR-ACC-6 三堆退化映射路径（统一内存设备分列语义保持，§9 VKR-1）
//   VKR-ACC-7 VramActual 并发读安全（详设 §8 并发行）
//   （文件尾挂账用例以 SKIP 占位，真实档编译后可见。）
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   无 stub 档硬缺陷。stub 段（vk_resource.cpp:301-323）行为与门控降级决策一致：
//   Init/Create* 具名拒绝 NotSupported、Destroy no-op、VramActual 全零。
//   GAP-VKR-1（挂账）详设 §8 全部真实档用例（VKR-ACC-1~7）stub 档不可构造，回传。
//   观察项-OBS2（非 stub 档缺陷，回传核验）真实档开放寻址表删除口径：VkRes_Destroy
//          （vk_resource.cpp:284-288）置 used=false 即回收，Find（:50-61）遇 !used
//          槽即提前终止——同探测链上位于删除点之后的存活项将不可达（且可被 Insert
//          复用覆盖）；源内注释（:284-288）已自认「登记备查」但未落修复口径。
//          建议实现侧改惰性墓碑或删除后线性重排，回传确认。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <type_traits>
#include <thread>

#include "rahi/rahi.hpp"

// internal 面（本叶唯一可测面；相对路径先例 = tests/rahi/test_device.cpp:68）
#include "../src/rahi/backends/vulkan/vk_resource.h"

using namespace engine::rahi;

namespace {

// ---- v1-frozen ABI 具名错误码锚点（对照 include/rahi/rahi_abi.h §2.2，编译期定稿）--
static_assert(kErrorRhiOutOfDeviceMemory == 0x0003'0002,
              "kErrorRhiOutOfDeviceMemory 契约：0x0003'0002（OOM 映射，详设 §5 不驱逐）");
static_assert(kErrorRhiFormatUnsupported == 0x0003'000E,
              "kErrorRhiFormatUnsupported 契约：0x0003'000E（vk_resource §2 登记码）");
static_assert(kErrorRhiInvalidHandle == 0x0003'0006,
              "kErrorRhiInvalidHandle 契约：0x0003'0006（实体表耗尽回滚码，vk_resource.cpp:181）");
static_assert(kErrorRhiInternalUnexpected == 0x0003'000F,
              "kErrorRhiInternalUnexpected 契约：0x0003'000F（分配器视图缺失码，vk_resource.cpp:135）");
static_assert(kErrorRhiNotSupported == 0x0001'0007,
              "kErrorRhiNotSupported 契约：0x0001'0007（stub 段具名拒绝码）");

// ---- 实体引用契约锚点（vk_resource.h:27-30 登记同源）--------------------------
static_assert(std::is_same_v<BackendEntityRef, u64>,
              "BackendEntityRef 契约：原生句柄 u64 裸别名（0=null，无 .id/.IsValid 成员）");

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

TEST_CASE("vk_resource/stub：Vk_Resource_Init 恒 NotSupported 具名拒绝（stub 档装配入口）",
          "[rahi][vk_resource]") {
    // 契约：stub 段（vk_resource.cpp:309）任何上下文 → kErrorRhiNotSupported；幂等。
    REQUIRE(Vk_Resource_Init(kStubCtx) == kErrorRhiNotSupported);
    REQUIRE(Vk_Resource_Init(kStubCtx) == kErrorRhiNotSupported);
}

TEST_CASE("vk_resource/stub：CreateBuffer/Texture/Sampler 恒 NotSupported（不产实体不记账）",
          "[rahi][vk_resource]") {
    // 契约锚定（vk_resource.cpp:311-319）：三类实体创建 stub 恒具名拒绝；
    // 拒绝路径不得产生可观测副作用（VramActual 恒零——记账只发生在成功路径）。
    BufferDesc bufDesc{};
    bufDesc.size = 256;
    auto buf = VkRes_CreateBuffer(kStubCtx, bufDesc);
    REQUIRE(buf.IsErr());
    REQUIRE(buf.error == kErrorRhiNotSupported);

    TextureDesc texDesc{};
    texDesc.width = 4;
    texDesc.height = 4;
    auto tex = VkRes_CreateTexture(kStubCtx, texDesc);
    REQUIRE(tex.IsErr());
    REQUIRE(tex.error == kErrorRhiNotSupported);

    SamplerDesc sampDesc{};
    auto samp = VkRes_CreateSampler(kStubCtx, sampDesc);
    REQUIRE(samp.IsErr());
    REQUIRE(samp.error == kErrorRhiNotSupported);

    const VramPerClass vram = VkRes_VramActual(kStubCtx); // 零账本旁证（拒绝无副作用）
    for (u32 i = 0; i < kMemoryClassCount; ++i) {
        REQUIRE(vram.bytes[i] == 0ull);
    }
}

TEST_CASE("vk_resource/stub：VkRes_Destroy 悬亡/零值 ref 防御 no-op 不崩溃（幂等）",
          "[rahi][vk_resource]") {
    // 契约锚定（vk_resource.cpp:320）：stub 段 Destroy 一切入参恒 no-op；
    // 悬亡 ref（任意 u64）与 0=null 均不崩溃；重复销毁幂等（无双重销毁断言路径
    // ——真实档 KASSERT 分支挂账 VKR-ACC-5）。
    const BackendEntityRef nullRef = 0;
    const BackendEntityRef dangling = 0xDEAD'BEEFull; // u64 裸别名形状值（stub 不解析）
    VkRes_Destroy(kStubCtx, nullRef);
    VkRes_Destroy(kStubCtx, dangling);
    VkRes_Destroy(kStubCtx, dangling); // 幂等：重复销毁 no-op
    const VramPerClass vram = VkRes_VramActual(kStubCtx);
    for (u32 i = 0; i < kMemoryClassCount; ++i) {
        REQUIRE(vram.bytes[i] == 0ull); // no-op 不产生账本漂移
    }
}

TEST_CASE("vk_resource/stub：VramActual 恒全零（V-1 供给 stub 档零账本，三 memoryClass 分列）",
          "[rahi][vk_resource]") {
    // 契约：V-1 供给面（详设 §2）stub 档无实体无账本 → 三分列恒 0
    // （vk_resource.cpp:321 VramPerClass{} 默认零构造）。重复读取幂等。
    const VramPerClass a = VkRes_VramActual(kStubCtx);
    const VramPerClass b = VkRes_VramActual(kStubCtx);
    REQUIRE(a.bytes[static_cast<u32>(MemoryClass::DeviceLocal)] == 0ull);
    REQUIRE(a.bytes[static_cast<u32>(MemoryClass::UploadHostVisible)] == 0ull);
    REQUIRE(a.bytes[static_cast<u32>(MemoryClass::ReadbackHostVisible)] == 0ull);
    for (u32 i = 0; i < kMemoryClassCount; ++i) {
        REQUIRE(b.bytes[i] == a.bytes[i]); // 两次读取一致（无观测漂移）
    }
}

TEST_CASE("vk_resource/stub：Vk_Resource_Shutdown 未装配态 no-op 幂等（零残留）",
          "[rahi][vk_resource]") {
    // 契约：stub 段（vk_resource.cpp:310）Shutdown 恒 no-op；重复调用不崩溃。
    Vk_Resource_Shutdown(kStubCtx);
    Vk_Resource_Shutdown(kStubCtx);
    const VramPerClass vram = VkRes_VramActual(kStubCtx);
    for (u32 i = 0; i < kMemoryClassCount; ++i) {
        REQUIRE(vram.bytes[i] == 0ull); // 零残留旁证
    }
}

// =============================================================================
// 压力 / 并发（多线程一律 steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

TEST_CASE("vk_resource/[stress]：stub 面千级 Create/Destroy 往返恒拒绝零账本漂移 + 截止守卫",
          "[rahi][vk_resource][stress]") {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    const auto t0 = std::chrono::steady_clock::now();
    BufferDesc bufDesc{};
    bufDesc.size = 64;
    for (u32 i = 0; i < kStressRounds; ++i) {
        auto buf = VkRes_CreateBuffer(kStubCtx, bufDesc);
        REQUIRE(buf.IsErr());
        REQUIRE(buf.error == kErrorRhiNotSupported);
        VkRes_Destroy(kStubCtx, static_cast<BackendEntityRef>(i) + 1ull); // 悬亡形状 no-op
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间守卫
    }
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    REQUIRE(elapsed < std::chrono::seconds(10)); // 时间上限断言（超时即失败）
    const VramPerClass vram = VkRes_VramActual(kStubCtx);
    for (u32 i = 0; i < kMemoryClassCount; ++i) {
        REQUIRE(vram.bytes[i] == 0ull); // 千级往返后账本零漂移
    }
}

TEST_CASE("vk_resource/并发：stub 面多线程 VramActual 并发读 + Destroy 并发 no-op 无竞态",
          "[rahi][vk_resource][concurrent]") {
    constexpr auto kDeadline = std::chrono::milliseconds(300);
    std::atomic<bool> mismatch{false};
    std::atomic<bool> ran{false};
    auto reader = [&](std::chrono::steady_clock::time_point until) {
        while (std::chrono::steady_clock::now() < until) {
            const VramPerClass vram = VkRes_VramActual(kStubCtx);
            for (u32 i = 0; i < kMemoryClassCount; ++i) {
                if (vram.bytes[i] != 0ull) {
                    mismatch.store(true, std::memory_order_relaxed);
                }
            }
            VkRes_Destroy(kStubCtx, 0x1234ull); // 并发 no-op 不得崩溃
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

TEST_CASE("vk_resource/挂账：VKR_VULKAN_AVAILABLE 档行为测试待 Vulkan SDK 就绪后激活",
          "[rahi][vk_resource][pending]") {
#if defined(VKR_VULKAN_AVAILABLE)
    SKIP("真实档已编译：stub 断言不适用；VKR-ACC-1~7 行为测试随 SDK 就绪激活（激活条件见文件头）");
#else
    // stub 档守门：确认当前确为 stub 编译档（挂账用例不误报绿色）
    REQUIRE(Vk_Resource_Init(kStubCtx) == kErrorRhiNotSupported);
#endif
}
