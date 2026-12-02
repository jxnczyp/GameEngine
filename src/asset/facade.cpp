// =============================================================================
// Asset AS-11 模块门面（facade）· 实现（facade.cpp）
// 详设路径：docs/asset/facade_detailed_design.md（v1.2，评审通过+冻结落卷 2026-11-29
//           批次 3；sha256 前 16 位 434d076dab180378，派发包逐字内联）
// 契约锚点：asset 模块详设 §2 全部 / §3（零业务状态所有权——Record/Hook/账本/迁移器
//           注册表归各 Owner 叶）/ §4.1/§4.4 / §5 全表分流入口 / §6 / §8 合规行；
//           宪法 ASSET-R01~R06 · API-R01~R06 · THR-R03/R08/R09 · MEM-R01/R05 ·
//           DEP-R12（公共头零 src 引用）；仲裁 ST-ARB-4 路线 A + W-A1/W-A2 终态。
// ---- 主会话注入义务落位（asset-D 簇收官沉淀 + AS-11 装配关键缝，2026-12-02）----
//   ① AS-11 装配口径：GpuAssemblyConfig.poll_batch = LoadPipeline::PollBatchTrampoline、
//      retry_resubmit = LoadPipeline::RetryResubmitTrampoline、user_data = LoadPipeline*；
//      kick_eviction = 本叶 KickEvictionTrampoline（user_data = EvictionCoordinator*）；
//      HotReloadConfig 同时注入 registry + pipeline 双指针（H-S2 实例注入口径）；
//      LoadPipelineConfig 供 registry/manifest/schemaBindings + AttachConfig Start 前
//      预注入先例（LP-S12：Start 前可达路径禁直用生命周期注入指针）。
//   ② 教训面承接（LP-S11/S12/S13）：LP-S11 worker 单消费者 chan 排残归绑定线程——
//      门面关停仅经 PipelineDrainAndStop 编排，零跨线程排残；LP-S13 终态去重 =
//      状态字 + 发布账双读（管线叶承载，门面零触）；热重载在途清扫随 Pump 由调用方
//      驱动（门面无每帧驱动面——详设 §4 每帧更新"无主动轮询"）。
//   ③ 错误码：以 asset_errors.h 真值头为准（kErrorAssetCancelled=0x0005'000F 已收录），
//      零私增——拒收态新提交拒绝 = kErrorAssetCancelled；NotInitialized/
//      AlreadyInitialized = Core 通用段无专用编号，0x0001'0002 镜像承载（scene facade
//      先例，缺口登记交付报告）；Pin 冲突拒绝 = kErrorAssetInvalidParam（无专用码，
//      申请记法提请裁定）。
//   ④ 事件发布权零出现：AssetLoaded 归 AS-5 / AssetReloaded 归 AS-8——门面零直发。
//   ⑤ RAHI 零触碰（§1.4）：设备句柄经 AssetConfig.rhiDevice void* 不透明承载，装配缝
//      reinterpret_cast<decltype(gcfg.device)> 直传 GpuAssemblyConfig.device（门面零
//      RAHI 符号直写）；DestroyDevice 后触碰禁令由预关停段（设备有效窗口）序保证。
// 承接注记（ODR 纪律）：Guid/LoadState/RefDelta 承接 asset.h；AssetHandle 承接
//           asset_handle.h；FailureInfo/RecordRef/ErasedLoadHandle/Registry/
//           ResourceTypeDesc/ResourceTypeId 承接 registry.hpp；LoadFlags 承接
//           decoders.hpp；SubmitRequest/SubmitTicket/PipelinePriority 承接
//           load_pipeline.hpp；ResidencyStats 承接 eviction.hpp（R-E1 镜像承载——
//           门面不重复定义，唯一定义点迁移归主会话对账批，F-S1）。
// 集成缝登记（交付报告对账）：
//   F-S1 ResidencyStats 双头并存：对外唯一定义点 = AS-11（R-E1），v1 承接 eviction.hpp
//        镜像（不重复定义防 ODR 冲突），迁移归主会话对账批；
//   F-S2 AssetStats 聚合读面缺口：ioBytesQueued/ioQueueDepth（AS-3 无队列深度/字节累计
//        读面）、mainThreadAssemblyMsLastFrame（AS-5 打点无读面）、reloadsThisSession
//        （AS-8 无会话累计读面）——v1 恒 0；failuresByCode = 门面提交触点具名失败分列
//        （管线终态失败不经门面——读面缺口同登记，扩面随上游演进）；
//   F-S3 R-S6 正向绑定（NoteGpuResidency/LedgerApplyGpuDelta 上传完成入账绑定）需
//        AS-5 完成回调面，本叶 v1 未承载——主会话裁定；
//   F-S4 外部类型 schema 绑定缺口：ResourceTypeDesc v1 四位无 schemaId，外部注册类型
//        （Scene S-6）无绑定登记面——只增演进须主会话裁定；
//   F-S5 LRU Touch 驱动面缺口：时间轮未挂载时 AS-4 合格集空，Pinned 冲突执行面保守
//        拒绝（判定数据缺口登记）；
//   F-S6 结算池/staging 池：registry settlement_pool = nullptr（逐项净结算降级——
//        无每帧 Reset 驱动面）、eviction staging_pool = nullptr（流式降级）；帧驱动
//        接入随编排演进；
//   F-S7 LoadSync 白名单 v1 执行面 = 空白名单违规具名 + 已登记放行（细粒度站点↔调用
//        点核对随 v1-evolving 演进）；F-S8 路径→Guid 反查 = .guid 元文件直读承载
//        （H-S1 桥接；目录级映射随 AS-9 演进）。
//   F-1 prefab A/B 缝（返修单 #M12 续一，2026-12-02——#M12 登记的「随 asset-E facade
//        叶交付」预期面，本返修补交付）：缝 A ReadPrefabRecordPayload（ViewCpuBlob
//        借用读，[Any]）+ 缝 B RegisterPrefabRecord（RecordCreate("Prefab" 类型) +
//        CpuBlob 拷贝写入 + 句柄返回，[Game]）；声明落位 facade.hpp（AS-11 唯一声明
//        点，LevelIR 仅前置声明——零 include scene 头，层级注记在册）。实现口径：
//        合成 Guid = payload FNV-1a 双 seed 哈希（同 payload 幂等复用既有 Record）；
//        Prefab record 不经管线状态机（静态载荷 Unloaded 态承载 + 引用计数 +1 归
//        scene 句柄，不入门面 quiesce 遍历）；载荷超限界 64MiB（v1-evolving 可调）；
//        "Prefab" 类型查找 = 注册编排记录 typeId 列表 + LookupTypeDesc name 比对
//        （registry name_pool_ 稳定引用，零额外堆拷贝）。
//   D-F1~D-F4 缺陷返修（裁定单 2026-12-02，tw-asset-facade-r2 测试期实证）：
//        D-F1 typed Load<T> 补全 API 同构状态门（未初始化/已关停 → Null 句柄 + Warn；
//        拒收态 → Cancelled 具名拒绝口径对齐 LoadErased——无 Result 通道 Null 承载）；
//        D-F2 Dev 清单根缺席 → Init 编排合成最小 PS-5 清单（EnsureManifestRoot 惯用
//        法编排面承载，PS-5 头三行零资产条目；写盘经 IoSubmitWrite [Any] 投递 +
//        IoSubmitPoll 有界自旋——FileSystem 写面 [IO 专用] Init 主线程禁直调；合成
//        条件 = OpenManifest 非 CorruptData/VersionMismatch 失败【缺失类——保护用户
//        数据不覆盖】；合成/重开失败 → Init 失败上抛不静默），load_pipeline 冻结
//        契约（KASSERT 语义）零改动；D-F3 RegisterMigrator 选型 b（解冻重建惯用法
//        入编排封装——tw t10/t23 实证序列：MigratorShutdown → MigratorInit 重落
//        内置 → 已收外部迁移器回放 → 本次注册；AS-7 冻结契约零变更；候选 a 需重释
//        AS-7 冻结时序语义扰动大——理由登记）；D-F4 RegisterPrefabRecord 空载荷
//        特判 size==0 → 合法空 Record（SetCpuBlob 空 buffer——读侧 Ok 空 view 面
//        可达，契约自洽）。
// 线程（THR-R01）：提交/注册/编排面 [Game]（lifecycle 原子 + rejecting [Game] 单写者）；
//         查询面 [Any] 快照读（registry 原子读面 + 账本原子读）；RegisterLoadSyncSite
//         [静态初始化期]；lifecycle 为唯一跨线程共享可变态（THR-R03 原语承载）。
// 内存（MEM-R01/R05）：全量 Tag=Asset；knownGuidList/Set、门面状态构造/关停一次性
//         （非稳态路径）；loadSync 登记面 = 固定数组零堆；查询面零分配
//         （LedgerSnapshot(nullptr) 合计快照）。
// =============================================================================

#include "asset/facade.hpp"

#include <atomic>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

namespace engine::asset {

namespace {

constexpr core::u64 kStagingArenaBytes = 1u << 20;   // Pinned 冲突执行面合格集暂存（MEM-R02 帧界）
constexpr core::u32 kQuiesceMaxPasses = 8;           // Evicting 等待有界轮询（THR-R08）
constexpr core::u32 kWarmupChunk = 64;               // Warmup 栈批量承载（零堆稳态）
constexpr core::u32 kMaxLoadSyncSites = 32;          // ASSET-R02 机读登记面（固定表零堆）
constexpr core::u64 kMaxPrefabPayloadBytes = core::u64{64} << 20; // F-1 缝 B 载荷超限界（v1-evolving 可调）
constexpr core::u64 kFnvOffsetBasis = 0xcbf29ce484222325ull;      // FNV-1a 64（合成 Guid 双 seed）
constexpr core::u64 kFnvPrime = 0x100000001b3ull;
constexpr core::u32 kIoSubmitMaxPolls = 4096;        // D-F2 合成清单投递轮询有界（THR-R08）

// D-F2：最小合法 PS-5 清单文本（PS-5 方案 A 头三行零资产条目；EnsureManifestRoot
// 惯用法编排面承载——tw harness 实证形态）。
constexpr std::string_view kDevManifestText = "kasset-manifest v1\nformat 0x00020100\nversion 1\n";

// D-F3：外部迁移器回放条目（解冻重建序承载；MigratorFn 函数指针可拷贝）。
struct MigratorEntry {
    core::u32 schemaId = 0, fromVer = 0, toVer = 0;
    MigratorFn fn = nullptr;
};

// ---- 门面生命周期（THR-R03：唯一跨线程共享可变态经原子承载；scene facade 先例）----
enum class Lifecycle : core::u8 { kUninitialized = 0, kInitializing, kInitialized, kQuiesced, kShutdown };
std::atomic<Lifecycle> g_lifecycle{Lifecycle::kUninitialized};

// ASSET-R02 白名单登记面（[静态初始化期] 写 / [Game] 读；固定表零堆）。
std::string_view g_loadSyncSites[kMaxLoadSyncSites] = {};
std::atomic<core::u32> g_loadSyncSiteCount{0};

// ---- 门面自有编排状态（详设 §3：零业务状态所有权——各 Owner 叶实例 + 注入槽）----
struct ModuleState {
    std::optional<core::FrameArena> staging;               // [Game] 绑定（Init 线程）
    std::optional<Registry> registry;                      // AS-2（Owner）
    std::optional<EvictionCoordinator> eviction;           // AS-4（Owner）
    std::optional<GpuAssembly> gpuAssembly;                // AS-5（Init 桥接装配——门面唯一 AS-5 触点）
    LoadPipeline pipeline;                                 // AS-3（Owner）
    HotReload hotReload;                                   // AS-8（Owner）
    ManifestHandle manifest{};                             // AS-9 清单句柄（Init 开启/关停销毁）
    LoadPipelineSchemaBinding bindings[4] = {};            // 内置类型 schema 绑定（数组稳定）
    core::u32 bindingCount = 0;
    core::Vector<core::u32> registeredTypeIds{core::MemTag::Asset, 8}; // F-1 缝 B："Prefab" 类型查找源（name 经 LookupTypeDesc 比对）
    core::Vector<MigratorEntry> migrators{core::MemTag::Asset, 8};     // D-F3：外部迁移器回放承载（Shutdown 随门面状态清空——重 Init 须重注册）
    std::span<const std::string_view> watchRoots = {};     // AssetConfig 缺省根承载
    core::Vector<Guid> knownGuidList{core::MemTag::Asset, 256};  // 提交/扫描登记（quiesce 枚举源）
    core::HashMap<core::u64, core::u8> knownGuidSet{core::MemTag::Asset, 256}; // 去重（键 = 混合键）
    bool rejecting = false;                                // 拒收态（[Game] 单写者）
    EditorUnpinFn editorUnpin = nullptr;                   // 编辑器注入槽（Init 注入/Shutdown 拆除）
    void* editorUnpinUser = nullptr;
    std::atomic<core::u32> failureBuckets[kAssetFailureCodeSlots] = {}; // [Game] 写 / [Any] 读
};
std::optional<ModuleState> g_module;

// ---- 桥接缝 trampoline（G-S2/H-S1；零全局态）--------------------------------------
void KickEvictionTrampoline(void* user_data) noexcept {    // KickEvictionFn 档位转发（AS-5 上传失败）
    static_cast<EvictionCoordinator*>(user_data)->KickRetryEvictionRound();
}

core::Result<Guid> ResolvePathToGuidTrampoline(std::string_view path, void* /*user_data*/) {
    return ReadGuidMeta(path); // H-S1 桥接：Dev .guid 元文件直读（F-S8 承载注记）
}

// ---- internal helpers -------------------------------------------------------------

[[nodiscard]] bool QueryReady() noexcept {
    const Lifecycle s = g_lifecycle.load(std::memory_order_acquire);
    return (s == Lifecycle::kInitialized || s == Lifecycle::kQuiesced) && g_module.has_value();
}
[[nodiscard]] bool ReadyForSubmit() noexcept {
    return QueryReady() && !g_module->rejecting;
}
[[nodiscard]] core::ErrorCode GateErr() noexcept { // 未初始化/已关停具名拒绝
    core::Log(core::LogLevel::Error, "asset.facade",
              "未初始化/已关停态调用拒绝（Core 通用段调用序非法镜像 0x0001'0002——"
              "专用编号零私增，缺口登记交付报告）");
    return kErrorAssetInvalidParam;
}
[[nodiscard]] core::ErrorCode SubmitGateErr() noexcept { // 拒收态优先
    if (QueryReady() && g_module->rejecting) {
        core::Log(core::LogLevel::Warn, "asset.facade",
                  "拒收态提交拒绝（PreShutdownQuiesce 生效——Cancelled 终态承载）");
        return kErrorAssetCancelled;
    }
    return GateErr();
}

core::u64 GuidBookKey(Guid g) noexcept { // 混合键（碰撞以低概率容忍——quiesce 枚举源缺项不致漏链）
    core::u64 x = g.hi ^ (g.lo * 0x9E3779B97F4A7C15ull);
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    return x;
}

void NoteKnownGuid(ModuleState& m, Guid g) noexcept {
    if (IsNull(g)) {
        return;
    }
    if (m.knownGuidSet.Insert(GuidBookKey(g), 0)) {
        if (!m.knownGuidList.Push(g)) { // Push 失败（OOM 降级）→ 去重集缺位，quiesce 枚举缺项
            core::Log(core::LogLevel::Warn, "asset.facade", "knownGuidList Push 失败（OOM 降级）");
        }
    }
}

void NoteFailureCode(ModuleState& m, core::ErrorCode code) noexcept { // 0x0005 段低段分列
    if ((code >> 16) != 0x0005u) {
        return;
    }
    const core::u32 low = code & 0xFFFFu;
    if (low >= 1 && low <= kAssetFailureCodeSlots) {
        m.failureBuckets[low - 1].fetch_add(1, std::memory_order_relaxed);
    }
}

// 关停/启动失败公共拆除（幂等；序 = 桥接拆除 → 管线停产 → AS-7 → 清单 → AS-4 对账
// → AS-2 CPU 残余——账本对账复核须在 Record 清点面可用前执行）。
void TeardownModule() noexcept {
    if (!g_module.has_value()) {
        return;
    }
    ModuleState& m = *g_module;
    m.hotReload.Shutdown();
    if (m.gpuAssembly.has_value()) {
        m.gpuAssembly->Shutdown();
    }
    (void)m.pipeline.PipelineDrainAndStop(); // 幂等兜底（quiesce 已停产则零残项）
    MigratorShutdown();
    CloseManifest(m.manifest);
    m.manifest = ManifestHandle::Null();
    if (m.eviction.has_value()) {
        m.eviction->Shutdown(); // 账本清零 + 终值对账差异告警（AS-11 统计复核数据源）
    }
    if (m.registry.has_value()) {
        m.registry->Shutdown(); // 清 CPU 残余（GPU 侧归 Renderer 段，§1.4）
    }
    g_module.reset();
}

[[nodiscard]] core::Result<void> FailInit(core::ErrorCode code, std::string_view ctx) {
    TeardownModule();
    g_lifecycle.store(Lifecycle::kUninitialized, std::memory_order_release); // 启动失败回卷（可重试）
    return core::MakeErr<void>(code, ctx);
}

[[nodiscard]] float LookupBudget(std::span<const AssetTypeBudget> budgets, std::string_view name) noexcept {
    for (const AssetTypeBudget& b : budgets) {
        if (b.typeName == name) {
            return b.memoryBudgetShare;
        }
    }
    return 0.0f; // 缺项类型 = 0.0（T-1 表达位合法）
}

// 内置类型注册编排（详设 §4.1 步 3：AS-6 loader 钩子桥 → RegisterTypeStorage 落库；
// gpuAssembler/evictor v1 = nullptr → CPU-only 直通——T-1 表达位；GPU 装配钩子随
// asset_type_hooks.h 落位演进）。
struct BuiltinType {
    std::string_view name;
    core::u32 schemaId;
    DecodeResult (*loader)(const DecodeContext& ctx);
};
constexpr BuiltinType kBuiltinTypes[4] = {
    {"ktex", kKtexSchemaId, DecodeKtexImpl},
    {"kmesh", kKmeshSchemaId, DecodeKmeshImpl},
    {"kmat", kKmatSchemaId, DecodeKmatImpl},
    {"kanim", kKanimSchemaId, DecodeKanimImpl},
};

core::u32 CountState(ModuleState& m, LoadState wanted) noexcept {
    core::u32 count = 0;
    for (const Guid& g : m.knownGuidList) {
        RecordRef rec = m.registry->LookupTypeByGuid(g);
        if (rec.IsValid() && m.registry->ReadLoadState(rec) == wanted) {
            ++count;
        }
    }
    return count;
}

// ---- F-1 缝 helpers ---------------------------------------------------------------

core::u64 PrefabHash(std::string_view payload, core::u64 seed) noexcept { // FNV-1a 64（合成 Guid 键）
    core::u64 h = seed;
    for (const char c : payload) {
        h ^= static_cast<core::u8>(c);
        h *= kFnvPrime;
    }
    return h;
}

core::u32 FindRegisteredTypeId(ModuleState& m, std::string_view name) noexcept { // name 比对（name_pool_ 稳定）
    for (const core::u32 id : m.registeredTypeIds) {
        const ResourceTypeDesc* desc = m.registry->LookupTypeDesc(id);
        if (desc != nullptr && desc->name == name) {
            return id;
        }
    }
    return kResourceTypeInvalid;
}

// D-F2：合成最小 PS-5 清单（写盘经 IoSubmitWrite [Any] 投递——FileSystem 写面
// [IO 线程专用]，Init 主线程禁直调；IoSubmitPoll 有界自旋至终态，THR-R08）。
core::ErrorCode SynthesizeDevManifest(std::string_view root) {
    core::String path{core::MemTag::Asset, 256}; // Init 期非稳态承载（Tag=Asset 记账）
    if (!path.Append(root) || !path.Append("/manifest.txt")) {
        return kErrorAssetOutOfMemory;
    }
    const core::Result<core::IoSubmitToken> submitted = core::IoSubmitWrite(
        path.View(),
        std::span<const core::u8>(reinterpret_cast<const core::u8*>(kDevManifestText.data()),
                                  kDevManifestText.size()));
    if (submitted.IsErr()) {
        return submitted.error;
    }
    for (core::u32 i = 0; i < kIoSubmitMaxPolls; ++i) {
        const core::ErrorCode s = core::IoSubmitPoll(submitted.value);
        if (s != 0x0001'0008) { // 非 Busy-Pending = Done(kErrorOk)/Err(透传)；Busy 字面量
                                // 锚点：Core §2.9 通用段无具名宿主（消费先例
                                // profiler/export_chain kIoSubmitPending）
            return s;
        }
    }
    core::Log(core::LogLevel::Error, "asset.facade", "IoSubmitPoll 有界轮询耗尽（合成清单未确认）");
    return kErrorAssetInvalidParam; // 超时承载（无专用码，登记）
}

// D-F2：Dev 清单挂载编排（根缺席/清单缺失 → 合成最小清单；损坏/版本不支持 → 上抛
// 不覆盖用户数据；合成后重开失败 → 上抛不静默）。
core::ErrorCode AttachDevManifest(ModuleState& m, std::string_view root) {
    std::string_view effective = root.empty() ? core::Paths::AssetsRoot() : root; // 空根缺省 = Dev 扫描根同源
    const core::Result<ManifestHandle> opened = OpenManifest(effective);
    if (opened.IsOk()) {
        m.manifest = opened.value;
        return core::kErrorOk;
    }
    if (opened.error == kErrorAssetCorruptData || opened.error == kErrorAssetVersionMismatch) {
        return opened.error; // 损坏/版本不支持 → 上抛（禁静默覆盖用户清单，persistence §7 禁令）
    }
    const core::ErrorCode synth = SynthesizeDevManifest(effective);
    if (synth != core::kErrorOk) {
        return synth;
    }
    const core::Result<ManifestHandle> retry = OpenManifest(effective);
    if (retry.IsErr()) {
        return retry.error;
    }
    m.manifest = retry.value;
    return core::kErrorOk;
}

} // namespace

// ---- ASSET-R02 机读登记面 ----------------------------------------------------------
bool RegisterLoadSyncSite(std::string_view site) noexcept {
    const core::u32 idx = g_loadSyncSiteCount.fetch_add(1, std::memory_order_relaxed);
    if (idx >= kMaxLoadSyncSites) {
        core::Log(core::LogLevel::Warn, "asset.facade", "LoadSync 白名单登记面超限（≤32）");
        return false;
    }
    g_loadSyncSites[idx] = site;
    return true;
}

// ---- §4.1 Init 编排 ------------------------------------------------------------------
core::Result<void> AssetInit(const AssetConfig& config) {
    Lifecycle expected = Lifecycle::kUninitialized;
    if (!g_lifecycle.compare_exchange_strong(expected, Lifecycle::kInitializing)) {
        core::Log(core::LogLevel::Error, "asset.facade",
                  "AssetInit 重复调用拒绝（AlreadyInitialized 语义——Core 通用段无专用编号，"
                  "0x0001'0002 镜像，scene facade 先例）");
        return core::MakeErr<void>(kErrorAssetInvalidParam, "AssetInit AlreadyInitialized");
    }

    ModuleState& m = g_module.emplace();
    m.staging.emplace();
    if (!m.staging->Init(kStagingArenaBytes)) {
        return FailInit(kErrorAssetOutOfMemory, "staging arena Init 失败");
    }
    m.registry.emplace(config.maxRecords, nullptr); // settlement_pool = nullptr（F-S6 降级路径）
    m.eviction.emplace(*m.registry, nullptr, config.maxRecords, 64); // max_types = 64（两叶槽位冻结同构）

    MigratorInit(); // AS-7 内置迁移器落库（详设 §4.1 步 4；A-ARB-5 方案 B）

    for (const BuiltinType& b : kBuiltinTypes) { // 内置类型注册编排（详设 §4.1 步 3）
        ResourceTypeDesc desc;
        desc.name = b.name;
        desc.memoryBudgetShare = LookupBudget(config.typeBudgets, b.name);
        desc.loader = b.loader;
        const core::Result<ResourceTypeId> reg = m.registry->RegisterTypeStorage(desc);
        if (reg.IsErr()) {
            return FailInit(reg.error, "内置类型注册失败（重名/份额越界，启动失败不降级）");
        }
        m.bindings[m.bindingCount++] = LoadPipelineSchemaBinding{b.schemaId, reg.value};
    }
    if (!m.registry->ValidateBudgetTotal()) { // 合计==1.0 终验（R-S4 编排位；失败 = 启动失败）
        return FailInit(kErrorAssetTypeBudgetInvalid,
                        "memoryBudgetShare 合计≠1.0（详设 §4.1 启动失败，不降级）");
    }

    core::Result<GuidIndex> scan = ScanGuidRegistry(config.scanMode); // 步 5 两形态
    if (scan.IsErr()) {
        return FailInit(scan.error, "GUID 注册表扫描失败");
    }
    for (core::u64 i = 0; i < scan.value.count; ++i) {
        NoteKnownGuid(m, scan.value.guids[i]);
    }
    scan.value.Free(); // 移交后本叶零留存（persistence §3）

    if (config.scanMode == RegistryScanMode::Shipping) {
        if (config.manifestRoot.empty()) {
            return FailInit(kErrorAssetInvalidParam, "Shipping 模式缺 manifestRoot");
        }
        const core::Result<ManifestHandle> opened = OpenManifest(config.manifestRoot);
        if (opened.IsErr()) {
            return FailInit(opened.error, "包清单开启失败（Shipping 不降级，persistence §5）");
        }
        m.manifest = opened.value;
    } else {
        // D-F2：Dev 清单挂载编排——在席直开；缺失类失败合成最小 PS-5 清单（空根缺省
        // = AssetsRoot）；损坏/版本不支持上抛不覆盖；合成失败 → Init 失败上抛。
        const core::ErrorCode attached = AttachDevManifest(m, config.manifestRoot);
        if (attached != core::kErrorOk) {
            return FailInit(attached, "Dev 清单挂载/合成失败（不静默，PipelineStart manifest 读面必需）");
        }
    }

    // AS-3 PipelineStart（IO 池；LP-S12 AttachConfig 预注入先例——Start 前可达路径
    // 禁直用生命周期注入指针）。编排序偏差登记见 facade.hpp AssetInit 头注。
    LoadPipelineConfig lpcfg;
    lpcfg.registry = &*m.registry;
    lpcfg.manifest = m.manifest;
    lpcfg.ioThreadQuota = config.ioThreadQuota;
    lpcfg.schemaBindings = std::span<const LoadPipelineSchemaBinding>(m.bindings, m.bindingCount);
    m.pipeline.AttachConfig(lpcfg);
    const core::ErrorCode started = m.pipeline.PipelineStart(lpcfg);
    if (started != core::kErrorOk) {
        return FailInit(started, "PipelineStart 失败（IO 线程池启动）");
    }

    // AS-5 装配缝接线（G-S2 Init 桥接——详设 §4.1 钩子桥；RAHI 句柄不透明承载见头注⑤）
    m.gpuAssembly.emplace();
    GpuAssemblyConfig gcfg;
    gcfg.registry = &*m.registry;
    gcfg.device = reinterpret_cast<decltype(gcfg.device)>(config.rhiDevice);
    gcfg.poll_batch = &LoadPipeline::PollBatchTrampoline;
    gcfg.poll_user_data = &m.pipeline;
    gcfg.retry_resubmit = &LoadPipeline::RetryResubmitTrampoline;
    gcfg.retry_user_data = &m.pipeline;
    gcfg.kick_eviction = &KickEvictionTrampoline;
    gcfg.kick_user_data = &*m.eviction;
    const core::ErrorCode gaInit = m.gpuAssembly->Init(gcfg);
    if (gaInit != core::kErrorOk) {
        return FailInit(gaInit, "GpuAssembly Init 失败（桥接装配）");
    }

    // AS-8 热重载装配（H-S2：registry + pipeline 双指针注入；H-S1 反查桥接 F-S8）
    HotReloadConfig hrcfg;
    hrcfg.registry = &*m.registry;
    hrcfg.pipeline = &m.pipeline;
    hrcfg.resolve_path = &ResolvePathToGuidTrampoline;
    hrcfg.resolve_user_data = nullptr;
    const core::ErrorCode hrInit = m.hotReload.Init(hrcfg);
    if (hrInit != core::kErrorOk) {
        return FailInit(hrInit, "HotReload Init 失败（桥接装配）");
    }
    m.watchRoots = config.watchRoots;

    m.eviction->FreezeLedgerSlots(); // 类型注册完成后账本槽位冻结（AS-4 §4 Init 编排位）
    g_lifecycle.store(Lifecycle::kInitialized, std::memory_order_release);
    core::Log(core::LogLevel::Info, "asset.facade", "AssetInit 完成（编排序 = 类型注册→迁移器→扫描→IO 池——§4.1 字面序偏差登记）");
    return core::MakeOk();
}

// ---- §4.4 预关停段（阶段 P）----------------------------------------------------------
core::ErrorCode PreShutdownQuiesce() {
    Lifecycle expected = Lifecycle::kInitialized;
    if (!g_lifecycle.compare_exchange_strong(expected, Lifecycle::kQuiesced)) {
        if (expected == Lifecycle::kQuiesced) {
            return core::kErrorOk; // 幂等
        }
        core::Log(core::LogLevel::Error, "asset.facade", "PreShutdownQuiesce 于未初始化/已关停态调用拒绝");
        return GateErr();
    }
    ModuleState& m = *g_module;
    m.rejecting = true; // 拒收态先行（新 Load/上传提交具名拒绝——详设 §4.4）

    const DrainReport drain = m.pipeline.PipelineDrainAndStop(); // 未完成标 Cancelled；join 归管线
    if (drain.cancelledCount != 0 || drain.droppedMessages != 0) {
        core::Log(core::LogLevel::Warn, "asset.facade",
                  "管线关停清点：cancelled={} dropped={}（不静默，CPU 残余清点）",
                  drain.cancelledCount, drain.droppedMessages);
    }

    // Ready 资源 Unload 编排（EvictOne 全链 = evictor 钩子退役自有 GPU 资产入帧尾
    // 安全队列——本叶不等待 GPU，排空归 Renderer 段 FlushIdle【W-3】）。
    core::u32 evicted = 0;
    core::u32 evictFailed = 0;
    for (const Guid& g : m.knownGuidList) {
        RecordRef rec = m.registry->LookupTypeByGuid(g);
        if (!rec.IsValid() || m.registry->ReadLoadState(rec) != LoadState::Ready) {
            continue;
        }
        if (m.eviction->EvictOne(rec) == core::kErrorOk) {
            ++evicted;
        } else {
            ++evictFailed;
        }
    }
    if (evictFailed != 0) {
        core::Log(core::LogLevel::Warn, "asset.facade",
                  "预关停段驱逐失败 {} 条（Record 保持 Evicting 待偿——对账归 Asset 段统计复核）",
                  evictFailed);
    }

    // 等待全部 Evicting 完成（有界轮询——THR-R08 禁无限等待）。
    for (core::u32 pass = 0; pass < kQuiesceMaxPasses; ++pass) {
        if (CountState(m, LoadState::Evicting) == 0) {
            core::Log(core::LogLevel::Info, "asset.facade",
                      "预关停段完成：evicted={}（自有 GPU 资产已入帧尾安全队列，排空归 Renderer 段）",
                      evicted);
            return core::kErrorOk;
        }
    }
    core::Log(core::LogLevel::Error, "asset.facade",
              "Evicting 滞留 {} 条（有界轮询耗尽——驱逐重试待偿，对账归 Asset 段统计复核）",
              CountState(m, LoadState::Evicting));
    return core::kErrorOk; // 滞留不阻断（有界上报；账本对账在 Asset 段收口）
}

// ---- §4.4 Asset 段 -------------------------------------------------------------------
void AssetShutdown() noexcept {
    const Lifecycle s = g_lifecycle.load(std::memory_order_acquire);
    if (s == Lifecycle::kShutdown) {
        return; // 幂等
    }
    if (s == Lifecycle::kUninitialized || s == Lifecycle::kInitializing) {
        core::Log(core::LogLevel::Error, "asset.facade", "AssetShutdown 于未初始化态调用（调用序非法，具名日志）");
        return;
    }
    if (s == Lifecycle::kInitialized) {
        core::Log(core::LogLevel::Warn, "asset.facade",
                  "PreShutdownQuiesce 未先行——门面代行预关停段（App 关停序偏差，不静默）");
        (void)PreShutdownQuiesce();
    }

    const AssetStats finalStats = QueryAssetStats(); // 统计复核（AssetStats 终值快照）
    core::u32 totalFailures = 0;
    for (core::u32 i = 0; i < kAssetFailureCodeSlots; ++i) {
        totalFailures += finalStats.failuresByCode[i];
    }
    core::Log(core::LogLevel::Info, "asset.facade",
              "关停统计复核：failureBucketsTotal={}（终值快照）", totalFailures);

    TeardownModule(); // 账本对账 → CPU 残余 → 桥接拆除（序见 TeardownModule 头注）
    g_lifecycle.store(Lifecycle::kShutdown, std::memory_order_release);
}

// ---- detail 门面 internal 编排面 ------------------------------------------------------
namespace detail {

AssetHandle<void> LoadSubmit(Guid guid, LoadFlags flags) {
    if (!QueryReady()) { // D-F1：未初始化/已关停门（与全 API 同构；空 optional 解引用 UB 消除）
        core::Log(core::LogLevel::Warn, "asset.facade",
                  "Load 于未初始化/已关停态调用拒绝（Null 句柄承载，不静默）");
        return AssetHandle<void>::Null();
    }
    ModuleState& m = *g_module;
    if (m.rejecting) { // D-F1：拒收态 Cancelled 具名拒绝口径（对齐 LoadErased；v1-frozen
                       // 签名无 Result 通道 → Null 句柄承载）
        core::Log(core::LogLevel::Warn, "asset.facade",
                  "拒收态提交拒绝（PreShutdownQuiesce 生效——Cancelled 终态承载，Null 句柄）");
        return AssetHandle<void>::Null();
    }
    if (IsNull(guid)) {
        core::Log(core::LogLevel::Warn, "asset.facade", "Load Null Guid 拒绝（NotFound 语义）");
        return AssetHandle<void>::Null();
    }
    RecordRef rec = m.registry->LookupTypeByGuid(guid);
    if (!rec.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.facade", "Load Guid 未登记（NotFound 语义，不静默）");
        return AssetHandle<void>::Null();
    }
    const core::Result<SubmitTicket> r =
        m.pipeline.SubmitLoad(SubmitRequest{guid, flags, PipelinePriority::Normal});
    if (r.IsErr()) {
        NoteFailureCode(m, r.error);
        return AssetHandle<void>::Null();
    }
    m.registry->RetainInternal(rec); // 计数归一门面写点：新载置 1 / 重复载 +1（§2.1 计数语义）
    NoteKnownGuid(m, guid);
    return AssetHandle<void>{r.value.index, r.value.generation};
}

LoadState StateOf(AssetHandle<void> handle) noexcept {
    if (!QueryReady()) {
        return LoadState::Unloaded; // 未初始化/已关停零值快照（scene facade 先例）
    }
    const RecordRef rec = g_module->registry->ValidateHandle(handle);
    if (!rec.IsValid()) {
        return LoadState::Unloaded; // 代际失效 → Unloaded（空值域承载）
    }
    return g_module->registry->ReadLoadState(rec);
}

FailureInfo FailureOf(AssetHandle<void> handle) noexcept {
    if (!QueryReady()) {
        return FailureInfo{};
    }
    const RecordRef rec = g_module->registry->ValidateHandle(handle);
    if (!rec.IsValid()) {
        return FailureInfo{};
    }
    return g_module->registry->ReadFailure(rec);
}

void RetainTicket(AssetHandle<void> handle) noexcept {
    if (!ReadyForSubmit()) {
        core::Log(core::LogLevel::Error, "asset.facade", "Retain 于未初始化/拒收态调用拒绝");
        return;
    }
    const RecordRef rec = g_module->registry->ValidateHandle(handle);
    if (!rec.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.facade", "Retain 失效票据（Warn 不静默）");
        return;
    }
    g_module->registry->RetainInternal(rec);
}

core::ErrorCode ReleaseTicket(AssetHandle<void> handle) noexcept {
    if (!QueryReady()) {
        return GateErr();
    }
    const RecordRef rec = g_module->registry->ValidateHandle(handle);
    if (!rec.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.facade", "Unload/Release 失效票据（具名拒绝）");
        return kErrorAssetInvalidParam;
    }
    g_module->registry->ReleaseInternal(rec); // 归零且非 Pinned → Evicting 判定归 AS-4 消费
    return core::kErrorOk;
}

core::Result<ResourceTypeId> RegisterType(const ResourceTypeDesc& desc) {
    if (!ReadyForSubmit()) {
        return core::MakeErr<ResourceTypeId>(SubmitGateErr(), "RegisterResourceType 状态门拒绝");
    }
    const core::Result<ResourceTypeId> r = g_module->registry->RegisterTypeStorage(desc);
    if (r.IsErr()) {
        return core::MakeErr<ResourceTypeId>(r.error, "类型注册落库失败（AS-2 具名透传）");
    }
    (void)g_module->registeredTypeIds.Push(r.value); // F-1 缝 B 查找源登记（Push 失败仅缺项，Warn 免——注册期非稳态）
    return core::MakeOk<ResourceTypeId>(r.value);
}

} // namespace detail

// ---- §2.1 v1-frozen 非模板项 ---------------------------------------------------------
core::ErrorCode SetPinned(Guid guid, bool pinned) {
    if (!ReadyForSubmit()) {
        return SubmitGateErr();
    }
    ModuleState& m = *g_module;
    if (IsNull(guid)) {
        return kErrorAssetNotFound;
    }
    const RecordRef rec = m.registry->LookupTypeByGuid(guid);
    if (!rec.IsValid()) {
        return kErrorAssetNotFound;
    }
    if (!pinned) {
        return kErrorAssetNotSupported; // 运行时禁令恒拒绝（详设 §2.1 逐字；编辑器经 EditorUnpin）
    }
    // Pinned 冲突执行面（ASSET-R03）：判定数据 = AS-4 合格集（预算满且全 Pinned → 拒绝）。
    if (m.eviction->CheckBudgetThresholds() == ThresholdDirective::Hard) {
        const std::span<const RecordRef> candidates =
            m.eviction->SelectEvictionCandidates(1, &*m.staging);
        if (candidates.empty()) {
            core::Log(core::LogLevel::Error, "asset.facade",
                      "预算 Hard 满载且合格集空——拒绝新 Pinned（ASSET-R03 执行面；"
                      "时间轮 Touch 驱动缺口 F-S5 登记）");
            return kErrorAssetInvalidParam; // 无专用码——申请记法提请裁定
        }
    }
    m.registry->SetPinned(rec, true);
    return core::kErrorOk;
}

core::Result<core::OwnedBuffer> LoadSync(Guid guid) {
    if (!ReadyForSubmit()) {
        return core::MakeErr<core::OwnedBuffer>(SubmitGateErr(), "LoadSync 状态门拒绝");
    }
    if (IsNull(guid)) {
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetNotFound, "LoadSync Null Guid 拒绝");
    }
    if (g_loadSyncSiteCount.load(std::memory_order_acquire) == 0) { // ASSET-R02 违规核对（F-S7）
        core::Log(core::LogLevel::Error, "asset.facade",
                  "LoadSync 白名单空白——ASSET-R02 违规具名拒绝（机读登记面 KESTREL_LOADSYNC_SITE 零命中）");
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetInvalidParam, "LoadSync 白名单违规");
    }
    return g_module->pipeline.SubmitLoadSync(SubmitRequest{guid, LoadFlags{}, PipelinePriority::Normal});
}

void Warmup(std::span<const Guid> guids) {
    if (!ReadyForSubmit()) {
        core::Log(core::LogLevel::Error, "asset.facade", "Warmup 于未初始化/拒收态调用拒绝");
        return;
    }
    ModuleState& m = *g_module;
    SubmitRequest chunk[kWarmupChunk]; // 栈批量承载（稳态零堆）
    core::u32 n = 0;
    for (const Guid& g : guids) {
        if (IsNull(g)) {
            continue;
        }
        chunk[n++] = SubmitRequest{g, LoadFlags{}, PipelinePriority::Warmup};
        NoteKnownGuid(m, g);
        if (n == kWarmupChunk) {
            m.pipeline.SubmitWarmup(std::span<const SubmitRequest>(chunk, n));
            n = 0;
        }
    }
    if (n != 0) {
        m.pipeline.SubmitWarmup(std::span<const SubmitRequest>(chunk, n));
    }
}

ResidencyStats QueryResidency() noexcept {
    if (!QueryReady()) {
        return ResidencyStats{}; // 零值快照
    }
    return g_module->eviction->LedgerSnapshot(nullptr); // 合计快照（分列空 span——[Any] 承载缺口）
}

core::ErrorCode EnableHotReload(std::span<const std::string_view> watchRoots) {
    if (!ReadyForSubmit()) {
        return SubmitGateErr();
    }
    std::span<const std::string_view> roots =
        watchRoots.empty() ? g_module->watchRoots : watchRoots; // 空参 = AssetConfig 缺省根
    return g_module->hotReload.HotReloadStart(roots);
}

AssetStats QueryAssetStats() noexcept {
    AssetStats out;
    if (!QueryReady()) {
        return out; // 零值快照
    }
    for (core::u32 i = 0; i < kAssetFailureCodeSlots; ++i) {
        out.failuresByCode[i] = g_module->failureBuckets[i].load(std::memory_order_relaxed);
    }
    return out;
}

core::ErrorCode RegisterMigrator(core::u32 schemaId, core::u32 fromVer, core::u32 toVer, MigratorFn fn) {
    if (!ReadyForSubmit()) {
        return SubmitGateErr();
    }
    ModuleState& m = *g_module;
    // D-F3 选型 b（解冻重建惯用法入编排封装——tw t10/t23 实证序列）：AS-7 MigratorInit
    // 落库即冻结（详设 §4.1 步 4 先于 App 注册窗口），直透传必拒。序 = MigratorShutdown
    // 清注册表 → MigratorInit 重落内置 → 已收外部迁移器回放 → 本次注册。AS-7 冻结契约
    // 零变更（选型 a 需重释冻结时序语义——理由登记头注）。窗口口径：须在首次 Load 提交
    // 前完成（IO 无在飞迁移读取，与 AS-7「初始化期」同义）。
    MigratorShutdown();
    MigratorInit();
    for (const MigratorEntry& e : m.migrators) {
        const core::ErrorCode replay = RegisterMigratorStorage(e.schemaId, e.fromVer, e.toVer, e.fn);
        if (replay != core::kErrorOk) {
            core::Log(core::LogLevel::Error, "asset.facade",
                      "迁移器回放失败（已收条目冲突——冻结重建序自洽破坏）");
            return replay;
        }
    }
    const core::ErrorCode registered = RegisterMigratorStorage(schemaId, fromVer, toVer, fn);
    if (registered == core::kErrorOk) { // 不跳步/超 vCurrent/重复签名拒绝归 AS-7 具名面（透传）
        (void)m.migrators.Push(MigratorEntry{schemaId, fromVer, toVer, fn});
    }
    return registered;
}

// ---- §2.2 Erased 族分派（ST-ARB-4 路线 A：管线语义零分叉）----------------------------
namespace {

core::Result<ErasedLoadHandle> SubmitErased(ModuleState& m, Guid guid, LoadFlags flags, bool chunked) {
    if (IsNull(guid)) {
        NoteFailureCode(m, kErrorAssetNotFound);
        return core::MakeErr<ErasedLoadHandle>(kErrorAssetNotFound, "Null Guid 拒绝（§2.2 分派路径）");
    }
    RecordRef rec = m.registry->LookupTypeByGuid(guid);
    if (!rec.IsValid()) {
        NoteFailureCode(m, kErrorAssetNotFound);
        return core::MakeErr<ErasedLoadHandle>(kErrorAssetNotFound, "Guid 未登记（AS-2 查空上抛）");
    }
    const core::Result<SubmitTicket> r = chunked
        ? m.pipeline.SubmitLoadChunked(SubmitRequest{guid, flags, PipelinePriority::Normal})
        : m.pipeline.SubmitLoad(SubmitRequest{guid, flags, PipelinePriority::Normal});
    if (r.IsErr()) {
        NoteFailureCode(m, r.error);
        return core::MakeErr<ErasedLoadHandle>(r.error, "AS-3 提交上抛透传（NotChunked/DependencyCycle 等）");
    }
    m.registry->RetainInternal(rec); // 引用计数语义与 Load<T> 完全一致（零分叉）
    NoteKnownGuid(m, guid);
    return core::MakeOk<ErasedLoadHandle>(r.value);
}

} // namespace

core::Result<ErasedLoadHandle> LoadErased(Guid guid, LoadFlags flags) {
    if (!ReadyForSubmit()) {
        return core::MakeErr<ErasedLoadHandle>(SubmitGateErr(), "LoadErased 状态门拒绝");
    }
    return SubmitErased(*g_module, guid, flags, false);
}

core::Result<ErasedLoadHandle> LoadChunked(Guid guid, LoadFlags flags) {
    if (!ReadyForSubmit()) {
        return core::MakeErr<ErasedLoadHandle>(SubmitGateErr(), "LoadChunked 状态门拒绝");
    }
    return SubmitErased(*g_module, guid, flags, true);
}

LoadState GetLoadStateErased(ErasedLoadHandle handle) noexcept {
    if (!QueryReady()) {
        return LoadState::Unloaded;
    }
    const RecordRef rec = g_module->registry->ValidateErasedHandle(handle);
    if (!rec.IsValid()) {
        return LoadState::Unloaded; // 代际失效 → Unloaded 语义（票据无效）
    }
    return g_module->registry->ReadLoadState(rec);
}

FailureInfo GetFailureErased(ErasedLoadHandle handle) noexcept {
    if (!QueryReady()) {
        return FailureInfo{};
    }
    const RecordRef rec = g_module->registry->ValidateErasedHandle(handle);
    if (!rec.IsValid()) {
        return FailureInfo{};
    }
    return g_module->registry->ReadFailure(rec);
}

core::ErrorCode UnloadErased(ErasedLoadHandle handle) noexcept {
    if (!QueryReady()) {
        return GateErr();
    }
    const RecordRef rec = g_module->registry->ValidateErasedHandle(handle);
    if (!rec.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.facade", "UnloadErased 失效票据（具名拒绝）");
        return kErrorAssetInvalidParam;
    }
    g_module->registry->ReleaseInternal(rec); // 计数语义与 Unload 一致（薄转发）
    return core::kErrorOk;
}

// ---- asset.h v1-frozen 三项实现（scene-B 最小冻结面；模板项定义归 facade.hpp）--------
void SubmitRefDeltas(std::span<RefDelta> deltas) noexcept {
    if (!QueryReady()) {
        core::Log(core::LogLevel::Error, "asset.facade", "SubmitRefDeltas 于未初始化/已关停态调用拒绝");
        return;
    }
    g_module->registry->SubmitRefDeltaBatch(deltas); // 拒收态放行（结算非新请求——Scene 停产帧结算承接）
}

// ---- 编辑器 Unpin 注入槽 ---------------------------------------------------------------
void InjectEditorUnpin(EditorUnpinFn hook, void* user_data) noexcept {
    if (!ReadyForSubmit()) {
        core::Log(core::LogLevel::Error, "asset.facade", "InjectEditorUnpin 于未初始化/拒收态调用拒绝");
        return;
    }
    g_module->editorUnpin = hook; // [Game] 单写者（API-R05 服务注入；Shutdown 随 TeardownModule 拆除）
    g_module->editorUnpinUser = user_data;
}

core::ErrorCode EditorUnpin(Guid guid) noexcept {
    if (!QueryReady()) {
        return GateErr();
    }
    ModuleState& m = *g_module;
    if (IsNull(guid)) {
        return kErrorAssetNotFound;
    }
    const RecordRef rec = m.registry->LookupTypeByGuid(guid);
    if (!rec.IsValid()) {
        return kErrorAssetNotFound;
    }
    if (m.editorUnpin == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.facade",
                  "编辑器解除执行体未注入（运行时构建——NotSupported 语义）");
        return kErrorAssetNotSupported;
    }
    const core::ErrorCode auth = m.editorUnpin(guid, m.editorUnpinUser); // 编辑器授权判定
    if (auth != core::kErrorOk) {
        return auth;
    }
    m.registry->SetPinned(rec, false); // 编辑器专用解除执行面（方向 = 编辑器调用 Asset，§1.4）
    return core::kErrorOk;
}

// ---- F-1 prefab A/B 缝实现（返修单 #M12 续一，2026-12-02；口径见头注 F-1 登记）------
core::Result<std::string_view> ReadPrefabRecordPayload(AssetHandle<engine::scene::LevelIR> handle) {
    if (!QueryReady()) {
        return core::MakeErr<std::string_view>(GateErr(), "ReadPrefabRecordPayload 状态门拒绝");
    }
    ModuleState& m = *g_module;
    const RecordRef rec = m.registry->ValidateHandle(AssetHandle<void>{handle.index, handle.generation});
    if (!rec.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.facade", "ReadPrefabRecordPayload 失效句柄（具名拒绝）");
        return core::MakeErr<std::string_view>(kErrorAssetInvalidParam, "Prefab 记录句柄失效");
    }
    const std::span<const core::u8> blob = m.registry->ViewCpuBlob(rec); // [Any] 借用读（生命周期随 Record）
    return core::MakeOk<std::string_view>(
        std::string_view(reinterpret_cast<const char*>(blob.data()), blob.size()));
}

core::Result<AssetHandle<engine::scene::LevelIR>> RegisterPrefabRecord(std::string_view payload) {
    if (!ReadyForSubmit()) {
        return core::MakeErr<AssetHandle<engine::scene::LevelIR>>(SubmitGateErr(), "RegisterPrefabRecord 状态门拒绝");
    }
    ModuleState& m = *g_module;
    if (payload.size() > kMaxPrefabPayloadBytes) {
        NoteFailureCode(m, kErrorAssetInvalidParam);
        return core::MakeErr<AssetHandle<engine::scene::LevelIR>>(kErrorAssetInvalidParam, "Prefab 载荷超限（>64MiB）");
    }
    const core::u32 typeId = FindRegisteredTypeId(m, "Prefab"); // "Prefab" = Scene S-6 注册面登记
    if (typeId == kResourceTypeInvalid) {
        NoteFailureCode(m, kErrorAssetNotFound);
        return core::MakeErr<AssetHandle<engine::scene::LevelIR>>(kErrorAssetNotFound, "\"Prefab\" 类型未注册");
    }
    const Guid key{PrefabHash(payload, kFnvOffsetBasis), PrefabHash(payload, kFnvPrime)}; // 同 payload 幂等复用
    const RecordRef rec = m.registry->RecordCreate(key, {}, LoadFlags{});
    if (!rec.IsValid()) {
        NoteFailureCode(m, kErrorAssetInvalidParam);
        return core::MakeErr<AssetHandle<engine::scene::LevelIR>>(kErrorAssetInvalidParam, "RecordCreate 失败（上限/OOM，Null 票据承接）");
    }
    core::OwnedBuffer blob; // D-F4：空载荷 = 合法空 Record（跳过 MemAlloc(0)，SetCpuBlob 空 buffer——读侧 Ok 空 view 面可达）
    if (payload.size() != 0) {
        void* raw = core::MemAlloc(payload.size(), 16, core::MemTag::Asset); // 对齐 16 契约（MEM-R01）
        if (raw == nullptr) {
            return core::MakeErr<AssetHandle<engine::scene::LevelIR>>(kErrorAssetOutOfMemory, "Prefab 载荷块 MemAlloc 失败（OOM）");
        }
        std::memcpy(raw, payload.data(), payload.size()); // 所有权移交语义：拷贝写入（调用方载荷只读借用）
        blob.data = static_cast<core::u8*>(raw);
        blob.size = payload.size();
        blob.tag = core::MemTag::Asset;
    }
    m.registry->SetCpuBlob(rec, std::move(blob)); // 一次性所有权移交（写侧口径；Record 析构统一回收）
    m.registry->SetType(rec, typeId);
    m.registry->RetainInternal(rec); // 返回句柄 = 引用 +1（计数归一门面写点；释放经 Unload/Release）
    const AssetHandle<void> ticket = m.registry->AllocHandle(rec);
    return core::MakeOk<AssetHandle<engine::scene::LevelIR>>(
        AssetHandle<engine::scene::LevelIR>{ticket.index, ticket.generation});
}

} // namespace engine::asset
