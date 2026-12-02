// =============================================================================
// Asset/registry 叶（AS-2 注册表与生命周期核心）：模块内消费面头
// 详设路径：docs/asset/registry_detailed_design.md（v1.0，评审通过+冻结落卷
//           2026-11-29 批次 3；sha256 前 16 位 f3ac9442310e5046，派发包逐字内联）
// 契约锚点：asset 模块详设 §2.3 存储段/§2.4 引用计数/§2.5 RefDelta/§3.1 Record
//           逐字；宪法 ASSET-R03/R04/R05 · MEM-R05/R07 · THR-R03 · T-1 硬性
//           义务（0.0 份额表达位，详设 §5 结论）；split_L1 §3 AS-2 行。
// 形态注记：本叶为模块内消费面（被 AS-3/AS-4/AS-5/AS-8/AS-11 调用），不对外
//           （跨模块）暴露——对外签名唯一定义点 = AS-11 asset.h，本头零重复。
// 承接注记（ODR 纪律，scene_errors.h 唯一定义点模式先例）：Guid/LoadState/
//           RefDelta 承接 asset.h；AssetHandle<T> 承接 asset_handle.h；
//           LoadFlags/FixedStr256/DecodeContext/DecodeResult 承接 decoders.hpp
//           ——零重复定义，禁双向误判。
// 集成缝登记（交付报告对账；缺口面均待上游契约头落位后 include 承接迁移）：
//   R-S1 FailureInfo/ErasedLoadHandle/RecordRef 承载形态：详设指定契约头
//        asset_handle.h（v1-frozen 面变更须主会话批准，派发包禁改契约头）——
//        暂承载于本头，asset_handle.h 扩面后迁移（类型面/语义不变）；
//   R-S2 asset_type_hooks.h（Hook 函数指针集，v1-evolving，归属本叶）未随批
//        交付——ResourceTypeDesc Hook 指针以 scene-B SF-1 缝四位形态镜像承载；
//        本叶仅存储不调用（详设 §1.4），契约头落位后对账迁移；
//   R-S3 错误码镜像常量（0x0005'0002/0007/0008/0009）：模块级 asset_errors.h
//        唯一定义点未落位，镜像先例 = scene_hierarchy.h（缺口登记交付报告）。
//   R-S4 ValidateBudgetTotal：详设 §4 Init「合计=1.0 校验，失败=启动失败」的
//        编排终验承接位——逐笔 RegisterTypeStorage 只能做单笔/越顶校验
//        （合计==1.0 无法在序列中途判定），终验面为 §4 自身要求（非新增对外）。
//   R-S6 驱逐侧扩面缝（主会话裁定 2026-12-02，asset-C eviction 裁定申请二）：
//        ①ReadType——R-2 方案 A 写/读面配对补全（SetType 无配对读面，evictor
//          钩子按类型派发必需）；②NoteGpuResidency/ReadGpuResidency + Record
//          .gpuResidencyBytes——每资源 GPU 驻留字节出账面（详设 §4.3 LedgerApply
//          释放对账守恒必需；正向入账绑定 = AS-5/AS-11 上传完成对账点，集成缝
//          归 AS-11 波次）；均为模块内消费面（非新增对外），asset-B 快/全闸门
//          重跑收口。
// 线程（THR-R03）：state/failure/句柄代际原子承载；写 [Game]（Transition/
//           PublishFailure 另许 [IO 回调线程]）；读 [Any] 无锁；RefDelta 结算/
//           类型注册/字段写面 [Game] 单写者；代际表读写分离（读 [Any] 原子、
//           写 [Game] 单写者——详设 §2 线程约束行）。
// 内存（MEM-R01/R05/R07）：全量 Tag=Asset；常驻 ≤16MB @1 万条；每帧读路径
//           （ReadLoadState/Validate*/RefDelta 结算/LRU 读面）稳态零堆分配。
// =============================================================================
#pragma once

#include "asset/asset.h"
#include "asset/asset_errors.h"
#include "asset/decoders.hpp"
#include "asset/guid.hpp"
#include "core/base_types.hpp"
#include "core/containers.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"

#include <atomic>
#include <span>
#include <string_view>

namespace engine::asset {

// ---- 值类型承载（集成缝 R-S1/R-S2 注记见头注）----------------------------------

// v1-frozen（详设 §2）：failure 与 state 配对发布——Failed 前写入、此后不可变。
struct FailureInfo {
    core::ErrorCode code = core::kErrorOk;
    FixedStr256 message;
};

// Record 票据（internal，详设 §2 RecordRef）：值语义，IsValid = 空可选值承载
// （"RecordRef?" 记法以 Null 票据承载，零分配）。
struct RecordRef {
    core::u32 index = 0xFFFFFFFFu;
    core::u32 generation = 0; // 代际 0 保留 Null 语义（MEM-R04 同构 core::Handle）

    [[nodiscard]] bool IsValid() const noexcept { return index != 0xFFFFFFFFu && generation != 0; }
    static constexpr RecordRef Null() noexcept { return RecordRef{}; }
};

// 类型擦除加载回执票据（v1-evolving，ST-ARB-4 路线 A）：值语义票据、
// Owner=注册表、代际校验语义与 AssetHandle 完全一致（同表单代际，R-1 方案 A）、
// 零类型感知。
struct ErasedLoadHandle {
    core::u32 index = 0xFFFFFFFFu;
    core::u32 generation = 0; // 代际 0 保留 Null 语义（MEM-R04 同构）

    [[nodiscard]] bool IsValid() const noexcept { return index != 0xFFFFFFFFu && generation != 0; }
    static constexpr ErasedLoadHandle Null() noexcept { return ErasedLoadHandle{}; }
};

// internal：主索引键包装（core::HashMap 契约要求 K 可 std::hash 且可 ==；Guid
// 契约面未承载 operator==——键包装承接，零 ODR 风险，不触碰 asset.h 唯一定义点）。
struct GuidKey { asset::Guid guid{}; };

// 资源类型标识（internal）：0 = 无效（kResourceTypeInvalid），存储位从 1 起。
using ResourceTypeId = core::u32;
inline constexpr ResourceTypeId kResourceTypeInvalid = 0;

// 资源类型描述（v1-evolving；集成缝 R-S2）：仅存 Hook 指针，本叶不调用
// （详设 §1.4——Hook 调用方为下游叶 AS-3/AS-5/AS-4）。Hook 指针形态镜像
// scene-B SF-1 缝四位约定，待 asset_type_hooks.h 落位对账迁移。
struct ResourceTypeDesc {
    std::string_view name = {};      // 全局唯一；冲突 → 具名失败（详设 §2）
    float memoryBudgetShare = 0.0f;  // ★ 0.0 分量合法（T-1 表达位，Scene S-6 形态）
    DecodeResult (*loader)(const DecodeContext& ctx) = nullptr;             // [IO]
    void (*gpuAssembler)(const DecodeContext& ctx, void* record) = nullptr; // [Game]；空 = CPU-only 直通
    void (*evictor)(void* decodedBlock) = nullptr;                          // [Game]；释放反序列化块
};

// ---- 错误码：降级 include 承接（主会话直修 2026-12-02，asset_errors.h 唯一
//      真值头落位裁定——R-S3 镜像常量组撤除，禁两处真值）：
//      · kErrorAssetStateConflict 0002→000B（0002 = CorruptData Core §7 终态）；
//      · kErrorAssetTypeDuplicateName 0007→000C（0007 = MigratorMissing 终态，
//        migrator 叶冻结详设指定值优先——同段同值双语义归一）；
//      · kErrorAssetTypeBudgetInvalid 0008→000D（0008 = MigrationFailed 终态）；
//      · kErrorAssetTypeInvalidParam 0004→000E（0004 = DependencyCycle 终态；
//        原 #M14 勘误注记一并撤除）。----

// ---- 注册表（详设 §3 数据模型：Owner=Asset 主控线程 [Game]）--------------------
class Registry {
public:
    // [Game] 池预分配 @调用方供入条目上限（AS-11 自 EngineConfig 转译）；
    // settlement_pool = FrameArena 结算池（R-5 方案 A，AS-11 供入，[Game] 绑定
    // 线程一致）；nullptr = 逐项净结算降级路径（§5，不崩溃）。
    explicit Registry(core::u64 max_records, core::FrameArena* settlement_pool = nullptr) noexcept;
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;
    ~Registry();

    // [Game] 销毁编排（详设 §4）：清空记录池与 Guid 主索引（CPU 残余释放）；
    // GPU 侧步骤不归本叶（§1.4）。幂等。
    void Shutdown() noexcept;

    // -- Record 生命周期与状态翻转（详设 §2 签名逐字）-----------------------------

    // [Game] O(1) 摊还；Guid 已存在 = 返回既有 Record（重复 Load 计数语义数据位）；
    // 既有票据按记录当前代际重铸（D-R1：驱逐代际递增后 GUID 仍可重载，§2/§3）。
    // 失败（上限/OOM/Null Guid）= Null 票据 + Warn（API-R04 不静默）。
    // flags 位面承载随 asset-E 演进（v1 无已定义创建位，参数面冻结保留）。
    [[nodiscard]] RecordRef RecordCreate(asset::Guid guid, std::span<const asset::Guid> deps,
                                         LoadFlags flags);

    // [Game]/[IO 回调线程] CAS 翻转；from 不匹配 → Conflict（Evicting→Load 中断
    // 重入的仲裁位，详设 §5）；to==Failed 须先 PublishFailure（顺序违例 =
    // DEBUG 断言 + Release 硬拒绝，§5 行 2）；失效票据 → Conflict。
    [[nodiscard]] core::ErrorCode Transition(RecordRef record, LoadState from, LoadState to);

    // [Game]/[IO 回调线程] 发布契约：写入 failure 并此后不可变（二次写入拒绝，
    // DEBUG 断言 + Release 忽略）。
    void PublishFailure(RecordRef record, FailureInfo info);

    // [Any] 原子读 O(1) 零分配；失效票据 → Unloaded（空值域承载）。
    [[nodiscard]] LoadState ReadLoadState(RecordRef record) const noexcept;

    // [Any] state==Failed 时可查；未 Failed/失效票据 → 空 FailureInfo（空可选值承载）。
    [[nodiscard]] FailureInfo ReadFailure(RecordRef record) const noexcept;

    // -- 双句柄代际（R-1 方案 A：单代际表 + 票据双形态，[Any] 校验 O(1)）-----------

    [[nodiscard]] AssetHandle<void> AllocHandle(RecordRef record);           // [Game]
    [[nodiscard]] ErasedLoadHandle AllocErasedHandle(RecordRef record);      // [Game] 同表代际，票据位区分
    [[nodiscard]] RecordRef ValidateHandle(AssetHandle<void> handle) const noexcept;       // [Any] 代际不符 → Null
    [[nodiscard]] RecordRef ValidateErasedHandle(ErasedLoadHandle handle) const noexcept;  // [Any] 同一代际表
    void BumpGeneration(RecordRef record) noexcept; // [Game] 两种票据旧句柄全部失效；GUID 仍可重载
    [[nodiscard]] RecordRef RevalidateByIndex(core::u32 index) noexcept; // [Game]（R-S7 票据重铸缝，主会话裁定 2026-12-02：D-1 步序偏差撤销——驱逐恢复详设 §4.3 字面序 Bump 先行，Bump 后经本缝重铸票据做终态翻转；越界 → Null）

    // -- 引用计数与 RefDelta（详设 §2.4/§2.5 语义逐字）----------------------------

    void RetainInternal(RecordRef record) noexcept;  // [Game] +1（程序显式路径，经 AS-11 门面）
    void ReleaseInternal(RecordRef record) noexcept; // [Game] -1；归零且非 Pinned 的 Evicting 判定归 AS-4 消费
    // [Game] 同帧同资源多 delta 合并结算（FrameArena 结算池，R-5 方案 A；池耗尽
    // → 逐项净结算降级，净效应等效）；计数可为瞬时负值；稳态零堆分配（MEM-R05）。
    void SubmitRefDeltaBatch(std::span<const RefDelta> deltas) noexcept;
    [[nodiscard]] std::int32_t ReadRefcount(RecordRef record) const noexcept; // [Any]

    // -- 类型注册表存储（v1-evolving；落库侧，对外 API 签名归 AS-11）--------------

    // [Game]（初始化期）：仅存 Hook 指针；name 全局唯一冲突 / share 越界
    // （<0 或 >1）/ 合计越顶（运行合计 >1.0+1e-4）→ 具名失败；★ 0.0 分量合法
    // （T-1 表达位，详设 §5）；f32 容差 1e-4。
    [[nodiscard]] core::Result<ResourceTypeId> RegisterTypeStorage(const ResourceTypeDesc& desc);
    // [Game] 合计==1.0（f32 容差 1e-4）终验（§4 Init「失败=启动失败」编排位，R-S4）。
    [[nodiscard]] bool ValidateBudgetTotal() const noexcept;
    [[nodiscard]] RecordRef LookupTypeByGuid(asset::Guid guid) noexcept; // [Game] 主索引；未登记 → Null 票据；命中按记录当前代际重铸（D-R1）
    [[nodiscard]] ResourceTypeDesc* LookupTypeDesc(ResourceTypeId type) noexcept; // [Any]（LP-S8 放宽，主会话裁定 2026-12-02：[Game]→[Any]——类型表 Init 期写入、读者启动前完成（AS-11 编排序），固定数组不迁移指针稳定；AS-3 [IO] 段经此取 Hook）Hook 指针读面（AS-3/AS-5/AS-4）；当次调用语义
    [[nodiscard]] float LookupTypeShare(ResourceTypeId type) const noexcept; // [Game] 份额读面（AS-4 账本按 share>0 过滤，T-1 联动位）；无效 → 0.0f

    // -- Record 字段细粒度写/读面（R-2 方案 A：细粒度 + 写侧叶归属登记）------------

    void SetType(RecordRef record, ResourceTypeId type) noexcept;         // 写侧 AS-3 [Game]
    [[nodiscard]] ResourceTypeId ReadType(RecordRef record) const noexcept; // 读侧 AS-4（R-S6：R-2 配对补全——evictor 钩子按类型派发）；无效 → kResourceTypeInvalid
    void NoteGpuResidency(RecordRef record, core::u64 gpuBytes) noexcept; // 写侧 AS-5/AS-11 [Game]（R-S6：上传完成对账点绑定；覆盖写）
    void SetCpuBlob(RecordRef record, core::OwnedBuffer&& blob) noexcept; // 写侧 AS-3 [Game]（解码块一次性所有权移交）
    void WriteGpuHandles(RecordRef record, std::span<const core::u64> handles); // 写侧 AS-5 [Game]（句柄值集覆盖写；RAHI 销毁权归 evictor 钩子）
    void SetVersion(RecordRef record, core::u32 version) noexcept;        // 写侧 AS-8 [Game]（热重载 version 单调递增）
    void SetLastUseFrame(RecordRef record, core::u64 frame) noexcept;     // 写侧 AS-4 [Game]（LRU 键）
    void SetPinned(RecordRef record, bool pinned) noexcept;               // 写侧 AS-11 [Game]（解除拒绝判定执行面 = AS-11）
    void FreeCpuBlob(RecordRef record) noexcept;                          // 驱逐序 AS-4 [Game]（详设 §4 驱逐时序 cpuBlob 释放步）

    [[nodiscard]] std::span<const asset::Guid> ViewDeps(RecordRef record) const noexcept;      // 读侧 AS-3；当次调用语义
    [[nodiscard]] std::span<const core::u8> ViewCpuBlob(RecordRef record) const noexcept;     // 读侧 AS-5；当次调用语义（禁跨同步点缓存内部指针，§3）
    [[nodiscard]] std::span<const core::u64> ViewGpuHandles(RecordRef record) const noexcept; // 读侧 AS-4；当次调用语义
    [[nodiscard]] core::u32 ReadVersion(RecordRef record) const noexcept;        // 读侧 AS-8
    [[nodiscard]] core::u64 ReadLastUseFrame(RecordRef record) const noexcept;   // 读侧 AS-4（LRU 键 O(1) 零分配）
    [[nodiscard]] core::u64 ReadGpuResidency(RecordRef record) const noexcept;   // 读侧 AS-4（R-S6：驱逐出账对账源；无效 → 0）
    [[nodiscard]] bool IsPinned(RecordRef record) const noexcept;                // 读侧 AS-4/AS-11（LRU/Pinned 判定）

private:
    // Record（详设 §3 逐字字段；布局 internal）。常驻段式池：Record 不迁移，
    // [Any] 读指针仅当次解析（禁止缓存 T*，API-R06 同构）。
    struct Record {
        Record() noexcept : deps(core::MemTag::Asset, 0), gpuHandles(core::MemTag::Asset, 0) {}

        // 【R-S8 单字打包（主会话直修 2026-12-02，t15 Phase C 并发竞争实测暴露）】
        // state 与 generation 拆分双原子存在调用方 TOCTOU 窗口：外部持票者「读旧
        // 代际 → 晚 CAS 状态」两步跨变量无原子序（arm64 可观测「Unloaded 且旧代际」
        // 幻影态，Bump 先行步序亦封不住）——打包单字后票据校验与状态翻转合并为
        // 单 CAS，窗口彻底闭合。位布局：低 8 位 state，高位 generation（0 保留
        // Null 语义，MEM-R04；默认字 = gen1|Unloaded）。
        std::atomic<core::u64> state_gen{(core::u64{1} << 8) | static_cast<core::u64>(LoadState::Unloaded)};
        std::atomic<bool> failure_published{false}; // 发布契约守卫（二次写入拒绝）
        std::atomic<std::int32_t> refcount{0};  // [Any] 读 / [Game] 写
        FailureInfo failure{};                  // 发布契约：Failed 前写入、此后不可变
        bool pinned = false;                    // [Game]（SetPinned 写侧 AS-11）
        core::u32 version = 0;                  // 热重载版本，单调递增（写侧 AS-8）
        core::u64 lastUseFrame = 0;             // LRU 键（写侧 AS-4）
        core::Vector<asset::Guid> deps;          // Tag=Asset
        core::Vector<core::u64> gpuHandles;     // RAHI 句柄值承载；销毁权归 AS-4 evictor 钩子
        core::OwnedBuffer cpuBlob{};            // 一次性；Ready 后仅 mesh 类保留（A-ARB-2/6 默认表述）
        ResourceTypeId type = kResourceTypeInvalid;
        core::u64 gpuResidencyBytes = 0;        // 每资源 GPU 驻留字节（R-S6：NoteGpuResidency 覆盖写 / 驱逐出账源；Bump 不清——重载经 AS-5 再绑定）
    };

    struct MergeEntry {              // RefDelta 结算池槽位（FrameArena bump，帧界回收）
        asset::Guid guid;             // {0,0} = 空槽标记（Null Guid 输入已拒）
        core::u32 rec_index = 0;
        std::int32_t net = 0;
    };

    static constexpr core::u32 kRecordsPerSegment = 256;
    static constexpr core::u32 kMaxSegments = 4096;          // 记录上限 1,048,576
    static constexpr core::u32 kMaxResourceTypes = 64;
    static constexpr core::u32 kMaxTypeNameBytes = 64;       // 含 NUL 槽
    static constexpr float kBudgetTolerance = 1e-4f;         // f32 容差（详设 §2）

    // internal：写面统一失效票据拦截（细粒度写面模板收敛，R-2 方案 A）
    template <typename Fn>
    void Mutate(RecordRef record, const char* api, Fn&& fn) {
        Record* r = Resolve(record);
        KASSERT(r != nullptr, "{} 失效票据（index={}）", api, record.index);
        (void)api; // NDEBUG 档 KASSERT 退化为空 → 形参未用告警消除（主会话直修 2026-12-02，hot_reload 叶回报）
        if (r != nullptr) { fn(*r); }
    }

    [[nodiscard]] Record& RecordAt(core::u32 index) const noexcept;   // index < record_count_ 前置
    [[nodiscard]] Record* Resolve(RecordRef record) const noexcept;   // [Any] 代际校验解析；失效 → nullptr
    [[nodiscard]] RecordRef ValidateTicket(core::u32 index, core::u32 generation) const noexcept;
    // internal：主索引票据重铸（D-R1）——索引位仅承载身份位（index），代际以记录
    // 原子值单点承载；BumpGeneration 不回写索引，查找路径统一按当前代际重铸（O(1)）。
    [[nodiscard]] RecordRef CoinTicket(core::u32 index) const noexcept;
    [[nodiscard]] bool EnsureSegment(core::u32 segment_index) noexcept; // [Game] 增长面（§5 非稳态路径）
    [[nodiscard]] bool MergeAndSettle(std::span<const RefDelta> deltas) noexcept; // [Game] 结算池路径
    void ApplyDelta(const RefDelta& delta) noexcept;                  // [Game] 逐项净结算（降级路径）

    core::u8* segments_[kMaxSegments] = {};                  // 段式记录池（Tag=Asset，不迁移）
    core::u32 segment_count_ = 0;
    core::u32 record_count_ = 0;
    core::HashMap<GuidKey, RecordRef> guid_index_;           // [Game] 主索引（R-4 方案 A：数据 Owner 单点）
    core::FrameArena* settlement_pool_ = nullptr;            // R-5 方案 A（AS-11 供入）
    ResourceTypeDesc types_[kMaxResourceTypes] = {};         // 仅存 Hook 指针；name → name_pool_ 稳定引用
    char name_pool_[kMaxResourceTypes * kMaxTypeNameBytes] = {};
    float share_total_ = 0.0f;                               // 运行合计（越顶即时拒绝）
    core::u32 type_count_ = 0;
};

} // namespace engine::asset
