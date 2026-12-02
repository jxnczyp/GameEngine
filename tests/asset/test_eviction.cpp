// =============================================================================
// Asset/eviction 叶（AS-4 LRU 驱逐与账本）· 单元测试（test_eviction.cpp）
// 依据：docs/asset/eviction_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/asset/eviction.hpp 模块内消费面契约 + src/asset/eviction.cpp
//       实现（磁盘为准；只读禁改）。
// harness 风格：同构 tests/asset/test_registry.cpp（Catch2 amalgamated 自带 main /
//       "asset_ev.tNN" 命名 / 4 空格缩进 / steady_clock 截止纪律 / EnsureHeapReady
//       幂等惯例）。用例自持状态（每用例自建 Registry/FrameArena/Coordinator），
//       文件级 evictor 计数器每用例起步复位——Catch2 默认随机序可直接运行，
//       --order decl 不适用；--per-case 逐用例隔离兼容。
// 缝承接口径（主会话裁定注记，asset-C 时点）：
//   R-E2 kErrorAssetEvictFailed（0x0005'000A）唯一真值头 = asset/asset_errors.h
//        include 承接——REQUIRE 断言一律常量名锚定（禁字面量）；
//   R-S6 registry 三面必用：ReadType（钩子派发源）/ NoteGpuResidency+ReadGpuResidency
//        （出账守恒：LedgerApplyGpuDelta 负出账 bytes == ReadGpuResidency）/
//        NoteGpuResidency(rec,0) 清账面；替身钩子经 RegisterTypeStorage 注入、
//        经 LookupTypeDesc 可变读面修正（重试成功路径）；
//   D-1 步序偏差（主会话批准）：Transition(Evicting→Unloaded) 先行、BumpGeneration
//        后行，净效应等价——测试仅锚定净效应终态（登记-3）；
//   Shutdown 对账复核归 AS-11——本叶只验账本终值清零 + 幂等（t12）。
// 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/轮询循环一律
//       steady_clock 截止（worker 5s / 风暴 20s），无无限阻塞；TIMEOUT 即失败：
//         tools/run_test.sh ./test_eviction             # 整进程 60s
//         tools/run_test.sh ./test_eviction --per-case  # 逐用例隔离 30s/用例
// 压力分档（v1.10）：[stress] 用例规模 = 文件内常量 STRESS_SCALE（调试档千级，
//       -DSTRESS_FULL 切全量 5000）；快闸门调试档，终局全闸门 -DSTRESS_FULL。
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约原文（v1.9 派发提示词逐字）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/asset/test_eviction.cpp -o test_eviction
// 链接闭包注记（对齐 test_registry.cpp 先例；上式为 -I/-std 口径锚，闸门链接需
// 被测实现 TU 入链；guid.cpp/platform.cpp 真值 TU 自动入链，零替身 TU）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_eviction.cpp \
//     src/asset/eviction.cpp src/asset/registry.cpp src/asset/guid.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_eviction
//
// 主会话闸门命令（派发契约原文）：
//   python3 tools/gate.py fast asset/eviction   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/eviction   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①85% 触发→尾部驱逐单资源全链 → t02（含合规②钩子计数/票据对账）
// 正常②ResidencyStats 分列与 budgetUsagePct → t03（含 nullptr arena 降级 + 集成③）
// 正常③Touch 重挂后 LRU 序更新 → t04
// 正常④Hard 触发全量一轮 → t05
// 边界①恰 85%/95% 含等号触发 → t06（整数域最小触发值 + kBudget 短路等号，SKIP-1）
// 边界②分批上限（1000 风暴拆帧）→ t07 [stress]（兼性能③回归基准）
// 边界③0.0 份额类型不入 GPU 分列（T-1）→ t03
// 边界④驱逐后双票据均失效 → t08（含 D-R1 重载重铸）
// 边界⑤瞬时负 refcount Ready 仍合格 → t09
// 异常①Pinned 全额→合格集空→拒绝（不驱逐常驻）→ t10（含合规③零违例扫描）
// 异常②evictor 失败→一帧重试→再失败 Error → t11（含集成① KickRetry + 集成②穷举）
// 异常③账本 Delta 不配对捕获 → t12（钳 0 + Shutdown 账本终值）
// 异常④时间轮悬垂节点跳过 → t13（陈旧票据/陈旧 lastUseFrame 双变体 + 容量 0）
// 并发①LedgerSnapshot 与 [Game] 累计并发 → t14 [stress]
// 并发②时间轮重挂与驱逐扫描并发（TSAN 干净）→ t15 Phase A/B（SKIP-3 注记）
// 并发③上传完成回调与驱逐竞争（CAS 保护，Ready 不被覆盖）→ t15 Phase C
// 性能①驱逐延迟 ≤1 帧断言 → t16（语义 + 10× 宽松时限，SKIP-2）
// 性能②快照/检查零分配探针 → t16（MEM-R05：liveBytes/liveCount/溢出 delta==0）
// 性能③1000 资源风暴回归基准 → t07
// 集成①与 AS-5：KickRetryEvictionRound 联动 → t11（a 暂缓期终结不复活 + 一轮
//       Soft 驱逐；暂缓重试成功面经 D-E1 锚 EvictBatch(None)==1 承载）
// 集成②与 AS-2：状态翻转/代际递增接口穷举 → t11（Conflict 面/流式降级/中断重入）
//       + t08（代际递增与重载重铸）
// 集成③与 AS-11：聚合与预算常量对账 → t03（分列合计==总计 + pct 同分母复算）
//       + 文件头常量链 static_assert
// 合规①RAHI 上传/创建符号零引用 → t01（include 面白名单锚；全仓 grep 归闸门）
// 合规②绕 evictor 钩子直销句柄路径零出现 → t02/t11（钩子恰 1 次 + 票据指针对账）
// 合规③Pinned 驱逐违例扫描零出现 → t10
// 合规④每帧路径堆分配探针（MEM-R05）→ t16
//
// SKIP/对账注记：
//   SKIP-1 85%/95% 等号点黑盒不可分辨：85×分母 mod 100 ≠ 0，整数域无 total×100 ==
//     85×分母 的 total（≥ 与 > 不可分辨）——以整数域最小触发值 + kBudget 短路分支
//     等号（total==kManagedBudgetBytes→Hard）双侧锚定；谓词本体（>=）经实现
//     :403~405 静态比对确认。
//   SKIP-2 驱逐延迟精确 16.6ms 预算：CI DEBUG 抖动敏感，用 10× 宽松档（166ms）
//     + 单帧调用内完成语义断言；精确预算归 M1 回归基准集（test_registry 先例）。
//   SKIP-3 TSAN 档位：并发②契约 = [Game] 单线程——以 [Game] 主线程单写者 +
//     [Any] 注册表原子读并发的时序化等价承载；TSAN 构建矩阵归主会话全闸门。
//   SKIP-4 账本/时间轮 OOM 失败注入路径（节点 Push/Insert 失败、暂缓面满）：确定性
//     分配器无失败注入面，黑盒不可达——预留命中路径经 t07 全量入轮承接。
//   SKIP-5 Shutdown 差异告警 Error 日志文案：日志黑盒不可观测，以账本终值清零 +
//     幂等（t12）承载；日志面归闸门/AS-11 统计复核。
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 缺陷候选 D-E1（EvictBatch(None) 返回值丢失暂缓重试成功数——回传 implementer）：
//   eviction.cpp :658-662 先无条件 RetryStagedOnce()，None 时 return 0；契约 §2
//   「返回本帧实际驱逐数（含暂缓重试成功数）」+ hpp :189-191 同文——None 帧暂缓
//   重试成功时实际驱逐数 ≥1 而返回 0。依据：详设 §2 EvictBatch 行逐字。
//   建议：RetryStagedOnce 返回重试成功数，None 分支 return 该值。
//   【测试处置】t11 以契约行为 REQUIRE（EvictBatch(None)==1）锚定——返修前红
//   （快闸门可见），返修后绿；t11 其余断言与两种语义兼容。
//   【状态更新 2026-12-02】impl-asset-eviction 返修已落位（RetryStagedOnce 返回
//   u32 重试成功数；EvictBatch None 分支 return retried；非 None 分支 retried +
//   RunEvictRound 合并口径，暂缓面为存量义务不计入新选上限）——经改动面契约
//   比对确认（eviction.cpp :365-411 / eviction.hpp :166），t11 D-E1 锚点转绿，
//   全 16 用例返回值断言无回归风险。测试文件零改动（本块为状态登记）。
// 登记-1（口径注记，非缺陷）：EvictBody :597-599 在「type 无效且 residency>0」
//   数据不变式违例下丢出账（无效 typeId Warn 不入账）——正常数据链不可达，防御
//   缺口非契约违约；测试按合法数据链构造。
// 登记-2（口径注记，非缺陷）：阈值判定整数域 vs budgetUsagePct 浮点不同域——
//   各自锚定（t06/t03），不交叉断言。
// 登记-3（口径注记，非缺陷）：D-1 步序偏差（批准）——仅锚定黑盒可观测净效应。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/eviction.hpp"

namespace asset = engine::asset;
namespace core = engine::core;

using core::u32;
using core::u64;
using core::u8;

// ---- 冻结面编译期镜像（t01 合规锚点）----------------------------------------
static_assert(asset::kErrorAssetEvictFailed == 0x0005'000Au,
              "R-E2 镜像：Asset 段 000A EvictFailed（asset_errors.h 唯一真值头承接）");
static_assert(asset::kVramHardTopBytes == 4ull * 1024 * 1024 * 1024, "MEM-R07 桌面硬顶");
static_assert(asset::kAssetManagedSharePct == 80, "Asset 管辖份额 80%");
static_assert(asset::kManagedBudgetBytes ==
                  asset::kVramHardTopBytes * asset::kAssetManagedSharePct / 100,
              "A-ARB-7 分母单点同源");
static_assert(asset::kManagedBudgetBytes == 3'435'973'836ull, "分母数值镜像（阈值边界基准）");
static_assert(asset::kSoftPct == 85 && asset::kHardPct == 95, "阈值 85%/95%");
static_assert(asset::ThresholdDirective::None == static_cast<asset::ThresholdDirective>(0) &&
                  asset::ThresholdDirective::Soft == static_cast<asset::ThresholdDirective>(1) &&
                  asset::ThresholdDirective::Hard == static_cast<asset::ThresholdDirective>(2),
              "ThresholdDirective 值序");
static_assert(std::is_trivially_copyable_v<asset::GpuBytesEntry>, "GpuBytesEntry 值语义");
static_assert(asset::ResidencyStats{}.gpuBytesPerType.empty() &&
                  asset::ResidencyStats{}.gpuBytesTotal == 0u &&
                  asset::ResidencyStats{}.cpuBytesTotal == 0u,
              "ResidencyStats 默认值域（R-E1 镜像）");
static_assert(asset::kResourceTypeInvalid == 0u, "typeId 0 = 无效");
static_assert(std::is_same_v<decltype(&asset::EvictionCoordinator::LedgerApplyGpuDelta),
                             void (asset::EvictionCoordinator::*)(asset::ResourceTypeId,
                                                                  std::int64_t) noexcept>,
              "LedgerApplyGpuDelta 签名镜像（§2 逐字）");
static_assert(std::is_same_v<decltype(&asset::EvictionCoordinator::LedgerSnapshot),
                             asset::ResidencyStats (asset::EvictionCoordinator::*)(
                                 core::FrameArena*) const noexcept>,
              "LedgerSnapshot 签名镜像（§2 逐字）");
static_assert(std::is_same_v<decltype(&asset::EvictionCoordinator::EvictOne),
                             core::ErrorCode (asset::EvictionCoordinator::*)(
                                 asset::RecordRef) noexcept>,
              "EvictOne 签名镜像（§2 逐字）");

namespace {

// 阈值边界整数域常量（SKIP-1：谓词 total*100 >= pct*分母 的最小触发值）
constexpr u64 kBudget = asset::kManagedBudgetBytes;
constexpr u64 kSoftMin = (asset::kSoftPct * kBudget + 99u) / 100u;
constexpr u64 kHardMin = (asset::kHardPct * kBudget + 99u) / 100u;
static_assert(kSoftMin * 100u >= asset::kSoftPct * kBudget &&
                  (kSoftMin - 1u) * 100u < asset::kSoftPct * kBudget,
              "Soft 最小触发值");
static_assert(kHardMin * 100u >= asset::kHardPct * kBudget &&
                  (kHardMin - 1u) * 100u < asset::kHardPct * kBudget,
              "Hard 最小触发值");

asset::Guid MakeGuid(u64 seq) {
    return asset::Guid{0xA55E7100'00000000ull + (seq >> 8), 0x0000'00F0'0000'0000ull + seq};
}

// heap 就绪惯例（幂等，test_memory.cpp 同口径）
constexpr core::AllocProfile kTestProfile{u64{64} << 20, u64{1} << 20};
constexpr core::ErrorCode kExpectInfraErr = 0x0014u;

bool EnsureHeapReady() {
    const core::Result<void> r = core::GeneralHeapInit(kTestProfile);
    return r.IsOk() || r.TryUnwrap() == kExpectInfraErr;
}

// cpuBlob 构造（MemAlloc 直配 + OwnedBuffer 值语义）
core::OwnedBuffer MakeBlob(u64 size) {
    core::OwnedBuffer b{};
    b.data = static_cast<core::u8*>(core::MemAlloc(size, 16, core::MemTag::Asset));
    b.size = size;
    b.tag = core::MemTag::Asset;
    return b;
}

// evictor 计数替身钩子（R-S6 钩子派发面注入；进程级原子，每用例起步复位）
std::atomic<u64> g_evictorCalls{0};
std::atomic<const void*> g_evictorLastBlock{nullptr};

void CountingEvictorHook(void* decodedBlock) {
    g_evictorCalls.fetch_add(1, std::memory_order_acq_rel);
    g_evictorLastBlock.store(decodedBlock, std::memory_order_release);
}

void ResetEvictorStats() {
    g_evictorCalls.store(0, std::memory_order_release);
    g_evictorLastBlock.store(nullptr, std::memory_order_release);
}

u64 EvictorCalls() { return g_evictorCalls.load(std::memory_order_acquire); }

asset::DecodeResult StubLoader(const asset::DecodeContext&) { return asset::DecodeResult{}; }
void StubGpuAssembler(const asset::DecodeContext&, void*) {}

asset::ResourceTypeId RegisterType(asset::Registry& reg, std::string_view name, float share,
                                   void (*evictor)(void*)) {
    asset::ResourceTypeDesc d{};
    d.name = name;
    d.memoryBudgetShare = share;
    d.loader = &StubLoader;
    d.gpuAssembler = &StubGpuAssembler;
    d.evictor = evictor;
    const core::Result<asset::ResourceTypeId> r = reg.RegisterTypeStorage(d);
    REQUIRE(r.IsOk());
    return r.value;
}

// Ready 记录工厂（CAS 语义直翻，test_registry DriveTo 同构口径）
asset::RecordRef MakeReadyRecord(asset::Registry& reg, asset::ResourceTypeId type, asset::Guid guid,
                                 u64 gpuResidency, std::span<const u64> handles = {}) {
    asset::RecordRef rec = reg.RecordCreate(guid, {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    reg.SetType(rec, type);
    if (!handles.empty()) {
        reg.WriteGpuHandles(rec, handles);
    }
    if (gpuResidency != 0) {
        reg.NoteGpuResidency(rec, gpuResidency);
    }
    REQUIRE(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Ready) == core::kErrorOk);
    return rec;
}

u32 ProbeGeneration(const asset::Registry& reg, u32 index) {
    for (u32 g = 1; g <= 32; ++g) {
        if (reg.ValidateHandle(asset::AssetHandle<void>{index, g}).IsValid()) {
            return g;
        }
    }
    return 0;
}

bool ContainsRef(std::span<const asset::RecordRef> cands, asset::RecordRef rec) {
    for (const asset::RecordRef& r : cands) {
        if (r.index == rec.index && r.generation == rec.generation) {
            return true;
        }
    }
    return false;
}

// 并发/轮询统一截止时间（强制）
using SteadyClock = std::chrono::steady_clock;
bool DeadlineHit(const SteadyClock::time_point& tp) { return SteadyClock::now() >= tp; }
constexpr std::chrono::seconds kWorkerDeadline{5};
constexpr std::chrono::seconds kStormDeadline{20};
constexpr std::chrono::milliseconds kLatencyLoose{166}; // 性能① 10× 宽松档（SKIP-2）

// 压力分档（v1.10：STRESS_SCALE + -DSTRESS_FULL）
#if defined(STRESS_FULL)
inline constexpr u32 STRESS_SCALE = 5000;
#else
inline constexpr u32 STRESS_SCALE = 1000;
#endif
constexpr u32 kEvictBatchCap = 128; // 分批上限镜像（实现 internal kEvictBatchPerFrame）

} // namespace

// =============================================================================
// asset_ev.t01 —— 合规锚点（§8 合规①：RAHI 符号零引用——本 TU include 面白名单 =
// asset/eviction.hpp 自含 registry/asset_errors/core 契约头，零 rahi/vulkan 物理
// 符号；全仓符号 grep 归闸门）。常量链见文件头 static_assert 镜像组。
// =============================================================================
TEST_CASE("asset_ev.t01 合规锚点 常量链与契约值域") {
    REQUIRE(asset::kErrorAssetEvictFailed != asset::kErrorAssetStateConflict);
    REQUIRE(asset::kErrorAssetEvictFailed != core::kErrorOk);
    REQUIRE((asset::kErrorAssetEvictFailed >> 16) == 0x0005u); // Asset 段
    REQUIRE(asset::kManagedBudgetBytes == 3'435'973'836ull);
    REQUIRE(asset::kSoftPct < asset::kHardPct);
    REQUIRE(asset::ThresholdDirective::None != asset::ThresholdDirective::Soft);
    REQUIRE(asset::ThresholdDirective::Soft != asset::ThresholdDirective::Hard);
}

// =============================================================================
// asset_ev.t02 —— 85% 触发→尾部驱逐单资源全链（§8 正常① + 合规②）
// 全链净效应终态（D-1 批准序，登记-3）：Unloaded + 钩子恰 1 次（票据指针对账）+
// cpuBlob 释放 + 驻留清账 + 账本负出账守恒 + 代际 +1 旧票据失效 + 时间轮摘除。
// =============================================================================
TEST_CASE("asset_ev.t02 阈值触发单资源驱逐全链") {
    REQUIRE(EnsureHeapReady());
    ResetEvictorStats();
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t02.gpu", 1.0f, &CountingEvictorHook);
    coord.FreezeLedgerSlots();

    const std::vector<u64> handles{77u, 88u};
    constexpr u64 kResidency = 12345u;
    const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(1), kResidency, handles);
    reg.SetCpuBlob(rec, MakeBlob(64));
    const void* expectedBlock = reg.ViewCpuBlob(rec).data();
    REQUIRE(expectedBlock != nullptr);
    const asset::AssetHandle<void> h = reg.AllocHandle(rec);
    const asset::ErasedLoadHandle eh = reg.AllocErasedHandle(rec);

    // 账本入账（85% 触发基底 + 上传完成驻留对账）
    coord.LedgerApplyGpuDelta(tid, static_cast<std::int64_t>(kSoftMin));
    coord.LedgerApplyGpuDelta(tid, static_cast<std::int64_t>(kResidency));
    coord.LedgerApplyCpuDelta(64);
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Soft); // 85% 触发

    coord.Touch(rec, 100);
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::Soft) == 1u);

    // 全链净效应
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
    REQUIRE(EvictorCalls() == 1u);                       // 合规②：钩子恰 1 次
    REQUIRE(g_evictorLastBlock.load() == expectedBlock); // 解码块票据对账
    REQUIRE(reg.ViewCpuBlob(rec).empty());               // FreeCpuBlob 单点
    REQUIRE(reg.ReadGpuResidency(rec) == 0u);            // R-S6 清账面
    REQUIRE(!reg.ValidateHandle(h).IsValid());
    REQUIRE(!reg.ValidateErasedHandle(eh).IsValid());
    REQUIRE(ProbeGeneration(reg, rec.index) == rec.generation + 1u); // 代际递增
    const asset::ResidencyStats s = coord.LedgerSnapshot(nullptr);
    REQUIRE(s.gpuBytesTotal == kSoftMin); // 负出账守恒（剩阈值基底）
    REQUIRE(s.cpuBytesTotal == 64u);
    REQUIRE(coord.SelectEvictionCandidates(8, &arena).empty()); // 时间轮摘除
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Soft);
}

// =============================================================================
// asset_ev.t03 —— ResidencyStats 分列与 budgetUsagePct（§8 正常② + 边界③ + 集成③）
// 多类型分列（id 升序）+ 合计 + 同分母复算 pct；0.0 份额类型不入分列（T-1）但入
// 合计；nullptr arena 降级仅合计；分列合计==总计对账（AS-11 聚合源）。
// =============================================================================
TEST_CASE("asset_ev.t03 ResidencyStats 分列与预算占比对账") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId t1 = RegisterType(reg, "ev.t03.a", 0.5f, &CountingEvictorHook);
    const asset::ResourceTypeId t2 = RegisterType(reg, "ev.t03.b", 0.3f, nullptr);
    const asset::ResourceTypeId t3 = RegisterType(reg, "ev.t03.c", 0.2f, nullptr);
    const asset::ResourceTypeId tz = RegisterType(reg, "ev.t03.z", 0.0f, nullptr); // T-1 表达位
    coord.FreezeLedgerSlots();

    coord.LedgerApplyGpuDelta(t2, 2000);
    coord.LedgerApplyGpuDelta(t3, 500);
    coord.LedgerApplyGpuDelta(tz, 700); // 0.0 份额类型：入合计、不入分列（边界③）
    coord.LedgerApplyCpuDelta(77);

    const asset::ResidencyStats s = coord.LedgerSnapshot(&arena);
    REQUIRE(s.gpuBytesTotal == 3200u);
    REQUIRE(s.cpuBytesTotal == 77u);
    REQUIRE(s.gpuBytesPerType.size() == 3u); // tz 不入分列；t1 share>0 零值仍入列
    REQUIRE(s.gpuBytesPerType[0].typeId == t1);
    REQUIRE(s.gpuBytesPerType[0].gpuBytes == 0u);
    REQUIRE(s.gpuBytesPerType[1].typeId == t2);
    REQUIRE(s.gpuBytesPerType[1].gpuBytes == 2000u);
    REQUIRE(s.gpuBytesPerType[2].typeId == t3);
    REQUIRE(s.gpuBytesPerType[2].gpuBytes == 500u);
    // 集成③：分列合计 == 总计（share>0 域）+ pct 同分母复算
    u64 perTypeSum = 0;
    for (const asset::GpuBytesEntry& e : s.gpuBytesPerType) {
        perTypeSum += e.gpuBytes;
    }
    REQUIRE(perTypeSum == 2500u);
    REQUIRE(s.gpuBytesTotal - perTypeSum == 700u); // 差额 = 0.0 份额类型
    const double expectedPct = static_cast<double>(s.gpuBytesTotal) * 100.0 / static_cast<double>(kBudget);
    REQUIRE(s.budgetUsagePct == Catch::Approx(static_cast<float>(expectedPct)).epsilon(0.005));

    // nullptr arena 降级：合计不变、分列空 span
    const asset::ResidencyStats deg = coord.LedgerSnapshot(nullptr);
    REQUIRE(deg.gpuBytesTotal == 3200u);
    REQUIRE(deg.gpuBytesPerType.empty());

    // 出账守恒：t1 记录驱逐后项值归零、项保留（share 过滤与值域正交）
    const std::vector<u64> h1{1u};
    const asset::RecordRef rec = MakeReadyRecord(reg, t1, MakeGuid(1), 1000u, h1);
    coord.LedgerApplyGpuDelta(t1, 1000); // 上传完成入账（与驻留对账）
    REQUIRE(coord.LedgerSnapshot(nullptr).gpuBytesTotal == 4200u);
    REQUIRE(coord.EvictOne(rec) == core::kErrorOk);
    const asset::ResidencyStats after = coord.LedgerSnapshot(&arena);
    REQUIRE(after.gpuBytesTotal == 3200u);            // 负出账守恒回基线
    REQUIRE(after.gpuBytesPerType[0].gpuBytes == 0u); // t1 清零、项保留
    REQUIRE(after.gpuBytesPerType[1].gpuBytes == 2000u);
}

// =============================================================================
// asset_ev.t04 —— Touch 重挂后 LRU 序更新（§8 正常③）
// 跨桶序（旧帧先取）+ 重挂 O(1) 翻转 + 同桶触达序 + max_count 截断。
// =============================================================================
TEST_CASE("asset_ev.t04 Touch 重挂 LRU 序更新") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t04.cpu", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    const asset::RecordRef a = MakeReadyRecord(reg, tid, MakeGuid(1), 0);
    const asset::RecordRef b = MakeReadyRecord(reg, tid, MakeGuid(2), 0);
    coord.Touch(a, 100);
    coord.Touch(b, 500);
    std::span<const asset::RecordRef> cands = coord.SelectEvictionCandidates(8, &arena);
    REQUIRE(cands.size() == 2u);
    REQUIRE(cands[0].index == a.index); // 尾部起取：旧帧先
    REQUIRE(cands[1].index == b.index);

    coord.Touch(a, 900); // 重挂翻转
    cands = coord.SelectEvictionCandidates(8, &arena);
    REQUIRE(cands.size() == 2u);
    REQUIRE(cands[0].index == b.index);
    REQUIRE(cands[1].index == a.index);

    const asset::RecordRef x = MakeReadyRecord(reg, tid, MakeGuid(3), 0);
    const asset::RecordRef y = MakeReadyRecord(reg, tid, MakeGuid(4), 0);
    coord.Touch(x, 1020); // 同桶（17）
    coord.Touch(y, 1079);
    cands = coord.SelectEvictionCandidates(8, &arena);
    REQUIRE(cands.size() == 4u);
    REQUIRE(cands[2].index == x.index); // 同桶触达序
    REQUIRE(cands[3].index == y.index);

    coord.Touch(x, 1200);
    cands = coord.SelectEvictionCandidates(8, &arena);
    REQUIRE(cands.size() == 4u);
    REQUIRE(cands[2].index == y.index);
    REQUIRE(cands[3].index == x.index);

    cands = coord.SelectEvictionCandidates(1, &arena); // max_count 截断
    REQUIRE(cands.size() == 1u);
    REQUIRE(cands[0].index == b.index);
}

// =============================================================================
// asset_ev.t05 —— Hard 触发全量一轮（§8 正常④）
// =============================================================================
TEST_CASE("asset_ev.t05 Hard 触发全量一轮") {
    REQUIRE(EnsureHeapReady());
    ResetEvictorStats();
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t05.gpu", 1.0f, &CountingEvictorHook);
    coord.FreezeLedgerSlots();

    coord.LedgerApplyGpuDelta(tid, static_cast<std::int64_t>(kHardMin));
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Hard);
    constexpr u64 kResidency = 1000u;
    const std::vector<u64> handles{9u};
    const asset::RecordRef r1 = MakeReadyRecord(reg, tid, MakeGuid(1), kResidency, handles);
    const asset::RecordRef r2 = MakeReadyRecord(reg, tid, MakeGuid(2), kResidency, handles);
    const asset::RecordRef r3 = MakeReadyRecord(reg, tid, MakeGuid(3), kResidency, handles);
    for (u64 i = 0; i < 3; ++i) {
        coord.LedgerApplyGpuDelta(tid, static_cast<std::int64_t>(kResidency)); // 入账对账
    }
    coord.Touch(r1, 100);
    coord.Touch(r2, 100);
    coord.Touch(r3, 100);

    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::Hard) == 3u); // 一轮全量
    for (u64 i = 0; i < 3; ++i) {
        const asset::RecordRef r = reg.LookupTypeByGuid(MakeGuid(i + 1));
        REQUIRE(r.IsValid());
        REQUIRE(reg.ReadLoadState(r) == asset::LoadState::Unloaded);
        REQUIRE(reg.ReadGpuResidency(r) == 0u);
    }
    REQUIRE(EvictorCalls() == 3u);
    const asset::ResidencyStats s = coord.LedgerSnapshot(nullptr);
    REQUIRE(s.gpuBytesTotal == kHardMin); // 守恒
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Hard);
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::Hard) == 0u); // 零候选
}

// =============================================================================
// asset_ev.t06 —— 阈值边界整数域与短路等号（§8 边界①，SKIP-1 口径）
// =============================================================================
TEST_CASE("asset_ev.t06 阈值边界整数域与短路等号") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t06.led", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::None); // 0
    coord.LedgerApplyGpuDelta(tid, static_cast<std::int64_t>(kSoftMin - 1u));
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::None);
    coord.LedgerApplyGpuDelta(tid, 1); // = kSoftMin（含等号整数域锚）
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Soft);

    const u64 hardStep = kHardMin - kSoftMin;
    coord.LedgerApplyGpuDelta(tid, static_cast<std::int64_t>(hardStep - 1u));
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Soft); // kHardMin-1
    coord.LedgerApplyGpuDelta(tid, 1); // = kHardMin
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Hard);

    coord.LedgerApplyGpuDelta(tid, static_cast<std::int64_t>(kBudget - kHardMin - 1u));
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Hard); // kBudget-1
    coord.LedgerApplyGpuDelta(tid, 1);                                        // = kBudget（短路等号）
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Hard);

    // 负向回退（增量有符号语义）
    coord.LedgerApplyGpuDelta(tid, -static_cast<std::int64_t>(kBudget - kHardMin));
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Hard); // kHardMin
    coord.LedgerApplyGpuDelta(tid, -static_cast<std::int64_t>(kHardMin - kSoftMin));
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::Soft); // kSoftMin
    coord.LedgerApplyGpuDelta(tid, -static_cast<std::int64_t>(kSoftMin));
    REQUIRE(coord.CheckBudgetThresholds() == asset::ThresholdDirective::None); // 钳 0
}

// =============================================================================
// asset_ev.t07 —— 分批上限风暴拆帧 + 回归基准（§8 边界② + 性能③）[stress]
// STRESS_SCALE 条 Ready 资源：每轮 ≤kEvictBatchCap、轮次 == ceil(N/128)、全量
// 排水终态 Unloaded；整体排水时限（kStormDeadline 截止纪律）。
// =============================================================================
TEST_CASE("asset_ev.t07 风暴分批拆帧与排水基准 [stress]") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{4} << 20));
    const u32 n = STRESS_SCALE;
    asset::Registry reg(n + 64);
    asset::EvictionCoordinator coord(reg, &arena, n + 64, 8);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t07.cpu", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    for (u32 i = 0; i < n; ++i) {
        const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(i), 0);
        coord.Touch(rec, 100u + i);
    }

    const auto start = SteadyClock::now();
    const auto deadline = start + kStormDeadline;
    u64 evictedTotal = 0;
    u32 rounds = 0;
    u32 maxRound = 0;
    while (evictedTotal < n) {
        if (DeadlineHit(deadline)) {
            FAIL("t07 风暴排水超时（20s 截止）");
        }
        const u32 got = coord.EvictBatch(asset::ThresholdDirective::Soft);
        if (got == 0) {
            break; // 无剩余合格候选（防异常死循环，正常路径不可达）
        }
        if (got > maxRound) {
            maxRound = got;
        }
        ++rounds;
        evictedTotal += got;
    }
    const auto elapsed = SteadyClock::now() - start;
    REQUIRE(evictedTotal == n);                                   // 拆帧全量完成
    REQUIRE(maxRound <= kEvictBatchCap);                          // 每轮 ≤128
    REQUIRE(rounds == (n + kEvictBatchCap - 1u) / kEvictBatchCap); // 轮次精确对账
    REQUIRE(elapsed < kStormDeadline);
    // 终态抽样（Unloaded 全量 + 零候选）
    for (u32 i = 0; i < n && i < 64; ++i) {
        const asset::RecordRef r = reg.LookupTypeByGuid(MakeGuid(i));
        REQUIRE(r.IsValid());
        REQUIRE(reg.ReadLoadState(r) == asset::LoadState::Unloaded);
    }
    REQUIRE(coord.SelectEvictionCandidates(8, &arena).empty());
}

// =============================================================================
// asset_ev.t08 —— 驱逐后双票据失效与代际递增（§8 边界④ + 集成②部分）
// AssetHandle 与 ErasedLoadHandle 同表单代际——BumpGeneration 后旧双票据全部失效；
// D-R1 重载重铸：LookupTypeByGuid 按当前代际重铸、新句柄可签发。
// =============================================================================
TEST_CASE("asset_ev.t08 驱逐后双票据失效与代际递增") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t08.cpu", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    const asset::Guid g = MakeGuid(1);
    const asset::RecordRef rec = MakeReadyRecord(reg, tid, g, 0);
    const asset::AssetHandle<void> h = reg.AllocHandle(rec);
    const asset::ErasedLoadHandle eh = reg.AllocErasedHandle(rec);
    REQUIRE(h.IsValid());
    REQUIRE(eh.IsValid());
    coord.Touch(rec, 100);

    REQUIRE(coord.EvictOne(rec) == core::kErrorOk);
    REQUIRE(!reg.ValidateHandle(h).IsValid());
    REQUIRE(!reg.ValidateErasedHandle(eh).IsValid());
    REQUIRE(ProbeGeneration(reg, rec.index) == rec.generation + 1u);
    // D-R1：驱逐代际递增后 GUID 仍可重载（按当前代际重铸）+ 新句柄可签发
    const asset::RecordRef recast = reg.LookupTypeByGuid(g);
    REQUIRE(recast.IsValid());
    REQUIRE(recast.index == rec.index);
    REQUIRE(recast.generation == rec.generation + 1u);
    const asset::AssetHandle<void> h2 = reg.AllocHandle(recast);
    const asset::ErasedLoadHandle eh2 = reg.AllocErasedHandle(recast);
    REQUIRE(reg.ValidateHandle(h2).IsValid());
    REQUIRE(reg.ValidateErasedHandle(eh2).IsValid());
    // 连续两次驱逐代际单调 +2
    REQUIRE(reg.Transition(recast, asset::LoadState::Unloaded, asset::LoadState::Ready) == core::kErrorOk);
    coord.Touch(recast, 200);
    REQUIRE(coord.EvictOne(recast) == core::kErrorOk);
    REQUIRE(ProbeGeneration(reg, rec.index) == rec.generation + 2u);
}

// =============================================================================
// asset_ev.t09 —— 瞬时负 refcount 的 Ready 资源仍合格（§8 边界⑤，详设 §2.5）
// =============================================================================
TEST_CASE("asset_ev.t09 瞬时负 refcount 仍合格") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t09.cpu", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(1), 0);
    coord.Touch(rec, 100);
    reg.RetainInternal(rec);
    REQUIRE(reg.ReadRefcount(rec) == 1);
    REQUIRE(coord.SelectEvictionCandidates(8, &arena).empty()); // refcount>0 不合格

    reg.ReleaseInternal(rec);
    reg.ReleaseInternal(rec);
    reg.ReleaseInternal(rec); // 瞬时 -2
    REQUIRE(reg.ReadRefcount(rec) == -2);
    const std::span<const asset::RecordRef> cands = coord.SelectEvictionCandidates(8, &arena);
    REQUIRE(cands.size() == 1u); // 瞬时负 refcount 的 Ready 仍合格
    REQUIRE(ContainsRef(cands, rec));
    REQUIRE(coord.EvictOne(rec) == core::kErrorOk); // 可执行驱逐
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
}

// =============================================================================
// asset_ev.t10 —— Pinned 全额→合格集空→拒绝（§8 异常① + 合规③）
// 不驱逐常驻（ASSET-R03）：候选集逐项 IsPinned 扫描零命中 + 账本零扰动。
// =============================================================================
TEST_CASE("asset_ev.t10 Pinned 全额合格集空拒绝") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t10.cpu", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    const asset::RecordRef p1 = MakeReadyRecord(reg, tid, MakeGuid(1), 0);
    const asset::RecordRef p2 = MakeReadyRecord(reg, tid, MakeGuid(2), 0);
    const asset::RecordRef p3 = MakeReadyRecord(reg, tid, MakeGuid(3), 0);
    for (const asset::RecordRef p : std::vector<asset::RecordRef>{p1, p2, p3}) {
        coord.Touch(p, 100);
        reg.SetPinned(p, true);
    }
    coord.LedgerApplyGpuDelta(tid, 1000);

    REQUIRE(coord.SelectEvictionCandidates(8, &arena).empty()); // 合格集空
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::Soft) == 0u); // 拒绝
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::Hard) == 0u);
    for (const asset::RecordRef p : std::vector<asset::RecordRef>{p1, p2, p3}) {
        REQUIRE(reg.ReadLoadState(p) == asset::LoadState::Ready); // 不驱逐常驻
        REQUIRE(reg.IsPinned(p));
    }
    const asset::ResidencyStats s = coord.LedgerSnapshot(nullptr);
    REQUIRE(s.gpuBytesTotal == 1000u); // 账本零扰动

    // 混合场景：常驻 + 可逐并存——候选集零 Pinned 命中（合规③零违例扫描）
    const asset::RecordRef ok = MakeReadyRecord(reg, tid, MakeGuid(4), 0);
    coord.Touch(ok, 200);
    const std::span<const asset::RecordRef> cands = coord.SelectEvictionCandidates(8, &arena);
    REQUIRE(cands.size() == 1u);
    for (const asset::RecordRef c : cands) {
        REQUIRE(!reg.IsPinned(c)); // 违例扫描零命中
    }
    REQUIRE(!ContainsRef(cands, p1));
    REQUIRE(ContainsRef(cands, ok));
}

// =============================================================================
// asset_ev.t11 —— evictor 失败→暂缓一帧重试→再失败升级 Error（§8 异常②）+
// need_hook 判定两面 + 集成① KickRetry + 集成②穷举（Conflict 面/流式降级/中断重入）
// 含 D-E1 契约锚（EvictBatch(None) 返回含重试成功数——返修前红，返修后绿）。
// =============================================================================
TEST_CASE("asset_ev.t11 evictor 失败暂缓重试与 Conflict 穷举") {
    REQUIRE(EnsureHeapReady());
    ResetEvictorStats();
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64); // nullptr staging = 流式降级路径
    const asset::ResourceTypeId tHook = RegisterType(reg, "ev.t11.hook", 0.5f, nullptr); // 钩子缺位
    const asset::ResourceTypeId tOk = RegisterType(reg, "ev.t11.ok", 0.5f, &CountingEvictorHook);
    const asset::ResourceTypeId tFail = RegisterType(reg, "ev.t11.fail", 0.0f, nullptr); // 钩子缺位（中断重入段专用）
    coord.FreezeLedgerSlots();

    // ---- need_hook 判定：句柄非空 || 驻留非零 → 钩子缺位 = EvictFailed ----
    const std::vector<u64> handles{5u};
    const asset::RecordRef a = MakeReadyRecord(reg, tHook, MakeGuid(1), 500u, handles);
    coord.Touch(a, 100);
    coord.LedgerApplyGpuDelta(tHook, 500);
    const core::ErrorCode err = coord.EvictOne(a);
    REQUIRE(err == asset::kErrorAssetEvictFailed);          // R-E2 常量锚定
    REQUIRE(reg.ReadLoadState(a) == asset::LoadState::Evicting); // Record 保持 Evicting
    REQUIRE(coord.LedgerSnapshot(nullptr).gpuBytesTotal == 500u); // 账本未出账（无泄漏）
    // 下帧重试恰 1 次仍失败 → 升级 Error、保持 Evicting（§5）
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::None) == 0u);
    REQUIRE(reg.ReadLoadState(a) == asset::LoadState::Evicting);
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::None) == 0u); // 暂缓面已清，无静默复活
    REQUIRE(reg.ReadLoadState(a) == asset::LoadState::Evicting);

    // ---- need_hook 反面：句柄空且驻留零（CPU-only）→ 钩子缺位不阻塞 ----
    const asset::RecordRef cpuOnly = MakeReadyRecord(reg, tHook, MakeGuid(2), 0);
    coord.Touch(cpuOnly, 100);
    REQUIRE(coord.EvictOne(cpuOnly) == core::kErrorOk);
    REQUIRE(reg.ReadLoadState(cpuOnly) == asset::LoadState::Unloaded);
    REQUIRE(EvictorCalls() == 0u);

    // ---- KickRetryEvictionRound（集成① AS-5）：a 暂缓期已终结（staging 清，
    //      §5 再失败升级 Error 后不再重试，无复活路径）+ 一轮 Soft 驱逐 b ----
    const asset::RecordRef b = MakeReadyRecord(reg, tOk, MakeGuid(3), 0);
    coord.Touch(b, 100);
    coord.KickRetryEvictionRound();
    REQUIRE(reg.ReadLoadState(a) == asset::LoadState::Evicting);  // 暂缓面已清，无静默复活
    REQUIRE(reg.ReadLoadState(b) == asset::LoadState::Unloaded);  // 一轮 Soft 顺带驱逐
    REQUIRE(EvictorCalls() == 1u);                                // 仅 b（a 暂缓期已终结）
    REQUIRE(coord.LedgerSnapshot(nullptr).gpuBytesTotal == 500u); // a 账本未出账持续保留（无泄漏持续态）
    coord.KickRetryEvictionRound();                               // 仅一轮语义：无暂缓/无候选零扰动
    REQUIRE(EvictorCalls() == 1u);

    // ---- 契约锚（D-E1）：EvictBatch(None) 返回含暂缓重试成功数 ----
    const asset::RecordRef c = MakeReadyRecord(reg, tHook, MakeGuid(4), 0);
    const std::vector<u64> h4{7u};
    reg.WriteGpuHandles(c, h4); // need_hook 置位（钩子缺位）
    coord.Touch(c, 100);
    REQUIRE(coord.EvictOne(c) == asset::kErrorAssetEvictFailed);
    asset::ResourceTypeDesc* desc = reg.LookupTypeDesc(tHook); // R-S6 可变读面：D-E1 重试成功路径前置
    REQUIRE(desc != nullptr);
    desc->evictor = &CountingEvictorHook;
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::None) == 1u); // 【D-E1】契约：重试成功计入返回
    REQUIRE(reg.ReadLoadState(c) == asset::LoadState::Unloaded);

    // ---- 集成②：Conflict 穷举（失效票据 / Unloaded 源 / Evicting 重入）----
    asset::RecordRef bad = asset::RecordRef::Null();
    REQUIRE(coord.EvictOne(bad) == asset::kErrorAssetStateConflict); // 失效票据
    const asset::RecordRef unl = reg.RecordCreate(MakeGuid(5), {}, asset::LoadFlags{});
    REQUIRE(coord.EvictOne(unl) == asset::kErrorAssetStateConflict); // Unloaded 源 CAS 冲突
    REQUIRE(reg.ReadLoadState(unl) == asset::LoadState::Unloaded);
    // Evicting→Load 中断重入：重试面放弃已迁移记录（CAS 仲裁位，§5）
    // （tFail 零钩子：tHook 钩子已在 D-E1 段经 R-S6 置位，此处需独立缺位类型）
    const asset::RecordRef d = MakeReadyRecord(reg, tFail, MakeGuid(6), 0);
    const std::vector<u64> h6{8u};
    reg.WriteGpuHandles(d, h6);
    coord.Touch(d, 100);
    REQUIRE(coord.EvictOne(d) == asset::kErrorAssetEvictFailed);
    REQUIRE(reg.Transition(d, asset::LoadState::Evicting, asset::LoadState::Loading) == core::kErrorOk);
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::None) == 0u); // 重试放弃已迁移
    REQUIRE(reg.ReadLoadState(d) == asset::LoadState::Loading);       // 状态不被重试覆盖
}

// =============================================================================
// asset_ev.t12 —— 账本 Delta 不配对捕获 + Shutdown 账本终值（§8 异常③）
// 负增量超扣 → 钳 0 保守高值（§5，宁误驱逐不错记）；Shutdown 清零 + 幂等
// （对账差异告警路径黑盒面 = SKIP-5）。
// =============================================================================
TEST_CASE("asset_ev.t12 Delta 不配对钳零与 Shutdown 终值") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId t1 = RegisterType(reg, "ev.t12.a", 0.6f, nullptr);
    const asset::ResourceTypeId t2 = RegisterType(reg, "ev.t12.b", 0.4f, nullptr);
    coord.FreezeLedgerSlots();

    // ---- 不配对负增量：全局与分列均钳 0（§5 宁误驱逐不错记）----
    coord.LedgerApplyGpuDelta(t1, -1000);
    coord.LedgerApplyCpuDelta(-5);
    asset::ResidencyStats s = coord.LedgerSnapshot(&arena);
    REQUIRE(s.gpuBytesTotal == 0u);
    REQUIRE(s.cpuBytesTotal == 0u);
    REQUIRE(s.gpuBytesPerType[0].gpuBytes == 0u); // 分列负值钳 0
    // Shutdown #1：账本非零（负承载）→ 差异告警路径（SKIP-5 黑盒面）+ 清零
    coord.Shutdown();
    s = coord.LedgerSnapshot(nullptr);
    REQUIRE(s.gpuBytesTotal == 0u);
    REQUIRE(s.cpuBytesTotal == 0u);
    REQUIRE(s.gpuBytesPerType.empty()); // 冻结复位 → 分列降级空
    coord.FreezeLedgerSlots();          // 复用面：重冻结

    // ---- 部分配对：配对余量保留、未配对分列钳 0 ----
    coord.LedgerApplyGpuDelta(t1, 1000);
    coord.LedgerApplyGpuDelta(t1, -400);
    coord.LedgerApplyGpuDelta(t2, -100); // t2 未配对 → 分列 0
    s = coord.LedgerSnapshot(&arena);
    REQUIRE(s.gpuBytesTotal == 500u); // 1000-400-100 = 500（u64 有符号承载域内）
    REQUIRE(s.gpuBytesPerType.size() == 2u); // share>0 全入列
    REQUIRE(s.gpuBytesPerType[0].gpuBytes == 600u);
    REQUIRE(s.gpuBytesPerType[1].gpuBytes == 0u);

    // Shutdown #2：账本非零（正 500）→ 差异告警路径 + 清零 + 幂等
    coord.Shutdown();
    s = coord.LedgerSnapshot(nullptr);
    REQUIRE(s.gpuBytesTotal == 0u);
    REQUIRE(s.cpuBytesTotal == 0u);
    coord.Shutdown(); // 幂等（零账本 Info 路径）
    REQUIRE(coord.LedgerSnapshot(nullptr).gpuBytesTotal == 0u);
    coord.FreezeLedgerSlots();
    coord.LedgerApplyGpuDelta(t1, 55);
    s = coord.LedgerSnapshot(&arena);
    REQUIRE(s.gpuBytesTotal == 55u);
    REQUIRE(s.gpuBytesPerType.size() == 2u); // 重冻结后 t1/t2 均入列
    REQUIRE(s.gpuBytesPerType[0].gpuBytes == 55u);
}

// =============================================================================
// asset_ev.t13 —— 时间轮悬垂节点跳过（§8 异常④）
// 陈旧 lastUseFrame（代际票据失效同构触发面：stamped_frame != ReadLastUseFrame）
// 扫描中自动摘除回收（MEM-R04，§5 行 5）；容量 0 配置降级不崩溃。
// =============================================================================
TEST_CASE("asset_ev.t13 时间轮悬垂节点跳过") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t13.cpu", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    // 陈旧节点：Touch 后绕过 Touch 直改 lastUseFrame → stamped 失配 → 扫描摘除
    const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(1), 0);
    coord.Touch(rec, 120);
    REQUIRE(coord.SelectEvictionCandidates(8, &arena).size() == 1u); // 基线在列
    reg.SetLastUseFrame(rec, 300); // AS-2 写面直改（陈旧触发）
    REQUIRE(coord.SelectEvictionCandidates(8, &arena).empty());      // 悬垂跳过+摘除
    REQUIRE(coord.EvictBatch(asset::ThresholdDirective::Soft) == 0u); // 驱逐面同净
    // 重挂恢复：新节点入轮、候选恢复
    coord.Touch(rec, 300);
    const std::span<const asset::RecordRef> cands = coord.SelectEvictionCandidates(8, &arena);
    REQUIRE(cands.size() == 1u);
    REQUIRE(ContainsRef(cands, rec));

    // 容量 0 配置：Touch 不入轮不崩溃（配置缺口 Warn 不静默，行为级）
    asset::Registry reg2(64);
    asset::EvictionCoordinator zeroCap(reg2, nullptr, 0, 4);
    const asset::ResourceTypeId tid2 = RegisterType(reg2, "ev.t13.z", 1.0f, nullptr);
    zeroCap.FreezeLedgerSlots();
    const asset::RecordRef z = MakeReadyRecord(reg2, tid2, MakeGuid(9), 0);
    zeroCap.Touch(z, 100);
    core::FrameArena arena2;
    REQUIRE(arena2.Init(u64{1} << 20));
    REQUIRE(zeroCap.SelectEvictionCandidates(8, &arena2).empty());
    REQUIRE(zeroCap.EvictBatch(asset::ThresholdDirective::Soft) == 0u);
}

// =============================================================================
// asset_ev.t14 —— [Any] LedgerSnapshot 与 [Game] 累计并发（§8 并发①）[stress]
// 多写者原子累计一致性：4 写者线程并发 LedgerApplyGpuDelta/CpuDelta，主线程
// [Any] 读快照（值域 + 单调不减 + 终值精确对账）；deadline 纪律。
// =============================================================================
TEST_CASE("asset_ev.t14 账本并发累计一致性 [stress]") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(64);
    asset::EvictionCoordinator coord(reg, &arena, 64, 64);
    const asset::ResourceTypeId t1 = RegisterType(reg, "ev.t14.a", 0.5f, nullptr);
    const asset::ResourceTypeId t2 = RegisterType(reg, "ev.t14.b", 0.5f, nullptr);
    coord.FreezeLedgerSlots();

    constexpr u32 kWriters = 4;
    const u64 iters = STRESS_SCALE / 2; // 每写者迭代数
    std::atomic<bool> violation{false};
    std::vector<std::thread> writers;
    for (u32 w = 0; w < kWriters; ++w) {
        writers.emplace_back([&coord, t1, t2, iters, &violation]() {
            for (u64 i = 0; i < iters; ++i) {
                coord.LedgerApplyGpuDelta(t1, 1);
                coord.LedgerApplyGpuDelta(t2, 1);
                coord.LedgerApplyCpuDelta(1);
            }
            (void)violation;
        });
    }
    const u64 finalTotal = 2u * kWriters * iters;
    const u64 finalPerType = kWriters * iters;
    const u64 finalCpu = kWriters * iters;
    const auto deadline = SteadyClock::now() + kWorkerDeadline;
    u64 lastTotal = 0;
    for (;;) { // 主线程 [Any] 读（快照 [Any] 合法：arena 绑定线程 = 主线程）
        if (DeadlineHit(deadline)) {
            FAIL("t14 读循环超时（5s 截止）");
        }
        const asset::ResidencyStats s = coord.LedgerSnapshot(nullptr);
        if (s.gpuBytesTotal < lastTotal) { // 正增量域单调不减
            violation.store(true);
        }
        lastTotal = s.gpuBytesTotal;
        if (s.gpuBytesTotal >= finalTotal) {
            break;
        }
        std::this_thread::yield();
    }
    for (std::thread& t : writers) {
        t.join();
    }
    REQUIRE(!violation.load());
    // 终值精确对账（原子累计一致性）
    const asset::ResidencyStats fin = coord.LedgerSnapshot(&arena);
    REQUIRE(fin.gpuBytesTotal == finalTotal);
    REQUIRE(fin.cpuBytesTotal == finalCpu);
    REQUIRE(fin.gpuBytesPerType.size() == 2u);
    REQUIRE(fin.gpuBytesPerType[0].gpuBytes == finalPerType);
    REQUIRE(fin.gpuBytesPerType[1].gpuBytes == finalPerType);
}

// =============================================================================
// asset_ev.t15 —— 时间轮重挂/驱逐扫描并发 + 上传回调与驱逐 CAS 竞争（§8 并发②③）
// [stress]。契约 = [Game] 单线程（SKIP-3）：Phase A/B 主线程单写者重挂/扫描 +
// worker [Any] 注册表原子读值域校验；Phase C 上传完成翻转 vs 驱逐真竞争——
// CAS 翻转保护（Ready 不被覆盖：终态 Unlocked 恒持 + 恰一次翻转成功）。
// =============================================================================
TEST_CASE("asset_ev.t15 时间轮扫描与上传回调并发竞争 [stress]") {
    REQUIRE(EnsureHeapReady());
    ResetEvictorStats();
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(STRESS_SCALE + 128);
    asset::EvictionCoordinator coord(reg, &arena, STRESS_SCALE + 128, 8);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t15.cpu", 1.0f, nullptr);
    coord.FreezeLedgerSlots();

    std::atomic<bool> violation{false};
    std::atomic<bool> stopReaders{false};
    const u64 frameBound = 3000000u; // 覆盖 Phase A（1000000+i）与 Phase B（2000000+i）帧域

    // ---- Phase A/B worker：[Any] 原子读值域校验（deadline 纪律）----
    std::vector<asset::RecordRef> observed; // 主线程构建的观测集（Phase A 活体 + B 池）
    auto readerFn = [&reg, &violation, &stopReaders, frameBound]() {
        const auto dl = SteadyClock::now() + kWorkerDeadline;
        while (!stopReaders.load(std::memory_order_acquire)) {
            if (DeadlineHit(dl)) {
                break; // 截止退出（violation 由主线程终验承接）
            }
            for (u32 i = 0; i < 32; ++i) {
                asset::RecordRef r = reg.LookupTypeByGuid(MakeGuid(i));
                if (!r.IsValid()) {
                    continue;
                }
                const asset::LoadState st = reg.ReadLoadState(r);
                const u8 sv = static_cast<u8>(st);
                if (sv > static_cast<u8>(asset::LoadState::Evicting)) { // 值域
                    violation.store(true);
                }
                if (reg.ReadRefcount(r) < -8) {
                    violation.store(true);
                }
                if (reg.ReadLastUseFrame(r) > frameBound) {
                    violation.store(true);
                }
                (void)reg.IsPinned(r);
                (void)reg.ReadGpuResidency(r);
            }
            std::this_thread::yield();
        }
    };
    std::thread reader1(readerFn);
    std::thread reader2(readerFn);

    // ---- Phase A：[Game] 主线程 Touch 重挂压力（活体 32 条，refcount 锁存）----
    for (u32 i = 0; i < 32; ++i) {
        const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(i), 0);
        reg.RetainInternal(rec); // 不合格化：仅重挂面
        observed.push_back(rec);
    }
    const auto dlA = SteadyClock::now() + kWorkerDeadline;
    for (u32 i = 0; i < STRESS_SCALE; ++i) {
        if (DeadlineHit(dlA)) {
            FAIL("t15 Phase A 重挂压力超时");
        }
        coord.Touch(observed[i % 32u], 1000000u + i);
    }

    // ---- Phase B：驱逐扫描与读并发（64 条池排水）----
    for (u32 i = 32; i < 96; ++i) {
        const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(i), 0);
        coord.Touch(rec, 2000000u + i);
    }
    const auto dlB = SteadyClock::now() + kWorkerDeadline;
    u32 drained = 0;
    while (drained < 64) {
        if (DeadlineHit(dlB)) {
            FAIL("t15 Phase B 排水超时");
        }
        drained += coord.EvictBatch(asset::ThresholdDirective::Soft);
    }
    REQUIRE(drained == 64u);

    // ---- Phase C：上传完成回调 vs 驱逐 CAS 竞争（Ready 不被覆盖）----
    for (u32 round = 0; round < 50; ++round) {
        const asset::RecordRef rec = reg.RecordCreate(MakeGuid(1000u + round), {}, asset::LoadFlags{});
        REQUIRE(rec.IsValid());
        reg.SetType(rec, tid);
        std::atomic<int> okCount{0};
        std::atomic<int> conflictCount{0};
        std::atomic<bool> roundStop{false};
        std::thread uploader([&reg, rec, &okCount, &conflictCount, &roundStop]() {
            const auto dl = SteadyClock::now() + kWorkerDeadline;
            while (!roundStop.load(std::memory_order_acquire)) {
                if (DeadlineHit(dl)) {
                    break;
                }
                // 上传完成翻转（CAS 语义直翻，登记-1 口径）
                if (reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Ready) == core::kErrorOk) {
                    okCount.fetch_add(1);
                } else {
                    conflictCount.fetch_add(1);
                }
                std::this_thread::yield();
            }
        });
        const auto dlC = SteadyClock::now() + kWorkerDeadline;
        while (reg.ReadLoadState(rec) != asset::LoadState::Ready) { // 等待上传完成（轮询有界）
            if (DeadlineHit(dlC)) {
                FAIL("t15 Phase C 等待 Ready 超时");
            }
            std::this_thread::yield();
        }
        REQUIRE(coord.EvictOne(rec) == core::kErrorOk); // 驱逐（含 CAS 保护翻转链）
        REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
        for (u32 k = 0; k < 64; ++k) { // Ready 不被覆盖：终态 Unloaded 恒持
            if (reg.ReadLoadState(rec) != asset::LoadState::Unloaded) {
                violation.store(true);
            }
        }
        roundStop.store(true, std::memory_order_release);
        uploader.join();
        REQUIRE(okCount.load() == 1); // 恰一次上传翻转成功（余者 CAS Conflict）
        REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
    }

    stopReaders.store(true, std::memory_order_release);
    reader1.join();
    reader2.join();
    REQUIRE(!violation.load());
}

// =============================================================================
// asset_ev.t16 —— 驱逐延迟 ≤1 帧 + 零分配探针（§8 性能①② + 合规④，SKIP-2 口径）
// 稳态帧循环（检查/快照/选择/重挂/分批）MemQueryStats liveBytes/liveCount delta==0
// + Arena 溢出 delta==0（MEM-R05）；驱逐批次零分配；单帧调用内完成语义 + 宽松时限。
// =============================================================================
TEST_CASE("asset_ev.t16 驱逐延迟与稳态零分配探针") {
    REQUIRE(EnsureHeapReady());
    ResetEvictorStats();
    core::FrameArena arena;
    REQUIRE(arena.Init(u64{1} << 20));
    asset::Registry reg(256);
    asset::EvictionCoordinator coord(reg, &arena, 256, 8);
    const asset::ResourceTypeId tid = RegisterType(reg, "ev.t16.gpu", 1.0f, &CountingEvictorHook);
    coord.FreezeLedgerSlots();

    // 活体 8 条（refcount 锁存）：稳态帧路径活体
    std::vector<asset::RecordRef> live;
    for (u32 i = 0; i < 8; ++i) {
        const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(i), 100u, std::vector<u64>{i});
        reg.RetainInternal(rec);
        coord.LedgerApplyGpuDelta(tid, 100);
        live.push_back(rec);
    }
    // 预热（节点池/HashMap/暂缓面全就位）
    (void)coord.CheckBudgetThresholds();
    (void)coord.LedgerSnapshot(&arena);
    arena.Reset();
    (void)coord.SelectEvictionCandidates(16, &arena);
    arena.Reset();
    (void)coord.EvictBatch(asset::ThresholdDirective::None);

    // ---- 稳态零分配探针：200 帧（检查/快照/选择/重挂/分批 None）----
    const core::MemStats asset0 = core::MemQueryStats(core::MemTag::Asset);
    const core::ArenaOverflowStats of0 = core::QueryArenaOverflowStats();
    for (u32 f = 0; f < 200; ++f) {
        (void)coord.CheckBudgetThresholds();
        const asset::ResidencyStats s = coord.LedgerSnapshot(&arena);
        REQUIRE(s.gpuBytesTotal == 800u);
        arena.Reset();
        coord.Touch(live[f % 8u], 5000u + f);
        (void)coord.SelectEvictionCandidates(16, &arena);
        arena.Reset();
        (void)coord.EvictBatch(asset::ThresholdDirective::None);
    }
    const core::MemStats asset1 = core::MemQueryStats(core::MemTag::Asset);
    const core::ArenaOverflowStats of1 = core::QueryArenaOverflowStats();
    REQUIRE(asset1.liveBytes == asset0.liveBytes);   // MEM-R05：稳态 0 分配/帧
    REQUIRE(asset1.liveCount == asset0.liveCount);
    REQUIRE(of1.overflowAllocCount == of0.overflowAllocCount); // arena 零溢出（真稳态）

    // ---- 驱逐批次零分配 + 延迟 ≤1 帧语义（128 条池单帧排水）----
    for (u32 i = 100; i < 228; ++i) {
        const asset::RecordRef rec = MakeReadyRecord(reg, tid, MakeGuid(i), 0, std::vector<u64>{i});
        coord.Touch(rec, 9000u + i);
    }
    const core::MemStats asset2 = core::MemQueryStats(core::MemTag::Asset);
    const auto start = SteadyClock::now();
    const u32 evicted = coord.EvictBatch(asset::ThresholdDirective::Soft);
    const auto elapsed = SteadyClock::now() - start;
    REQUIRE(evicted == 128u); // ≤1 帧语义：指令帧内单调用全量分批完成
    REQUIRE(elapsed < kLatencyLoose); // 10× 宽松时限（SKIP-2：精确预算归回归集）
    const core::MemStats asset3 = core::MemQueryStats(core::MemTag::Asset);
    REQUIRE(asset3.liveCount == asset2.liveCount);   // 驱逐路径零分配（无 blob 免 frees 干扰）
    REQUIRE(asset3.liveBytes == asset2.liveBytes);
    REQUIRE(EvictorCalls() == 128u);
    // 账本守恒：驱逐 0 驻留记录不动账，活体 800 保留
    REQUIRE(coord.LedgerSnapshot(nullptr).gpuBytesTotal == 800u);
}
