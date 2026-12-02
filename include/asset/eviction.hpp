// =============================================================================
// Asset/eviction 叶（AS-4 LRU 驱逐与账本）：模块内消费面头
// 详设路径：docs/asset/eviction_detailed_design.md（v1.0，评审通过+冻结落卷
//           2026-11-29 批次 3；sha256 前 16 位 1fd4670e4e7b51b9，派发包逐字内联）
// 契约锚点：asset 模块详设 §2.4 驱逐策略/§4.3 驱逐时序/§6 预算；宪法
//           ASSET-R03（LRU 只驱逐临时态）· MEM-R04/R05/R06/R07 · THR-R01/R03 ·
//           仲裁锚点 A-ARB-7（85%/95% 分母口径 = Asset 管辖预算，T-5 预案）。
// 形态注记：模块内消费面（被 AS-11 编排、AS-5 触发、提交点每帧调用）——对外
//           签名唯一定义点 = AS-11 asset.h，本头零重复对外面。
// 承接注记（ODR 纪律）：LoadState/RecordRef/ResourceTypeId/ResourceTypeDesc/
//           Registry 承接 asset.h/registry.hpp——零重复定义，禁双向误判。
// 集成缝登记：
//   R-E1 ResidencyStats 镜像承载：对外唯一定义点 = AS-11 asset.h §2.4（聚合源
//        = 本叶）——asset.h 扩面前暂镜像于本头，扩面后降级 include 承接迁移
//        （registry R-S1/scene_errors.h 唯一定义点模式先例）。
//   R-E2 错误码镜像常量 kErrorAssetEvictFailed（主会话裁定 2026-12-02 批准，
//        eviction 裁定申请一）：模块级 asset_errors.h 唯一定义点未落位
//        （registry R-S3 同款先例），随 0x0005'0004/000A 同批 guardian 闸门
//        待批——登记后本镜像降级 include 承接。
//   R-S6 正向绑定集成缝（registry R-S6 注记）：NoteGpuResidency 正向入账绑定
//        归 AS-11 门面编排（S-6-ARC 类），不阻塞本叶。
// 线程（THR-R01/R03）：账本累计原子（[Game 提交点] 多写者）；时间轮重挂/驱逐
//           执行/重试 [Game 提交点] 单线程；快照账本读 [Any] 原子（arena 承载
//           分配须在 arena 绑定线程——FrameArena [创建线程] 契约）。
// 内存（MEM-R01/R05）：全量 Tag=Asset；每帧稳态路径（累计/阈值检查/选择/分批）
//           零堆分配——快照分列与候选数组经 FrameArena bump 承载（MEM-R02）。
// =============================================================================
#pragma once

#include "asset/registry.hpp"
#include "core/base_types.hpp"
#include "core/containers.hpp"
#include "core/memory.hpp"

#include <atomic>
#include <cstdint>
#include <span>

namespace engine::asset {

// ---- 错误码镜像常量（集成缝 R-E2；对外语义经 AS-11 契约头呈现）----------------
// 待批码（guardian 闸门随 0x0005'0004/000A 同批；登记后本镜像降级 include 承接）。
inline constexpr core::ErrorCode kErrorAssetEvictFailed = 0x0005'0005; // 驱逐执行失败：evictor 钩子不可用/派发失败——Record 保持 Evicting 待重试，账本未出账（详设 §5）

// ---- 预算/阈值常量（A-ARB-7 切换位单点：裁决只改此处分母，不改边界）-----------
inline constexpr core::u64 kVramHardTopBytes = 4ull * 1024 * 1024 * 1024; // MEM-R07 桌面档硬顶
inline constexpr core::u64 kAssetManagedSharePct = 80;                    // 06 §2 Asset 管辖份额
// 分母 = Asset 管辖预算（与 budgetUsagePct/阈值同源同分母，详设 §2.4 口径）。
inline constexpr core::u64 kManagedBudgetBytes = kVramHardTopBytes * kAssetManagedSharePct / 100;
inline constexpr core::u64 kSoftPct = 85; // Soft 触发（含等号）
inline constexpr core::u64 kHardPct = 95; // Hard 触发（含等号）

// ---- 阈值指令（v1-evolving internal 编排面）-----------------------------------
enum class ThresholdDirective : core::u8 {
    None = 0, // 未触阈值
    Soft,     // ≥85%（含等号）——LRU 分批驱逐
    Hard,     // ≥95%（含等号）——强制全量一轮 + 面板红色（面板面归 AS-11 观测）
};

// ---- GPU 分列条目（FrameArena 承载，帧内有效；share==0.0 类型不入分列——T-1）--
struct GpuBytesEntry {
    ResourceTypeId typeId = kResourceTypeInvalid;
    core::u64 gpuBytes = 0;
};

// ---- ResidencyStats（集成缝 R-E1 镜像承载；字段语义 = 详设 §2.4 口径）---------
struct ResidencyStats {
    core::u64 gpuBytesTotal = 0; // GPU 账本合计（负值钳 0——Delta 不配对保守按高值，§5）
    core::u64 cpuBytesTotal = 0; // cpuBlob 账本合计（同上）
    float budgetUsagePct = 0.0f; // = gpuBytesTotal / kManagedBudgetBytes（同源同分母）
    // GPU 按类型分列（share>0 类型；FrameArena 承载帧内有效——禁跨帧缓存 span）。
    std::span<const GpuBytesEntry> gpuBytesPerType = {};
};

// ---- 驱逐协调器（详设 §3：Ledger/时间轮/暂存队列归本叶，Owner=Asset）----------
class EvictionCoordinator {
public:
    // [Game] 构造（§4 Init 编排位）：registry = AS-2 注册表；staging_pool = §3
    // EvictionStaging 暂存池（AS-11 供入，[Game] 绑定线程一致；nullptr = 流式
    // 逐条降级路径，不崩溃）；max_records = 时间轮节点池容量（每记录 ≤1 节点，
    // 与 Registry 池上限一致）；max_types = 账本槽位容量（≤64 钳制；§3 槽位
    // 冻结口径——类型注册完成后 FreezeLedgerSlots 终结）。
    EvictionCoordinator(Registry& registry, core::FrameArena* staging_pool,
                        core::u64 max_records, core::u32 max_types) noexcept;
    EvictionCoordinator(const EvictionCoordinator&) = delete;
    EvictionCoordinator& operator=(const EvictionCoordinator&) = delete;
    ~EvictionCoordinator() = default;

    // [Game] 类型注册完成后调用（§4 Init：账本槽位冻结 + 份额过滤缓存冻结；
    // 冻结后 type_share_ 只读，[Any] 快照读合法——init 先于快照线程存在）。
    void FreezeLedgerSlots() noexcept;

    // [Game]（AS-11 编排）：账本清零 + 终值对账差异告警（差异 = Error 日志，
    // 不静默；累计值 vs Record 遍历清点复核 = AS-11 统计复核数据源）。幂等。
    void Shutdown() noexcept;

    // -- 账本累计（[Game 提交点] 多写者原子；[Game] 上传完成/驱逐释放对账点）----
    // 正=入账（上传完成）负=出账（驱逐释放）；有符号增量以 u64 2 补码回绕承载。
    // typeId 非法/越槽 → Warn 不入账（不静默，API-R04）。
    void LedgerApplyGpuDelta(ResourceTypeId type_id, std::int64_t bytes) noexcept;
    // cpuBlob 生命周期对账（正/负同上；§2 契约无 typeId 参数——cpu 仅全局累计）。
    void LedgerApplyCpuDelta(std::int64_t bytes) noexcept;

    // [Any]（账本读原子无锁；arena 分配须在 arena 绑定线程）：零堆分配快照
    // （分列两遍扫描 O(类型数)，arena bump 承载）；arena == nullptr → 仅合计
    // （分列空 span，降级不静默）。
    [[nodiscard]] ResidencyStats LedgerSnapshot(core::FrameArena* arena) const noexcept;

    // [Game 提交点] O(1) 双比较（含等号，整数域无浮点比较）。
    [[nodiscard]] ThresholdDirective CheckBudgetThresholds() const noexcept;

    // -- LRU（增量时间轮，E-2 方案 A：O(1) 摊还重挂，快照查询不重建——§6 风险②）--
    // [Game] lastUseFrame 写面（经 AS-2 SetLastUseFrame，R-2 写侧 AS-4）+ 时间轮
    // 重挂（每记录 ≤1 节点，旧定位 O(1) 摘除）。
    void Touch(RecordRef record, core::u64 frame) noexcept;

    // [Game] 尾部起取 ≤max_count 条合格候选（合格判定 = refcount≤0 && !pinned &&
    // state==Ready——瞬时负 refcount 的 Ready 资源仍合格，详设 §2.5）；悬垂/
    // 陈旧节点（代际票据失效）扫描中摘除回收（MEM-R04 对齐，§5 行 5）。数组
    // arena 承载帧内有效（禁跨帧持有，MEM-R02）；合格集空 = 全 Pinned 判定
    // 数据（"拒绝新 Pinned"执行面归 AS-11，不驱逐常驻——ASSET-R03 硬语义）。
    // arena == nullptr → DEBUG 断言 + 空 span。
    [[nodiscard]] std::span<const RecordRef> SelectEvictionCandidates(core::u32 max_count,
                                                                      core::FrameArena* arena) noexcept;

    // -- 驱逐执行编排（§4.3 全链，见实现 D-1 步序偏差登记）------------------------
    // 失败：kErrorAssetEvictFailed（钩子不可用——Record 保持 Evicting，§5 下帧
    // 重试一次）或 Transition Conflict（from 不匹配/失效票据/Evicting→Load
    // 中断重入仲裁位）。成功 = 全链完成且账本已出账。
    [[nodiscard]] core::ErrorCode EvictOne(RecordRef record) noexcept;

    // [Game] 风暴分批（E-3 方案 A：每帧 ≤N 条固定上限，与装配 1ms 预算隔离互不
    // 饿死）；返回本帧实际驱逐数（含暂缓重试成功数）。
    core::u32 EvictBatch(ThresholdDirective directive) noexcept;

    // [Game]（AS-5 上传失败触发）：先重试暂缓一轮 + 一轮 Soft 驱逐腾预算
    // （仅一轮；重试编排归 AS-5，再失败保持 Failed{UploadFailed}）。
    void KickRetryEvictionRound() noexcept;

private:
    // ---- internal 常量 ----------------------------------------------------------
    static constexpr core::u32 kEvictionMaxTypes = 64;    // registry 类型容量同构（R-S6 前提）
    static constexpr core::u32 kEvictBatchPerFrame = 128; // 每帧驱逐上限 N（§6 E-3 internal 常量；1000 条风暴拆帧完成）
    static constexpr core::u32 kLruBucketCount = 64;      // 时间轮桶数（§3 internal 常量）
    static constexpr core::u32 kLruBucketFrameStep = 60;  // 桶 = 帧量化步长（60 帧 @60fps ≈ 1s 量化粒度）
    static constexpr core::u32 kNodeNull = 0xFFFFFFFFu;   // 节点/桶空索引哨兵

    // 时间轮节点（详设 §3：节点 = {RecordRef, stampedFrame}；代际票据悬垂自动
    // 跳过——MEM-R04 对齐；prev/next/bucket = 桶内侵入式双向链定位）。
    struct WheelNode {
        RecordRef ref{};
        core::u64 stamped_frame = 0;
        core::u32 prev = kNodeNull;
        core::u32 next = kNodeNull;
        core::u32 bucket = kNodeNull;
        core::u32 free_next = kNodeNull;
    };

    // [Game] 内部编排 helpers
    [[nodiscard]] core::u32 BucketOf(core::u64 frame) const noexcept;
    void LinkNode(core::u32 node_index, core::u32 bucket) noexcept;
    void UnlinkNode(core::u32 node_index) noexcept;
    void FreeNode(core::u32 node_index) noexcept;
    void RehookNode(RecordRef record, core::u64 frame) noexcept;
    void DetachWheelNode(core::u32 record_index) noexcept;
    [[nodiscard]] core::u32 ScanCandidates(RecordRef* out, core::u32 max_out) noexcept;
    [[nodiscard]] RecordRef SelectOneCandidate() noexcept; // 流式降级（staging_pool == nullptr）
    [[nodiscard]] core::ErrorCode EvictBody(RecordRef record, bool already_evicting) noexcept;
    void RetryStagedOnce() noexcept;
    void StageRetry(RecordRef record) noexcept;
    [[nodiscard]] core::u32 RunEvictRound() noexcept;

    Registry& registry_;
    core::FrameArena* staging_pool_ = nullptr; // §3 EvictionStaging（nullptr = 流式降级）
    core::u32 type_capacity_ = 0;              // 冻结槽位容量（≤kEvictionMaxTypes）
    core::u64 node_cap_ = 0;                   // 时间轮节点池容量上限
    bool ledger_frozen_ = false;               // FreezeLedgerSlots 终结（此后只读）
    bool retrying_ = false;                    // 重试循环重入哨兵（[Game] 单线程）

    // 账本（§3 Ledger；u64 承载有符号增量——2 补码模 2^64 回绕，读取侧还原钳 0）
    std::atomic<core::u64> gpu_total_{0};
    std::atomic<core::u64> cpu_total_{0};
    std::atomic<core::u64> gpu_by_type_[kEvictionMaxTypes] = {};
    float type_share_[kEvictionMaxTypes] = {}; // 份额冻结缓存（init 后只读，[Any] 读合法）

    // 增量时间轮（E-2 方案 A）+ 暂缓重试面（§5）
    core::Vector<WheelNode> nodes_;                      // 节点池（每记录 ≤1 节点，不迁移）
    core::HashMap<core::u32, core::u32> node_by_record_; // record index → node index
    core::u32 bucket_head_[kLruBucketCount] = {};
    core::u32 bucket_tail_[kLruBucketCount] = {};
    core::u32 bucket_count_[kLruBucketCount] = {};
    core::u32 free_head_ = kNodeNull;
    core::u64 last_frame_ = 0;            // 扫描定位锚（Touch 递进）
    core::Vector<RecordRef> retry_stage_; // Record 保持 Evicting 的暂缓面（≤N 条/帧）
};

} // namespace engine::asset
