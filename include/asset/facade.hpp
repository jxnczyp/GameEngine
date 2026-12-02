// =============================================================================
// Asset AS-11 模块门面（facade）· 契约头（facade.hpp）
// 详设路径：docs/asset/facade_detailed_design.md（v1.2，评审通过+冻结落卷 2026-11-29
//           批次 3；sha256 前 16 位 434d076dab180378，派发包逐字内联）
// 契约锚点：asset 模块详设 §2 全部（v1-frozen 加载面 12 项 + ST-ARB-4 Erased 族/
//           LoadChunked v1-evolving 只增通道）/ §4.1/§4.4（Init/Shutdown 编排，含
//           v1.2 PreShutdownQuiesce 预关停段）/ §5 全表分流入口 / §2.3 AssetStats；
//           宪法 ASSET-R01~R06（被依赖面枢纽义务）· API-R01~R06 · THR-R03/R09；
//           仲裁锚点 ST-ARB-4 路线 A + W-A1/W-A2 决议终态。
// 唯一声明点注记：本头 = AS-11 门面叶契约头（对外 API 增量面落位）；scene-B 最小
//           冻结面 asset.h 三项（Load<T>/GetLoadState<T>/SubmitRefDeltas）经 include
//           承接、实现归 facade.cpp——asset.h 保持零逻辑体形态不动，双头聚合合并归
//           主会话对账批裁定（F-S1 同源）。
// ABI 档位（详设 §2.8）：Guid/AssetHandle/LoadFlags/LoadState/FailureInfo/Load/
//           Unload/SetPinned/SubmitRefDeltas/LRU 语义/热重载语义 = v1-frozen；
//           Erased 族 + LoadChunked/AssetStats/ResidencyStats 字段/
//           RegisterResourceType/RegisterMigrator = v1-evolving 只增；IO 线程池等
//           = internal。
// 错误码：0x0005 段唯一定义点 = asset/asset_errors.h（本命名空间 include 承接，
//         零私增）；Core 通用段 NotSupported 镜像先例 = hot_reload.hpp/
//         rahi_abi.h（0x0001'0007）。
// 线程（THR-R01）：AssetInit/PreShutdownQuiesce/AssetShutdown/SetPinned/Load*/
//         Warmup/LoadSync/Retain/Release/Unload/Register*/EnableHotReload/
//         SubmitRefDeltas = [Game]；GetLoadState*/GetFailure*/QueryResidency/
//         QueryAssetStats = [Any] 快照读；RegisterLoadSyncSite = [静态初始化期]。
// =============================================================================
#pragma once

#include "asset/asset.h"
#include "asset/asset_errors.h"
#include "asset/asset_handle.h"
#include "asset/eviction.hpp"
#include "asset/guid.hpp"
#include "asset/hot_reload.hpp"
#include "asset/load_pipeline.hpp"
#include "asset/migrator.hpp"
#include "asset/persistence.hpp"
#include "asset/registry.hpp"

#include <span>
#include <string_view>

// F-1 prefab A/B 缝签名承载（返修单 #M12 续一，2026-12-02）：LevelIR 仅前置声明
// （AssetHandle<T> 模板对 T 零成员依赖——不完整类型合法），禁 include scene 头
// （DEP-R12 层级；真实定义归 scene/codec.hpp，消费侧 include 自备）。
namespace engine::scene {
struct LevelIR;
}

namespace engine::asset {

// ---- Core 通用段 NotSupported 镜像（运行时 Unpin 禁令具名；先例 = hot_reload.hpp
//      kErrorHotReloadNotSupported / rahi_abi.h kErrorRhiNotSupported，0x0001'0007）----
inline constexpr core::ErrorCode kErrorAssetNotSupported = 0x0001'0007;

// ---- §2.3 AssetStats（v1-evolving；聚合源缺口 F-S2 见实现头注登记）--------------
inline constexpr core::u32 kAssetFailureCodeSlots = 15; // 0x0005'0001~000F 低段分列
struct AssetStats {
    core::u64 ioBytesQueued = 0;                  // AS-3 读面缺口，v1 恒 0（F-S2）
    core::u32 ioQueueDepth = 0;                   // 同上（F-S2）
    double mainThreadAssemblyMsLastFrame = 0.0;   // AS-5 打点读面缺口（F-S2）
    core::u32 reloadsThisSession = 0;             // AS-8 会话累计读面缺口（F-S2）
    core::u32 failuresByCode[kAssetFailureCodeSlots] = {}; // 门面提交触点具名失败分列
};

// ---- §4.1 AssetConfig（v1-evolving；06 §2 预算表经 typeBudgets 由 App 供入）------
struct AssetTypeBudget { std::string_view typeName; float memoryBudgetShare = 0.0f; };
struct AssetConfig {
    core::u32 ioThreadQuota = kPipelineDefaultIoThreads; // Core EngineConfig 转译位
    core::u64 maxRecords = 65536;                        // 注册表/时间轮池上限
    RegistryScanMode scanMode = RegistryScanMode::Dev;   // GUID 扫描两形态（详设 §4.1）
    std::string_view manifestRoot = {};                  // 清单根；Shipping 必需，Dev 缺席降级
    std::span<const AssetTypeBudget> typeBudgets = {};   // 06 §2 表；缺项类型 = 0.0（T-1 合法）
    std::span<const std::string_view> watchRoots = {};   // EnableHotReload 缺省根（v1 仅存储）
    void* rhiDevice = nullptr;                           // 不透明设备句柄（门面零 RAHI 符号直写）
};

// ---- ASSET-R02 LoadSync 白名单机读登记面（编译期调用点登记）----------------------
// 白名单 TU 内以 KESTREL_LOADSYNC_SITE("站点名") 静态登记（零堆固定表）；空白名单
// 时 LoadSync 调用 = 违规具名拒绝（详设 §5 行 3）。细粒度站点↔调用点核对随
// v1-evolving 演进（v1 执行面 = 空白名单违规 + 已登记放行，偏差登记交付报告）。
[[nodiscard]] bool RegisterLoadSyncSite(std::string_view site) noexcept; // [静态初始化期]

#define KESTREL_LOADSYNC_SITE_CAT2(a, b) a##b
#define KESTREL_LOADSYNC_SITE_CAT(a, b) KESTREL_LOADSYNC_SITE_CAT2(a, b)
#define KESTREL_LOADSYNC_SITE(site_name)                                                          \
    static const bool KESTREL_LOADSYNC_SITE_CAT(kAssetLoadSyncSiteReg_, __LINE__) =               \
        ::engine::asset::RegisterLoadSyncSite(site_name)

// ---- 编辑器 Unpin 注入槽（API-R05 服务注入；方向 = 编辑器调用 Asset，本叶零反向）--
// SetPinned(Guid, false) 运行时恒 NotSupported（详设 §2.1 逐字）；编辑器构建经
// InjectEditorUnpin 注入授权执行体后经 EditorUnpin 解除（运行时构建无执行体）。
using EditorUnpinFn = core::ErrorCode (*)(Guid guid, void* user_data); // 编辑器授权执行体
void InjectEditorUnpin(EditorUnpinFn hook, void* user_data) noexcept;  // [Game] Init 期注入/Shutdown 拆除
[[nodiscard]] core::ErrorCode EditorUnpin(Guid guid) noexcept;         // [Game] 编辑器专用解除执行面

// ---- §4 生命周期编排（v1.2 关停序：PreShutdownQuiesce 预关停段 + Asset 段）--------
// [Game] Init 编排（详设 §4.1，预算 <50ms）：类型注册编排 → 内置迁移器落库 → GUID
// 扫描两形态 → AS-3 PipelineStart（IO 池）→ AS-5/AS-8 桥接装配 → 账本槽位冻结。
// 序偏差登记（详设 §4.1 字面序 = IO 池先行）：类型/绑定装配前置（LoadPipelineConfig
// Start 缓存语义 LP-S3/LP-S12 约束）+ 清单前置（LoadPipelineConfig.manifest 供入）。
// 重复 Init/类型注册失败/合计≠1.0 → 具名失败（启动失败不降级，§5）。
[[nodiscard]] core::Result<void> AssetInit(const AssetConfig& config);

// [Game] 预关停段（v1.2，阶段 P，设备有效窗口内执行）：拒收态 → PipelineDrainAndStop
// （未完成标 Cancelled；join 归管线）→ 全部 Ready 资源 Unload 编排（EvictOne 全链 =
// evictor 钩子退役自有 GPU 资产入帧尾安全队列——本叶不等待 GPU，排空归 Renderer 段
// FlushIdle【W-3】）→ 等待全部 Evicting 完成（有界轮询，THR-R08）。幂等。
[[nodiscard]] core::ErrorCode PreShutdownQuiesce();

// [Game] Asset 段（设备销毁后纯 CPU 清理，详设 §4.4）：统计复核（AssetStats 终值
// 快照）→ AS-4 账本对账复核 → AS-2 清 CPU 残余 → 桥接拆除（AS-8/AS-5/AS-7/AS-9
// 清单）。RAHI 句柄统计归零校验 = Renderer 段步骤，本叶零触碰【W-3】。幂等。
void AssetShutdown() noexcept;

// ---- AS-11 门面 internal 编排面（detail；API-R02 扫描锚：零 *Internal/Impl* 命名）--
namespace detail {

[[nodiscard]] AssetHandle<void> LoadSubmit(Guid guid, LoadFlags flags);            // [Game] 类型化 Load 提交
[[nodiscard]] LoadState StateOf(AssetHandle<void> handle) noexcept;                // [Any] 票据校验 + 原子读
[[nodiscard]] FailureInfo FailureOf(AssetHandle<void> handle) noexcept;            // [Any] 失败信息读面
void RetainTicket(AssetHandle<void> handle) noexcept;                              // [Game] 显式 +1
[[nodiscard]] core::ErrorCode ReleaseTicket(AssetHandle<void> handle) noexcept;    // [Game] 显式 -1
[[nodiscard]] core::Result<ResourceTypeId> RegisterType(const ResourceTypeDesc& desc); // [Game] 注册编排

} // namespace detail

// ---- §2.1 v1-frozen 加载面（模板项定义落位本头；非模板项签名逐字对齐详设）--------

// [Game]（asset.h §2.2 逐字）：立即返回 O(依赖图登记) <2µs；重复加载 = 同一句柄
// （计数+1）；失败 = Null 句柄 + 告警（无 Result 通道，v1-frozen 签名面）。
template <typename T>
inline AssetHandle<T> Load(Guid guid, LoadFlags flags) {
    const AssetHandle<void> ticket = detail::LoadSubmit(guid, flags);
    return AssetHandle<T>{ticket.index, ticket.generation};
}

// [Any]（asset.h §2.2 逐字）：O(1) 原子读；失效票据 → Unloaded（空值域承载）。
template <typename T>
inline LoadState GetLoadState(AssetHandle<T> handle) noexcept {
    return detail::StateOf(AssetHandle<void>{handle.index, handle.generation});
}

// [Any] Failed 态可查（API-R04）；未 Failed/失效票据 → 空 FailureInfo（kErrorOk）。
template <typename T>
inline FailureInfo GetFailure(AssetHandle<T> handle) noexcept {
    return detail::FailureOf(AssetHandle<void>{handle.index, handle.generation});
}

// [Game] 引用计数-1，归零且非 Pinned → Evicting（判定归 AS-4 消费）；失效票据 →
// kErrorAssetInvalidParam 具名。
template <typename T>
[[nodiscard]] core::ErrorCode Unload(AssetHandle<T> handle) noexcept {
    return detail::ReleaseTicket(AssetHandle<void>{handle.index, handle.generation});
}

// [Game] 程序显式 ±1（详设 §2.1）；失效票据具名告警。
template <typename T>
inline void Retain(AssetHandle<T> handle) noexcept {
    detail::RetainTicket(AssetHandle<void>{handle.index, handle.generation});
}
template <typename T>
[[nodiscard]] core::ErrorCode Release(AssetHandle<T> handle) noexcept {
    return detail::ReleaseTicket(AssetHandle<void>{handle.index, handle.generation});
}

// [Game] ASSET-R03：运行时 Unpin(false) 恒 NotSupported；Pinned 冲突执行面（预算满
// 且 AS-4 合格集空）→ 拒绝新 Pinned + 告警（判定数据归 AS-4，F-S5 缺口登记）。
[[nodiscard]] core::ErrorCode SetPinned(Guid guid, bool pinned);

// [Game]【启动白名单专用，ASSET-R02】：空白名单 = 违规具名拒绝；签名偏差 = 详设
// 伪签名 LoadSync<T>→Result<T> 的类型化值域随 AS-6 类型化消费演进，v1 承载 =
// CpuBlobRef（OwnedBuffer 一次性移交，与 AS-3 SubmitLoadSync 具象化同源）。
[[nodiscard]] core::Result<core::OwnedBuffer> LoadSync(Guid guid);

// [Game] 低优先级批量预热；失败终态生成 Loading→Failed Record（可查），不计入
// 告警面板（§5）；Warmup 不入引用计数（预热态非用户引用）。
void Warmup(std::span<const Guid> guids);

// [Any] 聚合源 = AS-4 LedgerSnapshot（ResidencyStats 承接 eviction.hpp，F-S1）；
// 分列承载缺口：FrameArena [创建线程] 绑定 vs [Any] 调用 → v1 合计快照（分列空 span）。
[[nodiscard]] ResidencyStats QueryResidency() noexcept;

// [Game]（编辑器/开发构建）落地归 AS-8（H-S2：registry + pipeline 双指针已在 Init
// 装配）；空 span = AssetConfig.watchRoots 缺省根。
[[nodiscard]] core::ErrorCode EnableHotReload(std::span<const std::string_view> watchRoots);

// [Any] PERF-R04/ASSET-R06 红线数据源（v1-evolving，§2.3；聚合源缺口 F-S2 登记）。
[[nodiscard]] AssetStats QueryAssetStats() noexcept;

// [Game]（初始化期）落库归 AS-2；v1-evolving；T = 类型标记（零类型感知注册，v1 不
// 参与分派）。接受外部（Scene S-6）调用面；schema 绑定缺口 F-S4 登记。
template <typename T = void>
[[nodiscard]] core::Result<ResourceTypeId> RegisterResourceType(const ResourceTypeDesc& desc) {
    return detail::RegisterType(desc);
}

// [Game]（初始化期）落库/执行归 AS-7（A-ARB-5 方案 B）；签名与 Scene §7 一致；
// 冻结后重注册拒绝归 AS-7 具名面。
[[nodiscard]] core::ErrorCode RegisterMigrator(core::u32 schemaId, core::u32 fromVer,
                                               core::u32 toVer, MigratorFn fn);

// ---- F-1 prefab A/B 缝（#M12 登记的「随 asset-E facade 叶交付」预期面；AS-11 唯一声明点）----
// "Prefab" = CPU-only 直通类型（gpu_assembly 详设 §5 T-1：空 assembler 且 share==0.0
// 双条件直通）；类型注册归 Scene S-6 经 RegisterResourceType 调用面。

// [Any] 缝 A：Prefab 记录载荷读出（ViewCpuBlob 借用读——string_view 指向 Record 块，
// 生命周期随 Record，当次调用语义禁跨同步点缓存）；失效句柄 → 具名失败（InvalidParam）。
[[nodiscard]] core::Result<std::string_view> ReadPrefabRecordPayload(
    AssetHandle<engine::scene::LevelIR> handle);

// [Game] 缝 B：运行时 Prefab 数据注册（payload 所有权一次性移交 Asset Record——拷贝
// 写入 Record.cpuBlob，Tag=Asset 对齐 16；返回句柄 = 引用计数 +1，释放经 Unload/
// Release；载荷超限（>64MiB，v1-evolving 可调）/"Prefab" 类型未注册/RecordCreate
// 失败 → 具名失败（NotFound/InvalidParam/OOM 承接，零新码）。同 payload 哈希键幂等
// 复用既有 Record（计数 +1）；Prefab record 不经管线状态机（静态载荷 Unloaded 态
// 承载，不入门面 quiesce 遍历——生命周期随 scene 句柄引用）。
[[nodiscard]] core::Result<AssetHandle<engine::scene::LevelIR>> RegisterPrefabRecord(
    std::string_view payload);

// ---- §2.2 Erased 族 + LoadChunked 分派（v1-evolving 只增通道，ST-ARB-4 路线 A）----
// 分派路径（详设 §2.2 逐字）：Null/未登记 Guid → Err(NotFound) → AS-3 SubmitLoad
// 重入类型化管线（零分叉）；LoadChunked 块索引前置归 AS-3（NotChunked 上抛链）。

[[nodiscard]] core::Result<ErasedLoadHandle> LoadErased(Guid guid, LoadFlags flags);
[[nodiscard]] core::Result<ErasedLoadHandle> LoadChunked(Guid guid, LoadFlags flags);

// [Any] 薄转发：ValidateErasedHandle → ReadLoadState；代际失效 → Unloaded 语义。
[[nodiscard]] LoadState GetLoadStateErased(ErasedLoadHandle handle) noexcept;
// [Any] 薄转发 AS-2 ReadFailure。
[[nodiscard]] FailureInfo GetFailureErased(ErasedLoadHandle handle) noexcept;
// [Game] 引用计数-1 语义同 Unload（薄转发）。
[[nodiscard]] core::ErrorCode UnloadErased(ErasedLoadHandle handle) noexcept;

} // namespace engine::asset
