// =============================================================================
// Asset/hot_reload 叶（AS-8 热重载）：模块内消费面头
// 详设路径：docs/asset/hot_reload_detailed_design.md（v1.0，评审通过+冻结落卷
//           2026-11-29 批次 3；sha256 前 16 位 46d36750069b300d，派发包逐字内联）
// 契约锚点：asset 模块详设 §2.6 全部/§5 热重载失败行/§6 压测/§8 热重载行；宪法
//           ASSET-R05（资产级原子替换/句柄代际感知）· MEM-R06（旧内容 GPU 侧走
//           帧尾安全队列）· THR-R03（事件队列化）；仲裁锚点 A-ARB-3（裁决前资产
//           级原子替换唯一口径，T-5 不预设结论）；split_L1 §3 AS-8 行。
// 形态注记：模块内消费面（被 AS-11 编排调用），对外签名唯一定义点 = AS-11 asset.h
//           ——本头零重复；全部签名 internal/v1-evolving 编排面（详设 §2 ABI 行）。
// 集成缝登记（交付报告对账）：
//   H-S1 路径→GUID 反查读面桥接：经 ResolvePathToGuidFn 函数指针缝由 AS-11 注入
//        （读面归属 AS-9 开发期映射/清单索引；GpuAssemblyConfig G-S2 函数指针缝
//        同构先例）；未注入 → 反查失败事件 Warn 丢弃不静默（API-R04）；
//   H-S2 AS-3 ResubmitForReload 直调（include "asset/load_pipeline.hpp"）：其真实
//        头具象化为 LoadPipeline 类成员函数（冻结伪签名 fn 的实例承载归 AS-3 编排器）
//        ——经 config 缝注入 LoadPipeline* 实例直调（LoadPipelineConfig.registry
//        指针注入同构先例）；未注入 → 具名失败不静默（API-R04）；上游叶冻结详设
//        §2 契约语义（重走 Loading→Ready 全链/NotFound 上抛）不变；
//   H-S3 错误码 include 承接（asset_errors.h 唯一定义点，禁两处真值）：发布构建
//        具名 NotSupported 语义拒绝复用 Core 通用段 0x0001'0007（先例 = platform
//        kErrNotSupported，非私增编号）；0x0005 段经 asset_errors.h 承接；
//   H-S4 旧内容释放（HR-4 方案 A 复用 evictor 钩子面，GPU 释放单点/MEM-R06 语义
//        统一）：钩子 decodedBlock = ViewCpuBlob 当次指针票据（eviction 叶 R-S5
//        同构，禁扩散）；旧 cpuBlob 释放单点 = SetCpuBlob move-assign 先 Free 旧
//        值（OwnedBuffer 契约）。账本出账面登记（交付报告）：热重载直调钩子不经
//        AS-4 LedgerApply 出账——对账差异归 AS-11 波次裁定（R-S6 正向绑定同缝）；
//   H-S5 发布构建裁剪（HR-5 方案 A 双层）：编译期宏 KESTREL_HOT_RELOAD_DISABLED
//        裁剪订阅/触发执行体 + 运行时具名 NotSupported 语义拒绝兜底（防漏）；
//   H-S6 关停在途重载 Cancelled 标记执行面 = AS-3 PipelineDrainAndStop（AS-11
//        编排调用序，AS-3 关停语义覆盖）；本叶 HotReloadStop 仅拆除订阅/清空队列
//        （丢弃计数上报）/清除在途登记，不代行 AS-3 关停语义。
//   H-S7 同帧合并暂存承载（详设 §3 自有数据）：去重集 + 唯一 Guid 数组经
//        frameCtx.frame（FrameArena bump，MEM-R02 帧内有效）；arena 缺席/耗尽 →
//        逐事件直触发降级（合并面缺失不产生并发同 Guid——在途登记去重兜底）。
//   R-S8 对齐（主会话直修通报，2026-12-02）：Record state+generation 合并单字
//        atomic<u64>（Transition/BumpGeneration 单字 CAS）——本叶 Ready CAS 校验
//        （CommitAtomicReplace from==Ready）语义不变，全经公开 API 消费，无
//        票据代际双原子表述残留。
// 承接注记（ODR 纪律）：Guid/LoadState/AssetHandle 承接 asset.h/asset_handle.h；
//           RecordRef/FailureInfo/Registry/ResourceTypeDesc 承接 registry.hpp；
//           SubmitRequest/SubmitTicket/PipelinePriority 承接 load_pipeline.hpp；
//           core::WatchEvent/FileSystem 承接 platform.hpp——零重复定义，禁双向误判。
// 线程（THR-R01）：HotReloadStart/HotReloadStop/PumpReloadQueue/ResubmitBridge/
//           CommitAtomicReplace/PublishReloaded/AbortReload [Game]；OnWatchEvent
//           [Core Watch 回调线程]（仅 MPSC 入队，零业务处理——THR-R03）；MPSC
//           消费端 [Game] 单消费者（chan DEBUG 线程绑定）。
// 内存（MEM-R01/R05）：全量 Tag=Asset；Init 期一次性预分配（MPSC 环形缓冲/在途
//           登记槽位池——D-G6 教训：Reserve≠Size，槽位池固化 Size 实体数组/
//           排队重载向量 Reserve）；每帧 Pump 稳态零堆分配（合并暂存 FrameArena
//           bump）；AssetReloaded 事件载荷 = 载荷环槽（发布者至帧末有效，
//           C-ARB-5；gpu_assembly 先例同构）。
// =============================================================================
#pragma once

#include "asset/asset_errors.h"
#include "asset/guid.hpp"
#include "asset/load_pipeline.hpp"
#include "asset/registry.hpp"
#include "core/base_types.hpp"
#include "core/chan.hpp"
#include "core/containers.hpp"
#include "core/eventbus.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"

#include <span>
#include <string_view>

namespace engine::asset {

// ---- 错误码（H-S3：include 承接 asset_errors.h 唯一定义点；Core 通用段镜像先例 =
//      guid.hpp kErrorGuidInvalidParam）--------------------------------------------
inline constexpr core::ErrorCode kErrorHotReloadNotSupported = 0x0001'0007; // Core 通用段 NotSupported 镜像（发布构建具名拒绝，HR-5 A）

// ---- internal 常量（叶内编排面，v1-evolving）------------------------------------
inline constexpr core::u32 kHotReloadQueueCapacity = 256;    // Watch 事件 MPSC 有界容量（2 的幂，THR-R03 禁无界）
inline constexpr core::u32 kHotReloadMaxInFlight = 128;      // 在途重载登记槽位（Init 实体化，D-G6）
inline constexpr core::u32 kHotReloadMaxDeferred = 256;      // 在途同 Guid 排队上限（满载丢弃计数，HR-1）
inline constexpr core::u32 kHotReloadDedupSlots = 512;       // 同帧合并去重集槽位（FrameArena bump；≥队列容量，防满表死循环）
inline constexpr core::u32 kHotReloadPayloadRingSlots = 256; // AssetReloaded 载荷环（帧界有效期承载）
inline constexpr core::u16 kAssetReloadedEventTypeTag = 2;   // 事件 typeTag（1 = AssetLoaded 已占用，gpu_assembly GA-2）
inline constexpr std::string_view kAssetReloadedEventName = "asset.asset_reloaded"; // eventbus 注册名（GA-2 方案 A 同构）

// ---- 发布构建裁剪位（HR-5 方案 A：编译期开关，执行体见 .cpp 内分支）--------------
#if defined(KESTREL_HOT_RELOAD_DISABLED)
inline constexpr bool kHotReloadCompiledIn = false; // 发布构建：订阅/触发执行体裁剪
#else
inline constexpr bool kHotReloadCompiledIn = true;  // 开发/编辑器构建（详设 §1.2 定位）
#endif

// ---- H-S1 反查读面桥接（AS-11 Init 注入；读面归属 AS-9 开发期映射/清单索引）------
// path → Guid 反查；线程随注入实现方（读面线程契约归实现侧自持），本叶仅 [Game]
// Pump 路径调用。失败 → Result 错误码（事件丢弃计数，不静默）。
using ResolvePathToGuidFn = core::Result<Guid> (*)(std::string_view path, void* user_data);

// ---- Init 装配参数（详设 §4 初始化时序；AS-11 EnableHotReload 编排供入）----------
struct HotReloadConfig {
    Registry* registry = nullptr;               // AS-2 写/读面（[Game] Owner 侧）
    LoadPipeline* pipeline = nullptr;           // H-S2：AS-3 重载重入直调实例（ResubmitForReload 成员承载）；nullptr = 具名失败
    ResolvePathToGuidFn resolve_path = nullptr; // H-S1 反查桥接；nullptr = 事件 Warn 丢弃（不静默）
    void* resolve_user_data = nullptr;
    core::u32 max_in_flight = kHotReloadMaxInFlight; // 在途登记槽位（Init 实体化，D-G6）
};

// ---- 帧上下文（详设 §2 frameCtx 具象化；参数面承载，语义不变）----------------------
struct HotReloadFrameCtx {
    core::FrameArena* frame = nullptr; // 本帧 FrameArena（同帧合并暂存，H-S7）；nullptr = 合并降级
};

// ---- 本帧消费报表（详设 §2 ReloadPumpReport；AS-11 AssetStats/告警面板数据源）------
struct ReloadPumpReport {
    core::u32 consumed = 0;  // 本帧出队事件数
    core::u32 merged = 0;    // 同帧同 Guid 合并去重数（HR-2 方案 A）
    core::u32 triggered = 0; // 本帧触发重载数
    core::u32 deferred = 0;  // 在途同 Guid 排队数（不并发重载，详设 §5）
    core::u32 dropped = 0;   // 反查失败/排队满载丢弃数（不静默）
};

// ---- 热重载编排器（详设 §2 签名逐字；internal/v1-evolving 编排面）------------------
class HotReload {
public:
    HotReload() noexcept = default;
    HotReload(const HotReload&) = delete;
    HotReload& operator=(const HotReload&) = delete;
    ~HotReload(); // 兜底 Shutdown（幂等，详设 §4 关停行）

    // [Game]（Init 装配期一次性）：桥接缝接线 + 在途登记槽位池实体化（D-G6）+
    // AssetReloaded 事件登记（GA-2 方案 A 同构；RegisterEvent 装配期一次性，
    // 重名 DEBUG 断言）。失败不静默（API-R04）。
    [[nodiscard]] core::ErrorCode Init(const HotReloadConfig& config);

    // [Game]（Shutdown 编排，AS-11 调用序）：订阅拆除 + 队列清空 + 在途登记清除。
    // 幂等；不注销 eventbus 登记（无注销面，进程级生命周期）。
    void Shutdown() noexcept;

    // [Game]（AS-11 EnableHotReload 下发面落地执行体，详设 §2 生命周期段）：
    // watchRoots 逐根注册至 Core FileSystem.Watch 订阅（Start 建/Stop 拆）；任一
    // 根非法/不可达（Null 票据）= 具名失败并回滚已注册根（不静默空订阅，详设 §5）；
    // 发布构建 = 具名 NotSupported 语义拒绝（HR-5 A 双层兜底）。
    [[nodiscard]] core::ErrorCode HotReloadStart(std::span<const std::string_view> watch_roots);

    // [Game]：订阅拆除 → 队列清空（未处理事件丢弃并计数上报，详设 §4 关停行）→
    // 在途登记清除（Cancelled 执行面 = AS-3 PipelineDrainAndStop，H-S6）。幂等。
    void HotReloadStop() noexcept;

    // [Core Watch 回调线程] 仅入队（MPSC 有界 TryPush，零业务处理——THR-R03）；
    // 满载合并丢弃计数 + 告警（HR-1 方案 A）。
    void OnWatchEvent(core::WatchEvent event);

    // [Game] 每帧消费变更队列（详设 §4 时序逐字）：在途终态清扫 → 排队消化 →
    // 出队 + 路径→GUID 反查（H-S1）→ 同帧同 Guid 合并去重（HR-2 方案 A）→
    // ResubmitBridge 逐个触发（不并发同 Guid）。空队列 O(1)，Pump O(本帧事件数)。
    [[nodiscard]] ReloadPumpReport PumpReloadQueue(const HotReloadFrameCtx& frame_ctx);

    // [Game] 经 AS-3 ResubmitForReload 重走 Loading→Ready 全链（不另建第二管线，
    // H-S2）；成功 = 在途登记入表（防并发重载）；失败透传（MakeErr 已日志）。
    [[nodiscard]] core::Result<SubmitTicket> ResubmitBridge(Guid guid);

    // [Game] Ready 时原子替换（ASSET-R05）：Ready CAS 校验（Evicting 态替换拒绝
    // 并重排队——StateConflict 上抛，重排队归调用方，详设 §5 竞争行）→ 旧内容
    // GPU 侧经 evictor 钩子面（MEM-R06/H-S4）→ SetCpuBlob 一次性移交（旧 cpuBlob
    // move-assign 单点释放）→ version+1（单调递增，仅成功替换 +1；代际不变、
    // 句柄不变——AS-2 语义）。newContent 失败路径析构释放（随 AbortReload 丢弃语义）。
    [[nodiscard]] core::ErrorCode CommitAtomicReplace(RecordRef record, core::OwnedBuffer&& new_content);

    // [Game] AssetReloaded 发布（Core 总线，本叶唯一发布点，详设 §1.4 双发布禁令）；
    // 载荷环承载（发布者至帧末有效，C-ARB-5）。
    void PublishReloaded(Guid guid, core::u32 new_version);

    // [Game] 失败编排（详设 §5 热重载失败行逐字）：新产物丢弃（不在本函数参数面）、
    // 旧版本保持原样（Record 内容字段零触碰）、Failed 记录可查（API-R04：
    // PublishFailure 先行 → Loading→Failed 翻转，registry 冻结序）、版本号不递增。
    void AbortReload(RecordRef record, const FailureInfo& failure);

    // internal 观测面（测试/诊断）：累计丢弃事件数（队列满载 + Stop 清空 + 未启动迟到投递）。
    [[nodiscard]] core::u64 DroppedEventCount() const noexcept { return dropped_events_total_; }

private:
    enum class ReloadStage : core::u8 { Triggered = 0, PendingCommit = 1 };

    // 同帧合并去重集槽位（FrameArena bump 承载，H-S7；{0,0} = 空槽——Null Guid
    // 事件在反查后已拒，不占槽位）。
    struct DedupSlot {
        core::u64 hi = 0;
        core::u64 lo = 0;
    };

    // 在途重载登记条目（详设 §3 自有数据：per-Guid {SubmitTicket, 阶段}——防并发
    // 重载，随终态清除）。
    struct InFlightReload {
        bool in_use = false;
        Guid guid{};
        SubmitTicket ticket{}; // AS-3 提交回执；票据失效 = 终态判定源（Bump/驱逐竞争清扫）
        RecordRef record{};    // 触发期反查票据（未登记 → Null）
        ReloadStage stage = ReloadStage::Triggered; // 阶段位；终态清除面 = Commit/Abort/Sweep/Stop 四径
    };

    // [internal 编排 helpers]（全 [Game]）
    [[nodiscard]] InFlightReload* FindInFlight(Guid guid) noexcept;
    [[nodiscard]] InFlightReload* AcquireInFlight() noexcept; // 耗尽 → nullptr
    void ReleaseInFlight(InFlightReload* entry) noexcept;
    void ClearInFlightByRecord(core::u32 record_index) noexcept;
    void SweepStaleInFlight() noexcept; // 票据失效/记录 Unloaded·Failed → 终态清除（H-1 裁定 a：Failed 为可重建终态，LP-S6 口径）
    void UnwatchAll() noexcept;
    void TriggerReload(Guid guid, ReloadPumpReport& report);  // 在途去重 → 排队/桥接触发
    void ProcessDeferred(DedupSlot* dedup_table, ReloadPumpReport& report); // 排队消化（详设 §5）
    [[nodiscard]] static core::u64 DedupHash(Guid guid) noexcept;
    [[nodiscard]] static bool DedupInsert(DedupSlot* table, Guid guid) noexcept; // true = 首次插入；false = 同帧合并

    HotReloadConfig config_{};
    bool initialized_ = false;
    bool started_ = false;

    // Watch 事件队列（§3 自有数据；MPSC 有界 256，TryPush 拒绝策略——HR-1 方案 A）
    core::MPSCQueue<core::WatchEvent> queue_{kHotReloadQueueCapacity, core::OverflowPolicy::TryPush};
    core::Vector<core::WatchToken> watch_tokens_{core::MemTag::Asset, 0}; // 订阅票据（禁缓存 Core 内部句柄语义，§3）
    core::Vector<InFlightReload> in_flight_{core::MemTag::Asset, 0};      // 槽位池（Init 固化 Size 实体数组，D-G6）
    core::Vector<core::u32> in_flight_free_{core::MemTag::Asset, 0};
    core::Vector<Guid> deferred_{core::MemTag::Asset, 0};                 // 在途同 Guid 排队（不并发重载）

    core::EventId reloaded_event_id_ = core::kInvalidEventId;             // AssetReloaded 登记（Init 一次性）
    core::u32 frame_publish_count_ = 0;                                   // 载荷环游标（帧界 = PumpReloadQueue 入口复位）
    struct ReloadedPayload {                                              // AssetReloaded 载荷（v1-evolving，详设 §2 ABI 行）
        Guid guid{};
        core::u32 version = 0;
    };
    ReloadedPayload payload_ring_[kHotReloadPayloadRingSlots] = {};

    core::u64 dropped_events_total_ = 0;
};

} // namespace engine::asset
