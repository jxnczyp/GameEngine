// =============================================================================
// Asset/load_pipeline 叶（AS-3 异步加载管线）：模块内消费面头
// 详设路径：docs/asset/load_pipeline_detailed_design.md（v1.0，评审通过+冻结落卷
//           2026-11-29 批次 3；sha256 前 16 位 2314a15c31603006，派发包逐字内联）
// 契约锚点：asset 模块详设 §2.2（Load/LoadErased 共用管线——ST-ARB-4 口径）/§3.2/
//           §4.2/§4.4；宪法 ASSET-R02/R04/R06 · THR-R03/R04 · MEM-R05 · C-ARB-6；
//           契约锚点 = IO 线程池 + 有界 MPSC + 依赖 DFS；split_L1 §3 AS-3 行。
// 形态注记：模块内消费面（被 AS-8/AS-11 调用），对外签名唯一定义点在 AS-11
//           asset.h——本头零重复；全部签名 v1-evolving/internal 编排面。
// 集成缝登记（交付报告对账；缺口面均待上游契约头落位后 include 承接迁移）：
//   LP-S1 消息值类型：消费侧 GpuAssemblyMessage 承载自 asset/gpu_assembly.hpp
//         （G-S1 对齐——AS-5 镜像承载，本叶供入同型，禁两处真值；message_pipe
//         契约头落位后对账迁移）。消息 scratch 恒 nullptr（IO 线程绑定 FrameArena
//         禁跨线程移交，DecodeContext.scratch 契约缝随 asset_type_hooks.h 对账）；
//   LP-S2 PollAssemblyBatch 具象化：详设伪签名 fn PollAssemblyBatch(CommitPointCtx)
//         -> AssemblyBatch 以 PollBatchFn 签名档位承载（D-G1 先例）——out 批量数组
//         + 返回实际填充数；CommitPointCtx 具象化为 user_data 参数面；1ms 硬截断
//         （P-3 方案 A）+ 超额留队顺延（进度不回退）；
//   LP-S3 PipelineStart 具象化：ioThreadQuota 经 LoadPipelineConfig.ioThreadQuota
//         供入（GpuAssemblyConfig 同构），registry/manifest/schema 绑定一并桥接；
//   LP-S4 kErrorAssetCancelled 申请记法（0x0005'000F）：关停在途/取消链终态承载
//         （LoadState v1-frozen 五态无 Cancelled——终态 = Failed{Cancelled}，句柄
//         可查）；asset_errors.h 增补后 include 承接迁移（禁两处真值，编号权 AS-11）；
//   LP-S5 依赖边来源：DFS 消费 AS-2 ViewDeps 读面（deps 由 AS-11 经 RecordCreate
//         供入）；v1 依赖面未落位时链为单节点退化（严格拓扑门控随 AS-11 演进，
//         入队序 = 逆拓扑近似）；链内失败传播沿 DFS 逆边即时广播，保留最深失败码
//         （P-5 方案 A）；
//   LP-S6 RetryResubmitFn 线程契约注记（主会话注入义务，2026-12-02）：本叶再提交
//         通道 = 投递语义（[RAHI 回调线程] 可调 = 仅入队请求，零 registry 写面），
//         [Game 提交点] 帧界代执行（PollAssemblyBatch 入口排水）；去重判别与
//         gpu_assembly D-GA-2 对齐——首败武装恰 1 次再提交（AS-5 retry_bits 单次
//         武装），本叶收 Failed 态请求 → Failed→Loading 翻转 + 全链重走；
//         Loading/Ready 态请求跳过（再败保持 Failed 不再提交——D-GA-2 双径 +
//         registry「failure 此后不可变」冻结契约）；
//   LP-S7 LoadSync [Game] 直调 AS-9 [IO] 读面：与 persistence/FileSystem DEBUG
//         IO 线程断言存在口径张力（ASSET-R02 白名单执行体豁免位），提请主会话裁定；
//   LP-S8 LookupTypeDesc [Game] 标注 vs 本叶 [IO] 调用位（本叶详设 §3 逐字「Hook
//         指针来自 AS-2 LookupTypeDesc 读面」）——注册表 Init 期冻结后类型表只读，
//         建议读面放宽 [Any]，提请主会话裁定；
//   LP-S9 分块解码粒度：LoadChunked 单块整段交 loader（P-4 方案 A 串行逐块），
//         块级 schema/版本取首块头解析；格式级多块重组随 AS-9 演进；
//   LP-S10 CancelByTicket 的依赖者自身 Retain 释放归调用方（AS-11 门面），本叶
//         不触 RefDelta/RetainInternal 写面（所有权模型 §3）；
//   LP-S11（缺陷返修单 2026-12-02，主会话闸门 t02 实证）：chan 单消费者绑定契约
//         × 关停排残越权——MPSC 消费端绑定的队列，排残必须由绑定线程自排，跨线程
//         TryPop 在 DEBUG 必 abort（ChanBindOrAssert）。承载：IoWorkerMain 退出路径
//         自排自身三队列残项（仅计数丢弃，dropped_by_workers_ 原子汇总），主线程
//         侧保留的排残面仅限消费端恒为 [Game] 的 assembly_/retry_queue_；槽位取消
//         终态仍由 PipelineDrainAndStop 在途槽位遍历 FinalizeChain 承载；
//   LP-S12（缺陷返修单 2026-12-02，主会话闸门 ASAN t26 实证）：成员指针生命周期 =
//         Start 期注入——Start 前可达路径（未启动 Warmup 失败仍生成可查终态 Record，
//         API-R04）禁直用 registry_，经 config 契约面承载（AttachConfig 预注入 internal
//         编排面 + PipelineStart 缓存；registry_/config_.registry 双空 = Log+跳过防御位）。
//         冻结 §2 签名面零变化（AttachConfig 属 LP-S3 同族 internal 具象化面）；
//   LP-S13（缺陷返修单 2026-12-02，H-1 修法 a 连带暴露，t07 黑盒实证）：终态去重面
//         = 状态字 + 发布账双读，单读有缝——首发 Failed 后经 ResubmitForReload 翻回
//         Loading 再败，状态守卫（st==Loading）放行即双 PublishFailure → registry
//         「此后不可变」配对守卫 DEBUG abort。承载取 AS-5 D-GA-2 同族口径（registry
//         无发布账读面——ReadFailure 为状态门控读面，state≠Failed 恒返回空值，
//         registry.cpp:201；叶内发布账位与 gpu_assembly retry_bits_ 同构：
//         index+generation 复合键，发布前查账、命中 = 再败保持首发失败信息仅翻转）。
//         账簿随驱逐代际递增换键（D-R1：驱逐后 GUID 可重载重发布）。
// 线程（THR-R01）：Submit*/Resubmit/Cancel/PipelineStart/DrainAndStop [Game]；
//         PollAssemblyBatch [Game 提交点]；IO 段（读包/迁移/解码/装配投递/取消
//         翻转）[IO 线程]——模块自建（C-ARB-6，THR-R06 白名单 src/asset/io/ 登记
//         口径：本叶落位 src/asset/，线程创建符号取花括号初始化形态 + profiler
//         sampling_thread_lifecycle 先例，目录口径提请主会话登记）；
//         RetryResubmitTrampoline [RAHI 回调线程·投递语义]（LP-S6）。
// 内存（MEM-R01/R05）：全量 Tag=Asset；槽位池/队列构造期一次性预分配固化（固化
//         Size 实体数组——D-G6 教训：Reserve≠Size）；稳态提交/轮询/消费路径零堆
//         分配；增长面（槽位池耗尽拒绝/guid 反查表插入）= 非稳态路径。
// =============================================================================
#pragma once

#include "asset/asset_errors.h"
#include "asset/gpu_assembly.hpp"
#include "asset/migrator.hpp"
#include "asset/persistence.hpp"
#include "asset/registry.hpp"
#include "core/base_types.hpp"
#include "core/chan.hpp"
#include "core/containers.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"

#include <array>
#include <atomic>
#include <mutex>
#include <span>
#include <thread>

namespace engine::asset {

// ---- internal 常量（叶内编排面，v1-evolving）------------------------------------
// 有界 MPSC 容量（THR-R03）/ 饥饿阈值告警（§5）/ 恢复阈值（迟滞，internal）/ P-2 方案 A 固定 2：
inline constexpr core::u32 kPipelineQueueCapacity = 1024, kPipelineStarvationThreshold = 512,
    kPipelineResumeThreshold = 384, kPipelineDefaultIoThreads = 2;
// 依赖链上限（超限 Warn 截断）/ DFS 单帧依赖浅拷贝上限 / 槽位池固化容量 / 再提交通道容量 / IO 线程配额上限：
inline constexpr core::u32 kPipelineMaxChainNodes = 64, kPipelineMaxFrameDeps = 16,
    kPipelineMaxSubmissions = 256, kPipelineRetryQueueCapacity = 128, kPipelineMaxIoWorkers = 8;
// IO 线程 scratch arena（逐任务 Reset，MEM-R02 帧界口径）：
inline constexpr core::u64 kPipelineIoScratchBytes = 1u << 20;

// LP-S4 已收录真值头（主会话裁定 2026-12-02）：kErrorAssetCancelled = 0x0005'000F
// 经 asset/asset_errors.h include 承接（本文件 :56），本处不再定义（禁两处真值）。

// ---- 提交面值类型（详设 §2 逐字）------------------------------------------------

enum class PipelinePriority : core::u8 { Normal = 0, Warmup, PriorityHigh }; // Warmup 饥饿时降级暂停

struct SubmitRequest {
    asset::Guid guid{};
    LoadFlags flags{};
    PipelinePriority priority = PipelinePriority::Normal;
};

using SubmitTicket = ErasedLoadHandle; // 统一提交回执（ST-ARB-4：管线内部零类型感知）
using CpuBlobRef = core::OwnedBuffer;  // LoadSync CPU 块一次性移交承载（具象化注记：详设伪签名
                                       // CpuBlobRef 无所有权语义，取 OwnedBuffer 值移交）

struct DrainReport {               // PipelineDrainAndStop 关停报表（§5 关停行）
    core::u32 cancelledCount = 0;  // 未完成标 Cancelled 的在途提交数
    core::u32 droppedMessages = 0; // 装配/提交队列残留丢弃条数（CPU 残余清点，§4.4）
};

struct LoadPipelineSchemaBinding {   // schemaId → ResourceTypeId 桥接（AS-11 Init 供入：
    core::u32 schemaId = 0;          // AS-11 持类型注册面，绑定关系随类型注册装配）
    ResourceTypeId typeId = kResourceTypeInvalid;
};

struct LoadPipelineConfig {          // LP-S3 具象化（GpuAssemblyConfig 同构）
    Registry* registry = nullptr;    // AS-2 写/读面（[Game] Owner 侧）
    ManifestHandle manifest{};       // AS-9 清单句柄（AS-11 OpenManifest 供入，[IO] 只读共享）
    core::u32 ioThreadQuota = kPipelineDefaultIoThreads; // P-2 方案 A 固定 2（0 → 默认值）
    std::span<const LoadPipelineSchemaBinding> schemaBindings{};
};

// ---- 加载管线编排器（详设 §2 签名逐字；internal/v1-evolving 编排面）----------------
class LoadPipeline {
public:
    LoadPipeline() noexcept = default;
    LoadPipeline(const LoadPipeline&) = delete;
    LoadPipeline& operator=(const LoadPipeline&) = delete;
    ~LoadPipeline(); // 兜底关停（未排空即析构 = 先 DrainAndStop，§4.4）

    // [Game]（AS-11 编排）：IO 线程池启动 + MPSC 容量 1024 建立 + 槽位池固化（§4）；
    // 失败不静默（API-R04）。重复启动拒绝。
    [[nodiscard]] core::ErrorCode PipelineStart(const LoadPipelineConfig& config);

    // [Game]（LP-S12 internal 编排面）：Start 前配置预注入——未启动面失败路径
    // （Warmup 失败仍生成可查终态 Record）以 config.registry 承载 AS-2 写面；
    // Start 时全量覆盖缓存。幂等，可重复调用。
    void AttachConfig(const LoadPipelineConfig& config) noexcept;

    // [Game]（详设 §4.4）：停产排空 → 未完成标 Cancelled → 线程 join → CPU 残余清点
    // （GPU 侧归 Renderer 关停段，本叶不触 RAHI Destroy——§1.4）。幂等。
    [[nodiscard]] DrainReport PipelineDrainAndStop() noexcept;

    // [Game] O(依赖图登记) 无 IO（§6 <2µs）；Guid 未登记 → NotFound 上抛；重复提交 =
    // 复用在途 Record（计数语义数据位在 AS-2）；环 → PublishFailure{DependencyCycle}
    // + 整链取消（ASSET-R04）+ 提交面 Err。
    [[nodiscard]] core::Result<SubmitTicket> SubmitLoad(const SubmitRequest& request);

    // [Game]（ST-ARB-4 增补落点）：分块渐进提交；显式对普通资产保持 NotChunked
    // （W-A2 决议 A）；进度仅经状态轮询可见，零事件发布面（§2/§8 合规行）。
    [[nodiscard]] core::Result<SubmitTicket> SubmitLoadChunked(const SubmitRequest& request);

    // [Game] 同步执行体（ASSET-R02 白名单专用；调用点合法性核对归 AS-11）：只产 CPU
    // 块，不走装配消息、不建 Record（§2）。LP-S7 断言口径缝见头注。
    [[nodiscard]] core::Result<CpuBlobRef> SubmitLoadSync(const SubmitRequest& request);

    // [Game]（§2）：低优先级批量；失败仍生成 Loading→Failed Record（GetLoadState/
    // GetFailure 可查，API-R04），不计入 Failed 告警面板（预热失败非用户路径，面板归 AS-11）。
    void SubmitWarmup(std::span<const SubmitRequest> requests) noexcept;

    // [Game 提交点]（LP-S2）：AS-5 每帧调用——再提交通道帧界代执行（LP-S6）→ 按
    // 1ms 预算批量取出装配消息，超额留队顺延（进度不回退，P-3 方案 A）；逐消息
    // SetType 落账（写侧 AS-3 [Game] 面归位）。
    [[nodiscard]] core::u32 PollAssemblyBatch(GpuAssemblyMessage* out, core::u32 max) noexcept;

    // [Game]（ASSET-R04）：依赖者取消沿 DFS 逆边整链广播（终态于 IO 段阶段边界
    // 执行，Cancelled 不覆盖已 Ready 翻转——§8 并发行）；依赖者自身 Retain 释放
    // 归调用方（LP-S10）。
    void CancelByTicket(SubmitTicket ticket) noexcept;

    // [Game]（AS-8）：热重载重入，同链重走 Loading→Ready 全链（不另建第二管线）。
    [[nodiscard]] core::Result<SubmitTicket> ResubmitForReload(asset::Guid guid, const SubmitRequest& request);

    // -- AS-11 Init 桥接档位（G-S2 对接 GpuAssemblyConfig 函数指针缝）----------------
    // [Game 提交点] PollBatchFn 档位转发（LP-S2）。
    static core::u32 PollBatchTrampoline(GpuAssemblyMessage* out, core::u32 max, void* user_data) noexcept;
    // [RAHI 回调线程·投递语义] RetryResubmitFn 档位转发；线程契约/去重口径注记见
    // 实现体 LP-S6 注记块（主会话注入义务）。
    static void RetryResubmitTrampoline(RecordRef record, void* user_data) noexcept;

private:
    static constexpr core::u16 kNoParent = 0xFFFFu; // 依赖链根标记（DFS 逆边）
    enum ItemKind : core::u8 { kItemSingle = 0, kItemChunked }; // IO 工作项形态（ST-D-R2 分流）

    // 在途提交槽位（§3 自有数据：依赖图快照随提交完成/取消释放——槽位复用即释放）。
    struct Submission {
        std::atomic<bool> inUse{false};          // 槽位占用（池固化——D-G6 同构口径，指针稳定）
        std::atomic<bool> cancelled{false};      // CancelByTicket 取消位（IO 段阶段边界探测）
        std::atomic<bool> chainFinalized{false}; // 整链终态一次性守卫（防重复发布）
        std::atomic<core::u32> pendingItems{0};  // 在途工作项计数（归零归还槽位）
        RecordRef root{};
        asset::Guid rootGuid{};
        LoadFlags flags{};
        PipelinePriority priority = PipelinePriority::Normal;
        // 依赖链快照（LP-S5：deps 浅拷贝，O(V+E) DFS 逆边 parent 链）：
        RecordRef nodes[kPipelineMaxChainNodes]{};
        asset::Guid nodeGuids[kPipelineMaxChainNodes]{};
        core::u16 nodeParents[kPipelineMaxChainNodes] = {};
        std::atomic<core::u8> nodeCancel[kPipelineMaxChainNodes] = {}; // 节点取消位（失败传播/整链）
        core::u32 nodeCount = 0;   // 链快照长度（[Game] 提交期写入，[IO] 只读）
        core::u32 blockCursor = 0; // LoadChunked 块游标（worker 独占写，单调不回退——P-4 A）
        core::u32 blockTotal = 0;
        core::u32 schemaId = 0, version = 0; // 首块/整资产头解析缓存（worker 独占）
        ResourceTypeId typeId = kResourceTypeInvalid;
    };

    // 提交→IO 工作项（trivially copyable，经 MPSC 载体；槽位指针稳定）：
    struct WorkItem {
        Submission* slot = nullptr;
        core::u16 node = 0;
        core::u8 kind = kItemSingle;
    };

    // 每 IO 线程三优先级有界 MPSC（THR-R03 容量 1024；PriorityHigh 插队 + Warmup
    // 降级暂停 = 出队序天然承载）；produced/consumed 单调计数承载饥饿深度（§5）。
    struct WorkerQueues {
        WorkerQueues()
            : high(kPipelineQueueCapacity, core::OverflowPolicy::BlockingPush),
              normal(kPipelineQueueCapacity, core::OverflowPolicy::BlockingPush),
              warmup(kPipelineQueueCapacity, core::OverflowPolicy::BlockingPush) {}
        core::MPSCQueue<WorkItem> high, normal, warmup;
        std::atomic<core::u64> produced{0}, consumed{0};
    };

    // -- [Game] 提交/取消面 ----------------------------------------------------------
    [[nodiscard]] Submission* AcquireSlot() noexcept;
    void ReleaseSlot(Submission* slot) noexcept;
    [[nodiscard]] core::Result<SubmitTicket> SubmitInternal(const SubmitRequest& request, bool chunked,
                                                            bool force_restart);
    [[nodiscard]] core::ErrorCode ExpandChain(Submission& slot, asset::Guid root_guid);
    [[nodiscard]] RecordRef EnsureChainRecord(asset::Guid guid, LoadFlags flags) noexcept;
    void FinalizeChain(Submission& slot, core::ErrorCode code, std::string_view ctx) noexcept; // 整链终态
    void PublishAndFlip(RecordRef record, core::ErrorCode code, std::string_view ctx) noexcept;
    [[nodiscard]] bool EnqueueNode(Submission& slot, core::u16 node, core::u8 kind,
                                   PipelinePriority priority) noexcept;
    [[nodiscard]] core::u64 PendingSubmissions() const noexcept;
    void CheckStarvation() noexcept;         // [Game] >512 告警 + Warmup 降级暂停（§5）
    void CheckStarvationRecovery() noexcept; // 恢复自动续跑（§5）
    void DrainRetryQueue() noexcept;         // [Game 提交点] LP-S6 排水

    // -- [IO] 执行段（THR-R04：产物经装配消息交主线程，禁触 ECS/Renderer）--------------
    void IoWorkerMain(core::u32 index) noexcept;
    [[nodiscard]] bool PopWork(WorkerQueues& queues, WorkItem& out) noexcept;
    void ProcessItem(const WorkItem& item, core::FrameArena* scratch) noexcept;
    void ProcessSingle(Submission& slot, core::u16 node, core::FrameArena* scratch) noexcept;
    void ProcessChunked(Submission& slot, core::u16 node, core::FrameArena* scratch) noexcept;
    [[nodiscard]] bool DecodeAndPublish(Submission& slot, core::u16 node, core::u32 schema_id,
                                        core::u32 version, core::OwnedBuffer&& blob,
                                        core::FrameArena* scratch) noexcept;
    void FailNode(Submission& slot, core::u16 node, core::ErrorCode code, std::string_view ctx) noexcept;
    [[nodiscard]] bool PublishAssemblyMessage(Submission& slot, GpuAssemblyMessage&& msg) noexcept;
    [[nodiscard]] bool ShouldAbort(const Submission& slot, core::u16 node) const noexcept;
    void FinishItem(Submission* slot) noexcept;
    [[nodiscard]] ResourceTypeId ResolveType(core::u32 schema_id) const noexcept;
    [[nodiscard]] static bool TryParseAssetHeader(std::span<const core::u8> blob, core::u32& schema_id,
                                                  core::u32& version) noexcept;
    void DrainAssemblyResidual(core::u32& dropped) noexcept;

    // -- 状态段（全量 Tag=Asset；构造期预分配）----------------------------------------
    LoadPipelineConfig config_{}; // 配置缓存（AttachConfig 预注入/PipelineStart 覆盖——LP-S12：
                                  // Start 前可达路径的 registry 承载备胎）
    Registry* registry_ = nullptr;
    ManifestHandle manifest_{};
    std::span<const LoadPipelineSchemaBinding> schema_bindings_{};
    core::u32 worker_count_ = 0;
    std::atomic<core::u32> alive_workers_{0};
    std::atomic<core::u32> dropped_by_workers_{0}; // worker 自排残计数（LP-S11：MPSC 消费端绑定
                                                   // 线程才能排残，主线程跨线程 TryPop 必 abort）
    std::atomic<core::u32> next_worker_{0}; // 提交轮转分发（单生产者 [Game]）
    std::array<std::thread, kPipelineMaxIoWorkers> workers_{};
    std::array<WorkerQueues, kPipelineMaxIoWorkers> worker_queues_{};
    core::MPSCQueue<GpuAssemblyMessage> assembly_{kPipelineQueueCapacity, core::OverflowPolicy::BlockingPush};
    core::MPSCQueue<RecordRef> retry_queue_{kPipelineRetryQueueCapacity, core::OverflowPolicy::TryPush};
    std::atomic<core::u64> assembly_produced_{0}, assembly_consumed_{0};
    std::atomic<bool> warmup_paused_{false}, starvation_warned_{false};
    std::atomic<bool> stopping_{false}, started_{false};

    std::mutex slot_mutex_;    // 槽位池互斥（Acquire/Release/取消扫描）
    std::mutex publish_mutex_; // 失败发布互斥（多 IO 线程并发收敛）
    Submission slots_[kPipelineMaxSubmissions] = {}; // 槽位池 = 固化 Size 实体数组（D-G6 教训）
    core::Vector<core::u32> free_slots_{core::MemTag::Asset, kPipelineMaxSubmissions};
    core::HashMap<core::u64, asset::Guid> guid_by_record_{core::MemTag::Asset, 256}; // record→guid 反查
    core::HashMap<core::u64, core::u8> published_failure_{core::MemTag::Asset, 0}; // LP-S13 发布账位
    // （键 = index+generation 复合，与 gpu_assembly retry_bits_ 同构；发布前查账 =
    // 终态去重双读面；增长面 = 失败路径非稳态，MEM-R05 口径；随 publish_mutex_ 串行）
    // （再提交通道 ReadAssetBlob 寻址必需——registry 无反向索引，LP-S6 缝；条目随
    //  guid 首次登记写入，进程内存续）
};

} // namespace engine::asset
