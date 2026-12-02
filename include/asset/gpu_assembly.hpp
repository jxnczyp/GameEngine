// =============================================================================
// Asset/gpu_assembly 叶（AS-5 GPU 装配面）：模块内消费面头
// 详设路径：docs/asset/gpu_assembly_detailed_design.md（v1.0，冻结落卷 2026-11-29
//           批次 3；sha256 前 16 位 d414bee945cd10d0，派发包逐字内联）
// 契约锚点：asset 模块详设 §2.3/§3.2/§4.2/§5/§6/§8；宪法 ASSET-R06 · MEM-R05/R06 ·
//           GPU-R05 · API-R04 · T-1 硬性义务（0.0 份额+空装配直通，详设 §5 结论）；
//           split_L1 §3 AS-5 行。
// 形态注记：本叶为模块内消费面（被 AS-3 消息面供给、AS-11 Init 桥接装配），对外
//           签名唯一定义点在 AS-11 asset.h——本头零重复；全部签名 internal/
//           v1-evolving 编排面（详设 §2 ABI 稳定标记行）。
// 集成缝登记（交付报告对账；缺口面均待上游契约头落位后 include 承接迁移）：
//   G-S1 GpuAssemblyMessage：消费侧消息值类型——AS-3 message_pipe 契约头未落位，
//        叶前缀镜像承载（陷阱 #5 跨叶同名防冲突；落位后对账迁移）；
//   G-S2 AS-3 PollAssemblyBatch/再提交通道、AS-4 KickRetryEvictionRound 桥接：
//        经 GpuAssemblyConfig 函数指针缝由 AS-11 注入（详设 §4 Init 编排；上游
//        实现尚不存在，集成正确性由簇级编译验证承接）；
//   G-S3 GpuAssemblyHookOutput：gpuAssembler 钩子 void* record 指向目标（产出承接
//        槽）——asset_type_hooks.h 未落位，本头镜像承载钩子↔本叶接缝（registry
//        R-S2 同构；契约头落位后对账迁移）；
//   G-S4 错误码 include 承接（迁移批，主会话裁定 2026-12-02）：asset_errors.h
//        唯一定义点已落位，本地镜像常量撤除——0x0005'0006 详设给定 / 0x0005'0005
//        Core §7 终态锚定（core_module_detailed_design.md §7 账本）/ 0x0005'000B
//        StateConflict / 0x0001 段通用镜像，值序均与真值头一致（禁两处真值）。
//   D-G3 GA-5 方案 A 承载：回调线程 CAS 翻转 + [Game] 帧首排水（DrainPendingReady）
//        执行 WriteGpuHandles 与 AssetLoaded 发布；硬性序约束：同一排水批内必须先
//        WriteGpuHandles 再 AssetLoaded 发布（批内序不可换——下游凭事件取
//        ViewGpuHandles，事件后行保证取面非空，序倒置=可观测违约）；"Ready 先可见、
//        句柄后落"一帧内窗口为方案 A 固有语义（裁定批复，不重开权衡）。
//   D-G4 钩子已建 RAHI 资源在"上传完成晚于驱逐"丢弃路径无人承接——AS-11 波次对账项
//        （驱逐兜底口径归 AS-11 统计复核 + asset_errors.h 波次统一收口）；本叶维持
//        丢弃路径 Warn 不静默。
//   D-G5 RAHI 回调 trampoline 形态（簇级编译返修裁定）：UploadTrampoline 保持
//        static、经 userData（稳定槽位指针）反查 owner 实例后转发实例编排入口
//        （OnUploadComplete/OnUploadFailed）；InFlightEntry.owner 反查位由提交期
//        写入；零全局态、零新增对外面。
//   D-GA-1（返修裁定）：OnUploadComplete 契约序 = 登记销毁 → Ready 翻转（CAS 先行）
//        → Push 转投；CAS 失败（驱逐/失效票据竞争）不 Push，Warn 不静默（D-G4 承接，
//        AS-11 对账）；翻转成功但 Push 失败（容量极端）仍 D-G4 Warn 口径。
//   D-GA-2（裁定）：重试链双径——首败（去重位未置）保持全链；再败（位已置）跳过
//        PublishFailure（registry「此后不可变」冻结契约，asset-B tested 不动），仅
//        Transition(Loading→Failed)（failure_published 已置位，配对守卫满足）+
//        Error 不静默；不再 Kick、不再武装重试（重试恰 1 次；详设 §4 行 91「再失败
//        保持 Failed{UploadFailed}」逐字 + registry 不可变契约双锚）。
//   D-G6（主会话直修，2026-12-02）：Init 期槽位池须固化 Size 实体数组——Reserve 不增
//        Size，仅 Reserve 时 AcquireInFlight 经 free_slots_ 弹槽索引空 Size 容器
//        越界（t02 首执行暴露，lldb 实锤）；直修为 Init 循环 Push(InFlightEntry{})
//        默认初始化（in_use=false/owner=nullptr），注记「槽位池=固化 Size 实体数组」；
//        pending_/free_slots_ 经 Push 增长无此问题（教训：Reserve≠Size，槽位池模式
//        固化池必须实体化——eviction 时间轮同构口径）。
//   D-GA-7（主会话直修裁定，2026-12-02）：AssemblyCommitOne 排队失败路径统一资产域
//        失败码——PublishFailure{UploadFailed} 是失败事实唯一资产域承载，commit 返回
//        kErrorAssetUploadFailed（RAHI 原始域码仅诊断：OnUploadFailed 参数 + Log，
//        不静默）。
//   R-S8 对齐（主会话直修通报，2026-12-02）：Record state+generation 合并单字
//        atomic<u64>（低 8 位 state/高位 gen），Transition/BumpGeneration 单字 CAS
//        ——本叶翻转/CAS 失败丢弃语义（D-GA-1）与失效票据防护（OnUploadFailed
//        Unloaded 读）在单字口径下不变；本叶无「state/generation 双原子」表述残留。
// 线程（THR-R01）：ProcessAssemblyBudget/AssemblyCommitOne/钩子调用/直通判定/
//           在途登记写面 [Game]；OnUploadComplete/OnUploadFailed [RAHI 回调线程]
//           （翻转经 AS-2 原子 CAS；AssetLoaded 发布转投 [Game] 队列——详设 §9
//           GA-5 方案 A）；Hook 线程契约逐字对齐 asset_type_hooks.h（[Game]）。
// 内存（MEM-R01/R05）：全量 Tag=Asset；Init 期一次性预分配（在途登记/待发布队列
//           槽位池，槽位指针稳定不迁移）；装配路径稳态零堆分配（MEM-R05）；增长
//           期分配计入 AssetStats；RAHI 句柄所有权归 Record、销毁权归 AS-4
//           evictor（§3 所有权行，本叶零 Destroy 调用）。
// =============================================================================
#pragma once

#include "asset/asset_errors.h"
#include "asset/decoders.hpp"
#include "asset/registry.hpp"
#include "core/base_types.hpp"
#include "core/containers.hpp"
#include "core/eventbus.hpp"
#include "core/memory.hpp"
#include "rahi/rahi_abi.h"

#include <mutex>
#include <span>
#include <string_view>

namespace engine::asset {

// ---- 错误码：include 承接（asset_errors.h 唯一定义点；G-S4 迁移批，禁两处真值）----
// 0x0005'0005 DecodeFailed（Core §7 终态锚定，D-G2 升格）/ 0x0005'0006 UploadFailed
// （详设 §2/§5 给定）/ 0x0005'000B StateConflict / 0x0001'0001~0002 Core 通用段。

// ---- internal 常量（叶内编排面，v1-evolving）------------------------------------
inline constexpr core::u32 kGpuAssemblyMaxHookHandles = 16;              // 钩子单次产出句柄上限（零分配承接槽）
inline constexpr core::u32 kGpuAssemblyMaxCommitBatch = 64;              // 单帧批暂存上限（1ms 截断归 AS-3 侧）
inline constexpr core::u32 kGpuAssemblyDefaultMaxInFlight = 256;         // 在途登记容量默认值（Init 预分配固化）
inline constexpr core::u32 kGpuAssemblyPayloadRingSlots = 1024;          // AssetLoaded 载荷环（帧界有效期承载；与事件总线
                                                                         // 单帧 ≤1000 告警阈值同量纲对齐，裁定批复）
inline constexpr core::u16 kAssetLoadedEventTypeTag = 1;                 // 事件 typeTag（载荷 = 句柄票据 8B）
inline constexpr std::string_view kAssetLoadedEventName = "asset.asset_loaded"; // eventbus 注册名（GA-2 方案 A）

// ---- gpuAssembler 钩子产出承接槽（G-S3 缝；零分配固定容量）------------------------
// 钩子签名（ResourceTypeDesc.gpuAssembler，[Game]）的 void* record 指向目标：
// 钩子产出句柄值集 + 上传描述；srcData 由本叶挂接（解码产物）；errorCtx 非空 =
// 钩子执行失败（原始上下文，§5 钩子失败行不静默）。
struct GpuAssemblyHookOutput {
    core::u64 gpuHandles[kGpuAssemblyMaxHookHandles] = {}; // RAHI 句柄值集（经 AS-2 WriteGpuHandles 落 Record，
                                                           // 写侧叶归属 AS-5；所有权归 Record、销毁权归 AS-4）
    core::u32 handleCount = 0;
    rahi::UploadDesc upload{}; // 上传描述（dst/mip 元数据 = 导入器离线决策执行位，详设 §7）
    FixedStr256 errorCtx{};    // 失败原因链（D-4 截断规则同构；非空 = 失败）
};

// ---- 消费侧消息值类型（G-S1 缝；AS-3 落位后对账迁移）------------------------------
struct GpuAssemblyMessage {
    RecordRef record{};                  // AS-2 有效票据（AS-3 供入，按代际重铸）
    ResourceTypeId type = kResourceTypeInvalid;
    core::OwnedBuffer cpuBlob{};         // 解码产物一次性移交（Tag=Asset；§3 所有权链）
    LoadFlags flags{};                   // 解码分支位透传（钩子 ctx 承载）
    core::FrameArena* scratch = nullptr; // 钩子 scratch（任务生命周期，禁跨任务持有）
};

// ---- 帧上下文（详设 §2 frameCtx 具象化；参数面承载，语义不变）----------------------
struct GpuAssemblyFrameCtx {
    core::FrameArena* frame = nullptr; // 本帧 FrameArena（批暂存帧内有效，MEM-R02）
};

// ---- 本帧消费报表（详设 §2；AS-11 AssetStats.mainThreadAssemblyMsLastFrame 数据源）--
struct AssemblyConsumeReport {
    core::u32 consumed = 0;  // 本帧消费条数
    double assemblyMs = 0.0; // 装配耗时 ms（GA-4 方案 A：含 gpuAssembler 执行全程）
};

// ---- 桥接缝函数指针类型（G-S2；AS-11 Init 装配期注入）------------------------------
// [Game] 取一批装配消息（≤max 条），返回实际填充数；1ms 预算截断/顺延归 AS-3 侧。
using PollBatchFn = core::u32 (*)(GpuAssemblyMessage* out, core::u32 max, void* user_data);
// AS-3 再提交通道（详设 §4 失败行"自动重试 1 次"执行位）；G-S2 线程裁定（主会话
// 2026-12-02）：投递语义（回调线程可调 = 仅投递请求），[Game] 帧界代执行（AS-11
// 注入投递闭包；AS-3 内部链含 [Game] 单写者面，不可回调线程直调）。
using RetryResubmitFn = void (*)(RecordRef record, void* user_data);
// AS-4 KickRetryEvictionRound 一轮触发（详设 §4 失败行）；G-S2 线程裁定同型：投递
// 语义（回调线程可调 = 仅投递请求），[Game] 帧界代执行（AS-11 注入投递闭包；AS-4
// 时间轮/registry [Game] 单写者写面不可回调线程直调）。
using KickEvictionFn = void (*)(void* user_data);

// ---- Init 装配参数（详设 §4 初始化行：钩子经 Init 桥接；本叶无自有线程）------------
struct GpuAssemblyConfig {
    Registry* registry = nullptr;             // AS-2 写/读面（[Game] Owner 侧）
    rahi::RhiDevice* device = nullptr;        // RAHI EnqueueUpload 通道（GPU-R05）
    PollBatchFn poll_batch = nullptr;         // AS-3 PollAssemblyBatch 桥接（[Game]）
    void* poll_user_data = nullptr;
    RetryResubmitFn retry_resubmit = nullptr; // AS-3 再提交通道桥接（投递语义，[Game] 帧界代执行）
    void* retry_user_data = nullptr;
    KickEvictionFn kick_eviction = nullptr;   // AS-4 驱逐一轮桥接（投递语义，[Game] 帧界代执行）
    void* kick_user_data = nullptr;
    core::u32 max_in_flight = kGpuAssemblyDefaultMaxInFlight; // 在途登记容量（Init 预分配）
};

// ---- GPU 装配编排器（详设 §2 签名逐字；internal/v1-evolving 编排面）----------------
class GpuAssembly {
public:
    GpuAssembly() noexcept = default;
    GpuAssembly(const GpuAssembly&) = delete;
    GpuAssembly& operator=(const GpuAssembly&) = delete;
    ~GpuAssembly(); // 兜底 Shutdown（幂等，详设 §4 销毁行）

    // [Game]（Init 装配期）：桥接缝接线 + 槽位池一次性预分配（槽位指针稳定不迁移）；
    // AssetLoaded 事件登记（GA-2 方案 A）。失败不静默（API-R04）。
    [[nodiscard]] core::ErrorCode Init(const GpuAssemblyConfig& config);

    // [Game]（Shutdown 编排，AS-11 调用序）：在途登记/待发布队列清空（未完成上传
    // 的 Record 已由管线关停标 Cancelled/Failed；不触 RAHI Destroy——THR-R09 口径，
    // 关停在途上传编排归 AS-3/AS-11）。幂等。
    void Shutdown() noexcept;

    // [Game] 每帧调用（详设 §2/§4.2）：先 [Game] 排水完成项（句柄写面 + AssetLoaded
    // 发布）→ 经 AS-3 桥接取 ≤1ms 批量 → 逐条 AssemblyCommitOne；1ms 截断/顺延由
    // AS-3 消息侧执行，本叶只按批消费（§5）。
    [[nodiscard]] AssemblyConsumeReport ProcessAssemblyBudget(const GpuAssemblyFrameCtx& frame_ctx);

    // [Game] 单消息编排（详设 §2）：CPU-only 直通判定 → 直通 / gpuAssembler 钩子 →
    // EnqueueUpload；失败路径不静默（API-R04）。
    [[nodiscard]] core::ErrorCode AssemblyCommitOne(GpuAssemblyMessage& message);

    // [Game] RAHI EnqueueUpload（GPU-R05 单块 ≤16MB 分块）+ 完成回调注册；排队失败
    // 视同上传失败（§5 上传失败行同径）。
    [[nodiscard]] core::ErrorCode EnqueueAndArmUpload(RecordRef record, const rahi::UploadDesc& upload);

    // [RAHI 回调线程] 上传完成编排（D-GA-1 契约序）：在途登记销毁 → Ready 翻转（经
    // AS-2 原子 CAS，GA-5 方案 A；翻转先行，CAS 失败不转投——D-G4 承接）→ 句柄/
    // 发布转投 [Game] 队列（本帧排水执行）。
    void OnUploadComplete(RecordRef record);

    // [RAHI 回调线程] 上传失败编排（D-GA-2 双径）：首败 = PublishFailure{UploadFailed}
    // → Failed 翻转 → AS-4 驱逐一轮（投递）→ 武装去重位 + AS-3 再提交恰 1 次；再败 =
    // 跳过 PublishFailure（registry 不可变冻结契约）仅翻转 + Error 不静默。
    void OnUploadFailed(RecordRef record, core::ErrorCode rahi_error);

    // [Game] CPU-only 直通判定（T-1 表达位，§5 结论①）：双条件数据驱动（空
    // gpuAssembler && share==0.0），零特判类型清单；每消息 O(1) 双读面。
    [[nodiscard]] bool IsCpuOnlyPassthrough(ResourceTypeId type_id);

    // [Game] CPU-only 直通提交（T-1 表达位，§5 结论②）：不调 EnqueueUpload、不产
    // gpuHandles；解码产物落 Record.cpuBlob → Transition(→Ready) → Publish
    // AssetLoaded（统一发布点，不因直通分叉）。
    // 具象化注记（D-G1）：详设伪签名 fn CommitCpuOnly(RecordRef) 缺 blob/flags
    // 承载参数——以消息引用承载参数面，语义不变。
    [[nodiscard]] core::ErrorCode CommitCpuOnly(GpuAssemblyMessage& message);

private:
    // 在途登记表条目（§3 自有数据：RecordRef + 上传句柄票据，随完成/失败销毁）。
    struct InFlightEntry {
        bool in_use = false;
        GpuAssembly* owner = nullptr; // D-G5：静态 trampoline 经 userData 槽位反查实例（零全局态，Shutdown 前 in_use=false）
        RecordRef record{};
        ResourceTypeId type = kResourceTypeInvalid;
        ErasedLoadHandle ticket{}; // AssetLoaded 事件载荷票据（GA-2 方案 A，[Game] 提交期分配）
        core::u64 gpuHandles[kGpuAssemblyMaxHookHandles] = {}; // 钩子产出，完成排水期落 Record
        core::u32 handleCount = 0;
        core::u32 pendingChunks = 0;        // 分块计数（GPU-R05；归零 = 全部完成）
        rahi::UploadTicket firstTicket{};   // 首块票据（诊断登记位；Cancel 归 AS-3/AS-11 关停编排）
    };

    // 待发布完成项（回调线程 → [Game] 排水的转投承载，GA-5 方案 A）。
    struct PendingReady {
        RecordRef record{};
        ErasedLoadHandle ticket{};
        core::u64 gpuHandles[kGpuAssemblyMaxHookHandles] = {};
        core::u32 handleCount = 0;
    };

    void DrainPendingReady();                                          // [Game] 完成项排水（句柄写面+发布）
    void PublishAssetLoaded(ErasedLoadHandle ticket);                  // [Game] AssetLoaded 唯一发布点
    [[nodiscard]] core::ErrorCode PublishHookFailure(RecordRef record, std::string_view ctx_text); // §5 钩子失败行
    [[nodiscard]] InFlightEntry* FindInFlight(RecordRef record) noexcept; // 前置：持锁
    [[nodiscard]] InFlightEntry* AcquireInFlight() noexcept;           // 前置：持锁；耗尽 → nullptr
    void ReleaseInFlight(InFlightEntry* entry) noexcept;               // 前置：持锁
    static void UploadTrampoline(rahi::UploadTicket ticket, core::ErrorCode result, void* user_data) noexcept;
    static core::u64 RetryKey(RecordRef record) noexcept;              // 重试去重位键（index+generation 复合）

    // 桥接缝（G-S2；Init 接线）
    Registry* registry_ = nullptr;
    rahi::RhiDevice* device_ = nullptr;
    PollBatchFn poll_batch_ = nullptr;
    void* poll_user_data_ = nullptr;
    RetryResubmitFn retry_resubmit_ = nullptr;
    void* retry_user_data_ = nullptr;
    KickEvictionFn kick_eviction_ = nullptr;
    void* kick_user_data_ = nullptr;
    core::u32 max_in_flight_ = 0;

    // 在途登记表（§3 自有数据；Init 期 Reserve 固化 → 槽位指针稳定，可安全入 RAHI
    // 回调 userData；互斥保护：[Game] 提交/排水 × 回调线程完成/失败，THR-R03 有界）
    mutable std::mutex mutex_;
    core::Vector<InFlightEntry> entries_{core::MemTag::Asset, 0};
    core::Vector<core::u32> free_slots_{core::MemTag::Asset, 0};
    core::Vector<PendingReady> pending_{core::MemTag::Asset, 0};
    core::HashMap<core::u64, core::u8> retry_bits_{core::MemTag::Asset, 0}; // 重试去重位（§3，随终态清除）

    // AssetLoaded 发布面（GA-2 方案 A：载荷 = 句柄票据；环槽承载"发布者保证至帧末
    // 有效"契约；仅 [Game] 写）
    core::EventId asset_loaded_event_id_ = core::kInvalidEventId;
    core::u32 frame_publish_count_ = 0; // 单帧发布计数（载荷环覆盖检测 + 槽位取模；帧界 = ProcessAssemblyBudget 入口复位）
    ErasedLoadHandle payload_ring_[kGpuAssemblyPayloadRingSlots] = {};

    core::u32 consecutive_over_budget_ = 0; // PERF-R04 连续超限计数（§5 告警流程）
};

} // namespace engine::asset
