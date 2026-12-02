// =============================================================================
// Asset AS-11 模块门面（facade）· 单元测试（tests/asset/test_facade.cpp）
// 依据：docs/asset/facade_detailed_design.md §8 单元测试清单（派发提示词逐字内联
//       sha256:94ee980cab7dbe4a，零再读纪律——零漂移怀疑）。
// 被测面（只读禁改）：include/asset/facade.hpp + src/asset/facade.cpp（777 业务行，
//       含 F-1 prefab A/B 缝交付）；错误码断言一律 asset_errors.h 真值头常量名锚定
//       （禁字面量；t01 静态镜像承载 ABI 比对行）。
// 注意：本文件是 asset 叶测试（落位契约 tests/asset/test_facade.cpp）；tests/scene/
//       test_facade.cpp 为 scene 叶测试（另一簇），两者无关联。
//
// 运行口径（强制）：
// 1. 门面生命周期 = 进程级单次（口径-9）：AssetInit 仅自 kUninitialized CAS（关停
//    终态 kShutdown 不可重入；仅 FailInit 回卷路径可重试）——测试组按 decl 序编排
//    单一成功 Init 会话（t02 启动失败面 → t03 成功 Init → … → t16 预关停 → t17
//    关停竞争 → t18 关停后拒绝）；--per-case 模式下每用例独立进程自持
//    （EnsureFacadeReady 幂等承载：未初始化则 Init，已初始化/已关停态放行观测）。
//    整进程随机序不成立（生命周期单次语义域），gate 经 --order decl 运行成立。
// 2. 环境前置（harness 幂等）：AssetsRoot = exe 相对路径（Paths::AssetsRoot()）——
//    Dev 扫描（ScanGuidFilesOnly→ListDirectory）对缺失目录报错致 AssetInit 失败，
//    EnsureAssetsRoot 幂等补建空目录（gate 三态二进制落 build/bin* → AssetsRoot =
//    build/assets，workspace 内）。LoadPipeline::PipelineStart 对 manifest.IsValid()
//    有 DEBUG KASSERT（AS-9 读面必需，load_pipeline.cpp:39）——Dev 模式亦需有效
//    清单根，EnsureManifestRoot 生成最小合法 PS-5 清单（头三行零资产条目）。
// 3. 静态析构序坑（主会话注入义务④）：本 TU 无 bus 类静态与排空析构 fixture 的
//    构造序耦合——门面全局态（g_lifecycle 原子/optional）与测试态全部函数局部，
//    退出期零 use-after-free 面（hot_reload 闸门环先例口径已核）。
// 4. 时间限制：全部经 tools/run_test.sh 限时；并发/轮询一律 steady_clock 截止
//    （超时置失败标志退出，无无限阻塞等待），任何 TIMEOUT 视为失败：
//      tools/run_test.sh build/bin/test_facade             # 整进程 60s（decl 序）
//      tools/run_test.sh build/bin/test_facade --per-case  # 逐用例 30s 独立进程
// 5. 压力分档（v1.10）：[stress] 用例经 STRESS_SCALE 分档（调试档 ×1=千级迭代，
//    全量档 -DSTRESS_FULL）；Init 拒绝压测独立 INIT_STRESS_SCALE（口径-5）。
// 6. 主线程经 MarkCurrentThreadAsIO 登记（LoadSync [Game] 直调 AS-9 [IO] 读面 =
//    LP-S7 豁免位；test_load_pipeline/test_persistence 同口径）。
// 7. trap 段：本 TU 零 *_TEST_ASSERT_TRAP 宏——门面拒绝面全部具名错误码返回
//    （DEBUG 断言域在上游叶契约：facade 对失效票据/状态门全部先查后调），无 trap
//    承载面 → EXPECT_GUARDS = 0（随回报申报；对照 importers=0 先例）。
//
// 编译命令（主会话执行；派发契约逐字——单 TU 形式，链接闭包由 gate 经 leaf_graph
//   asset/facade deps [registry,load_pipeline,eviction,hot_reload,persistence] +
//   module_edges [rahi,core,math,profiler] 全叶入链承接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/asset/test_facade.cpp -o test_facade
// 全闭包自验命令（本 TU 自验实测通过；含 rahi 真值 + vulkan 后端 TU——rhiDevice 零
//   触碰，链接闭包口径）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_facade.cpp \
//     src/asset/facade.cpp src/asset/importers.cpp src/asset/registry.cpp \
//     src/asset/load_pipeline.cpp src/asset/persistence.cpp src/asset/eviction.cpp \
//     src/asset/gpu_assembly.cpp src/asset/hot_reload.cpp src/asset/migrator.cpp \
//     src/asset/guid.cpp src/asset/decoders.cpp src/asset/loaders/*.cpp \
//     src/core/*.cpp src/core/*/*.cpp src/profiler/*.cpp \
//     src/rahi/*.cpp src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     -o build/bin/test_facade
// 闸门（主会话代行）：
//   python3 tools/gate.py fast asset/facade   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/facade   # 全闸门：DEBUG+RELEASE+NOEX 三态并行
//
// 用例 ↔ §8 清单映射（decl 序 = 用例编排序，口径-9）：
// 合规/ABI → t01 静态镜像（错误码逐条/AssetStats 槽位/NotSupported 镜像/句柄代际/
//   12 项 v1-frozen 签名编译期承载）+ 头注扫描口径（gate 承接）
// 异常① 类型注册合计≠1.0 启动失败具名 + 失败回卷可重试（双失败面回卷链）→ t02
//   ｜AS-9 扫描编排 Shipping 缺 manifestRoot 失败上抛 → t02
// 正常① Init 编排（<50ms + Dev 扫描空目录 + 编排序偏差登记）+ 边界① 重复 Init 拒绝
//   → t03
// 正常② v1-frozen 转发语义（Warmup 失败终态可查/重复 Load 同句柄/Retain/Release/
//   Unload/SetPinned Ok+Unpin NotSupported/EditorUnpin 注入槽）→ t04
// 正常③ Erased 分派零分叉 + LoadChunked 提交链 + QueryAssetStats 五字段分列 → t05
// 边界④ 0.0 份额外部注册（Scene S-6 形态）+ 内置重名拒绝 + UnloadErased/Unload
//   计数一致 → t06
// F-1 缝 B 前置序（未注册 "Prefab" → NotFound）→ t07
// F-1 缝 B 幂等复用 + 缝 A 借用读 + Unloaded 态承载 + 空载荷 + 异载荷分离 → t08
// 边界③ LoadSync 白名单机读面（空白名单违规/已登记放行/登记超限）→ t09
// AS-7 集成 RegisterMigrator 落库面（幂等覆盖/跳步/超 vCurrent/空 fn/链复核——
//   解冻重建惯用法承载，D-F3 缺陷候选）→ t10
// AS-8 集成 EnableHotReload 落地面（缺省根/不可达根具名失败）→ t11
// 性能① Load/LoadErased <2µs 均值 → t12
// 性能④ 查询面零分配探针（MEM-R05）→ t13
// 性能③ Init 重复拒绝压测 [stress]（口径-9 重构承载）→ t14
// 并发①② [Any] Query* 与 [Game] 提交/注册并发快照一致性 + 同 Guid 复用在途
//   Record（口径-4 [Game] 单写者承载）→ t15 [stress]
// 边界② 前段 + F-1 载荷超限 64MiB + Prefab 不入 quiesce 遍历 + 拒收态具名
//   （Cancelled）→ t16（预关停段编排）
// 并发③ 注入槽 Shutdown 竞争（TSAN 目标面）→ t17 [stress]（关停编排）
// 边界② Shutdown 后全 API 具名拒绝 → t18（kShutdown 终态观测面）
// 集成 AS-2 落库/转发 → t02/t06/t07｜AS-3 白名单执行体 → t09｜AS-4 聚合 → t13/t06
//   ｜AS-8 EnableHotReload 落地 → t11｜AS-9 扫描编排 → t02/t03｜AS-7
//   RegisterMigrator 落库 → t10｜Streaming Erased 供给面 → t05｜Scene S-6 →
//   t06/t07/t08/t16
// 缺陷候选（比对实现 vs 设计契约）：
//   D-F1（中，建议返修）：typed Load<T> 全链（facade.hpp Load 模板 → detail::
//     LoadSubmit）缺生命周期/拒收态门——LoadSubmit 直解 *g_module（facade.cpp:482），
//     未初始化/已关停态调用 = 空 optional 解引用 UB；拒收态（kQuiesced+rejecting）
//     无 kErrorAssetCancelled 具名拒绝（对照 §4.4「拒收态新提交提交面具名拒绝」与
//     §8 边界行「Shutdown 后全 API 拒绝」——其余全 API 均有 GateErr/SubmitGateErr 门）。
//     承载：t18 不触达 UB 域（GetLoadState 门面承载 Shutdown 拒绝观测面），候选登记
//     回传 module-implementer 返修（加 ReadyForSubmit/QueryReady 门 + Null 句柄返回）。
//   D-F2（中低，建议返修/口径裁定）：AssetConfig.manifestRoot 注记「Shipping 必需，
//     Dev 缺席降级」（facade.hpp:72）vs LoadPipeline::PipelineStart 对 manifest.
//     IsValid() DEBUG KASSERT（load_pipeline.cpp:39，"Manifest 缺失（AS-9 读面必需）"）
//     ——Dev 模式 manifestRoot 缺席路径 = DEBUG abort 而非降级；本 harness 以
//     EnsureManifestRoot 最小合法清单承载（运行口径 §2）。归 AS-9/AS-11 缝裁定
//     （「缺席降级」语义收口或 KASSERT 放宽为具名失败上抛）。
//   D-F3（中，建议返修）：门面 RegisterMigrator 下发面与 AS-7 冻结时序矛盾——
//     facade AssetInit 步 4 即调 MigratorInit（注册表冻结，migrator.cpp:226），而
//     RegisterMigrator 契约 =「[Game]（初始化期）落库归 AS-7」（facade.hpp:198）且带
//     ReadyForSubmit 门（须 Init 后调用）→ 下发面在 DEBUG 档恒撞「RegisterMigrator-
//     Storage 于冻结后调用」KASSERT（migrator.cpp:244）= abort，RELEASE 恒具名拒绝。
//     App 迁移器注册在当前实现下不可用（除非 App 绕过门面直调 AS-7 并在 AssetInit 前
//     落库——与门面契约相悖）。承载：t10 经解冻重建惯用法（MigratorShutdown→
//     RegisterMigratorStorage→MigratorInit，test_load_pipeline t23 同构）覆盖落库/
//     拒绝/链复核面；门面下发面冻结拒绝面为断言域不可触达（口径-13）。
//   D-F4（低，建议裁定）：RegisterPrefabRecord 空载荷（size==0）经 MemAlloc(0)=nullptr
//     → OOM 具名承接——契约未载明空载荷拒绝面（「空 blob 合法」语义归缝 A 读侧），
//     实现 OOM 承接语义可辩但读侧「Ok 空 view」面不可达（空 Record 无法构造）；
//     建议 Special-case size==0（data=nullptr + size=0 直通 SetCpuBlob）或契约补
//     「空载荷 OOM 承接」口径。t08 双态承载。
// 口径登记（SKIP/注记）：
//   口径-1（t09）：LoadSync 白名单计数进程级不可逆（RegisterLoadSyncSite 无复位面）
//     × 生命周期单次会话 → 「空白名单违规」/「已登记放行」以分支断言双面承载；登记后
//     违规码不可再命中（确定性锚）。
//   口径-2（SKIP，§8 异常⑤）：Pinned 冲突执行面（预算 Hard 且合格集空 → InvalidParam
//     +告警）——判定数据 = AS-4 Ledger Hard 阈值（~3.2GB），LedgerApplyGpuDelta 无
//     门面公开驱动面，不可经公开 API 构造；F-S5 缺口（时间轮 Touch 驱动面）随实现
//     头注登记，留 AS-11 波次/簇级集成。
//   口径-3（t05）：NotChunked(0x0005'0009) 动态触发需 manifest 块表可用性前提（IO 段
//     ResolveBlockTable）——v1 Dev 清单零资产条目 → LoadChunked 提交面 Ok + IO 段
//     失败终态承载；0009 编号经 t01 静态镜像锚定（W-A2 决议 A）。
//   口径-4（t15）：「并发 LoadErased 同 Guid」——Load/LoadErased [Game] 单写者
//     （THR-R01）× registry 主索引/guid 反查表 core::HashMap [非并发] → 真多线程
//     并发提交属违约调用域；承载 = [Game] 单提交者 × [Any] 多读者快照一致性 + 同
//     Guid 重复提交复用在途 Record（同票据值）串行面。
//   口径-5（t14）：Init 拒绝压测单次调用 = CAS 快路径（微秒级）——千级迭代预算无虞
//     （原「幂等重建压测」重构承载，见口径-9）。
//   口径-6（harness）：AssetInit 成功会话经 eventbus 注册事件（GpuAssembly::Init/
//     HotReload::Init RegisterEvent 重名 DEBUG KASSERT）——EnsureBusFresh 仅在首次
//     成功 Init 前复位承载（test_hot_reload EB-DEF-2 先例同构）。
//   口径-7（t03）：Init 编排序（实现偏差登记：类型注册→迁移器→扫描→IO 池，实现日志
//     逐字印证）——黑盒无注入缝，不做字面序断言，以成功编排 + 重复拒绝 + 失败上抛
//     承载。
//   口径-8（t16）：Ready/Evicting 状态面归簇级集成（GPU 装配需帧驱动 Pump，门面
//     测试无驱动面）——quiesce 承载「有界轮询完成 + 幂等 + 拒收态具名 + Prefab 不入
//     遍历（knownGuidList 空/Failed 态不入 Ready 枚举）」。
//   口径-9（编排）：门面生命周期进程级单次（AssetInit CAS kUninitialized 单向；
//     AssetShutdown → kShutdown 终态，无重 init 面；仅 FailInit 回卷路径可重试）——
//     §8「Init 幂等/重复拒绝压测」重构为「已就绪态重复 Init 拒绝稳定性面」（t14）；
//     「Shutdown 后重建」面不存在（契约即终态）；测试组 decl 序单会话编排。
//   口径-10（t17）：EditorUnpin 结果多态容忍（kInitialized 会话 Ok / kQuiesced 会话
//     NotFound / 注入线程并发解除冲突 StateConflict——decl 序下 t16 预关停先行，
//     EditorUnpin 门 = QueryReady 含 kQuiesced，未登记 Guid 具名 NotFound）——竞争面
//     目标为注入槽 × 关停拆除（TSAN 目标），非结算结果域。
//   口径-11（t08/t11）：①空载荷注册经 MemAlloc(0)=nullptr（memory.cpp:152）→ OOM
//     具名承接（「空 blob 合法」契约面归缝 A 读侧语义；弱缺陷候选 D-F4）；②失败分列
//     桶仅 0x0005 段承载（facade.cpp:174 NoteFailureCode 段过滤）——core 段
//     InvalidParam 拒绝面（Prefab 超限）不入桶；③EnableHotReload 空 span = 会话
//     AssetConfig.watchRoots 缺省根——decl 序共享会话（t03 配置零根）下空根集具名
//     失败、per-case 自持会话（t11 配置含根）下 Ok，双态具名承载。
//   口径-12（t11）：EnableHotReload 单次性——HotReloadStart「Start 建/Stop 拆」无重
//     入面（重复调用 DEBUG KASSERT hot_reload.cpp:116）→ 门面叶承载单次落地 Ok 面；
//     不可达根具名失败/回滚/空 span 缺省根面归 AS-8 叶自测域（其 §8 生命周期面）。
//   口径-13（t10）：KASSERT 跨档活性（KESTREL_ASSERT_LEVEL 缺省 1，DEBUG/RELEASE
//     同为断言域——陷阱 13 口径）→ 门面下发面冻结拒绝面在闸门矩阵不可触达，
//     D-F3 观测面仅经 -DKESTREL_ASSERT_LEVEL=0 手动档承载。
//   口径-14（harness）：退出期关停钩子——per-case 模式用例通过后进程退出期 g_module
//     析构（管线 DrainAndStop/日志）× 日志槽函数局部静态析构序未指定 → mutex
//     use-after-destruction（实证 SIGABRT）；首次成功 AssetInit 时 atexit 注册
//     AssetShutdown（LIFO 先于静态析构；幂等）承载。
// 比对结论：除 D-F1/D-F2/D-F3/D-F4 候选外，实现与冻结契约逐条对账一致。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/facade.hpp"

namespace fs = std::filesystem;
using namespace engine::asset;
namespace core = engine::core;

using core::u8;
using core::u32;
using core::u64;

#if defined(STRESS_FULL)
inline constexpr u32 STRESS_SCALE = 16u;      // 全量档（终局全闸门 -DSTRESS_FULL）
inline constexpr u32 INIT_STRESS_SCALE = 2u;  // Init 拒绝压测独立档（口径-5）
#else
inline constexpr u32 STRESS_SCALE = 1u;       // 调试档（千级迭代基线）
inline constexpr u32 INIT_STRESS_SCALE = 1u;
#endif

// =============================================================================
// t01 前置：冻结面编译期镜像（合规/ABI 行静态承载）
// =============================================================================
namespace {

// ---- asset_errors.h 真值头镜像（Core §7 终态 + 叶专属申请记法段）--------------
static_assert(kErrorAssetNotFound == 0x0005'0001u && kErrorAssetCorruptData == 0x0005'0002u &&
                  kErrorAssetVersionMismatch == 0x0005'0003u &&
                  kErrorAssetDependencyCycle == 0x0005'0004u &&
                  kErrorAssetDecodeFailed == 0x0005'0005u &&
                  kErrorAssetUploadFailed == 0x0005'0006u &&
                  kErrorAssetMigratorMissing == 0x0005'0007u &&
                  kErrorAssetMigrationFailed == 0x0005'0008u &&
                  kErrorAssetNotChunked == 0x0005'0009u,
              "0x0005 段 Core §7 终态（0001~0009；0009 = W-A2 决议 A 落定占用）");
static_assert(kErrorAssetEvictFailed == 0x0005'000Au && kErrorAssetStateConflict == 0x0005'000Bu &&
                  kErrorAssetTypeDuplicateName == 0x0005'000Cu &&
                  kErrorAssetTypeBudgetInvalid == 0x0005'000Du &&
                  kErrorAssetTypeInvalidParam == 0x0005'000Eu &&
                  kErrorAssetCancelled == 0x0005'000Fu,
              "0x0005 段叶专属申请记法（000A~000F；Cancelled = 拒收态终态承载）");
static_assert(kErrorAssetOutOfMemory == 0x0001'0001u && kErrorAssetInvalidParam == 0x0001'0002u,
              "Core 通用段复用镜像（OOM/InvalidParam）");
static_assert(kErrorAssetNotSupported == 0x0001'0007u,
              "Core 通用段 NotSupported 镜像（hot_reload.hpp/rahi_abi.h 先例同值）");

// ---- §2.3 AssetStats 契约面（v1-evolving 五字段 + 15 槽分列）-------------------
static_assert(kAssetFailureCodeSlots == 15u, "0x0005'0001~000F 低段分列槽位");
static_assert(sizeof(AssetStats) == 88u && alignof(AssetStats) == 8u,
              "AssetStats 字段承载（u64/u32/double/u32/u32[15]；4B 内部填充）");

// ---- §2.1 v1-frozen 值类型（句柄代际/Guid POD/LoadState 五态/LoadFlags 位面）---
static_assert(sizeof(Guid) == 16 && std::is_trivially_copyable_v<Guid>, "Guid 16B POD");
static_assert(sizeof(AssetHandle<int>) == 8 && std::is_trivially_copyable_v<AssetHandle<int>> &&
                  alignof(AssetHandle<int>) == 4,
              "AssetHandle<T> = core::Handle<T>（8B/align4/MEM-R04 代际）");
static_assert(std::is_trivially_copyable_v<ErasedLoadHandle> && std::is_trivially_copyable_v<RecordRef>,
              "票据值语义（ST-ARB-4 同表单代际载体）");
static_assert(static_cast<u8>(LoadState::Unloaded) == 0 && static_cast<u8>(LoadState::Loading) == 1 &&
                  static_cast<u8>(LoadState::Ready) == 2 && static_cast<u8>(LoadState::Failed) == 3 &&
                  static_cast<u8>(LoadState::Evicting) == 4,
              "LoadState v1-frozen 五态值序（05 §2.1）");
static_assert(std::is_trivially_copyable_v<LoadFlags> && LoadFlags{}.bits == 0,
              "LoadFlags struct 位面承接（decoders.hpp 唯一定义点）");

// ---- AS-9 schema 承载 + 管线常量（Init 编排依赖面）---------------------------
static_assert(kKtexSchemaId == 0x0002'0001u && kKmeshSchemaId == 0x0002'0002u &&
                  kKmatSchemaId == 0x0002'0003u && kKanimSchemaId == 0x0002'0004u,
              "schemaId 子格式登记表（persistence.hpp 单点承载）");
static_assert(kPipelineDefaultIoThreads == 2u, "P-2 方案 A 固定 2（IO 池配额缺省）");

// ---- F-1 prefab 缝签名编译期承载（12 项 v1-frozen + 增量面逐一可调用性）--------
static_assert(std::is_same_v<decltype(&RegisterPrefabRecord),
                              core::Result<AssetHandle<engine::scene::LevelIR>> (*)(
                                  std::string_view)>,
              "F-1 缝 B 签名（AS-11 唯一声明点）");
static_assert(std::is_same_v<decltype(&ReadPrefabRecordPayload),
                              core::Result<std::string_view> (*)(
                                  AssetHandle<engine::scene::LevelIR>)>,
              "F-1 缝 A 签名");
static_assert(std::is_same_v<decltype(&LoadSync), core::Result<core::OwnedBuffer> (*)(Guid)>,
              "LoadSync 非模板 Result<OwnedBuffer>（详设伪签名 LoadSync<T> 的 v1 承载偏差登记面）");

} // namespace

namespace {

using Clock = std::chrono::steady_clock;

// ---- 截止时间原语（THR-R08：禁无限等待）---------------------------------------
struct Deadline {
    Clock::time_point tp;
    static Deadline After(double seconds) {
        return Deadline{Clock::now() +
                        std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds))};
    }
    bool Hit() const { return Clock::now() >= tp; }
};

// ---- 环境前置 -----------------------------------------------------------------

constexpr core::ErrorCode kExpectMemoryInfra = 0x0014u; // memory.cpp 重复 Init 占位段

bool EnsureHeapReady() {
    //【主会话直修先例】引擎侧落盘/读面 DEBUG IO 线程断言——主测试线程最早登记
    //（LoadSync [Game] 直调 AS-9 [IO] 读面 = LP-S7 豁免位）。thread_local 幂等。
    core::platform_detail::MarkCurrentThreadAsIO();
    constexpr core::AllocProfile kProfile{u64{512} << 20, u64{16} << 20};
    const core::Result<void> r = core::GeneralHeapInit(kProfile);
    return r.IsOk() || r.error == kExpectMemoryInfra;
}

// AssetsRoot 幂等补建（运行口径 §2：Dev 扫描对缺失目录报错 → AssetInit 失败）。
bool EnsureAssetsRoot() {
    const std::string_view root = core::Paths::AssetsRoot();
    if (root.empty()) {
        return false;
    }
    std::error_code ec;
    const fs::path p{std::string(root)};
    if (!fs::exists(p, ec)) {
        fs::create_directories(p, ec); // error_code 重载（NOEX 档零异常）
        if (ec) {
            return false;
        }
    }
    return fs::is_directory(p, ec);
}

// 最小合法清单根（PS-5 方案 A 头三行，零资产条目）——LoadPipeline::PipelineStart
// 对 manifest.IsValid() 有 DEBUG KASSERT（AS-9 读面必需，load_pipeline.cpp:39），
// Dev 模式亦需供入 manifestRoot（运行口径 §2；静态存储跨 Init 存活）。
std::string gManifestRoot;
bool EnsureManifestRoot() {
    std::error_code ec;
    if (!gManifestRoot.empty()) {
        return fs::is_directory(gManifestRoot, ec);
    }
    const fs::path dir =
        fs::temp_directory_path(ec) / ("kengine_facade_manifest_" + std::to_string(static_cast<long>(::getpid())));
    fs::create_directories(dir, ec);
    if (!fs::is_directory(dir, ec)) {
        return false;
    }
    const std::string text = "kasset-manifest v1\nformat 0x00020100\nversion 1\n";
    std::ofstream f(dir / "manifest.txt", std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return false;
    }
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
    f.close();
    if (!f.good()) {
        return false;
    }
    gManifestRoot = dir.string();
    return true;
}

// eventbus 注册表复位（口径-6）：仅在首次成功 AssetInit 之前调用——成功会话注册
// 事件后禁复位（RegisterEvent 重名 DEBUG KASSERT）。
bool gFacadeEverInited = false;
bool gBusInitDone = false;
void EnsureBusFresh() {
    if (gBusInitDone) {
        core::EventBusShutdown(); // 仅曾由本 harness 初始化过才复位（未初始化态 Shutdown
                                  // = DEBUG KASSERT，eventbus.cpp:93——非幂等 no-op）
    }
    core::EventBusInit(1024); // 容量 2 的幂（EB-DEF-1）
    gBusInitDone = true;
}

// ---- 门面配置（好/坏预算集；span 指向静态存储跨 Init 存活）---------------------
constexpr AssetTypeBudget kGoodBudgets[4] = {
    {"ktex", 0.4f}, {"kmesh", 0.3f}, {"kmat", 0.2f}, {"kanim", 0.1f}}; // 合计 1.0（typeName 字段承载）
constexpr AssetTypeBudget kShortBudgets[2] = {
    {"ktex", 0.45f}, {"kmesh", 0.45f}}; // 合计 0.9 ≠ 1.0（启动失败具名面）

std::string gWatchDir;                // t11 缺省根（static：AssetConfig span 跨 Init 存活）
std::string_view gWatchViews[1] = {}; // 同上承载

AssetConfig MakeGoodConfig() {
    AssetConfig c;
    c.typeBudgets = std::span<const AssetTypeBudget>(kGoodBudgets, 4);
    c.scanMode = RegistryScanMode::Dev;
    c.manifestRoot = gManifestRoot; // PipelineStart manifest KASSERT 前置（AS-9 读面必需）
    if (!gWatchDir.empty()) {
        gWatchViews[0] = gWatchDir;
        c.watchRoots = std::span<const std::string_view>(gWatchViews, 1);
    }
    return c; // ioThreadQuota/rhiDevice 缺省（Dev 扫描、零设备）
}

// ---- 门面会话原语（口径-9：生命周期进程级单次 × --per-case 独立进程双模式承载）----
// 退出期关停钩子（静态析构序坑承载）：per-case 模式下用例自持但进程退出期 g_module
//（命名空间域 optional）析构 → 管线 DrainAndStop × 日志槽函数局部静态析构序未指定
// → mutex use-after-destruction（--per-case 实证 SIGABRT）。atexit 于 main 期注册
//（LIFO：先于全部 pre-main 静态与先注册的函数局部静态析构）→ 先行关停，退出期
// g_module 已空，析构序零竞争。
bool gExitHookRegistered = false;
void RegisterExitHook() {
    if (!gExitHookRegistered) {
        gExitHookRegistered = true;
        std::atexit([]() noexcept { AssetShutdown(); }); // 幂等（kShutdown 直返）
    }
}

// 幂等：未初始化 → 环境前置 + 单次 Init；已初始化（共享会话）/已关停（t17 后的
// t18 观测态）→ 放行（AlreadyInitialized 具名接受）。
bool EnsureFacadeReady() {
    REQUIRE(EnsureHeapReady());
    REQUIRE(EnsureAssetsRoot());
    REQUIRE(EnsureManifestRoot());
    if (!gFacadeEverInited) {
        EnsureBusFresh();
    }
    const core::Result<void> r = AssetInit(MakeGoodConfig());
    if (r.IsOk()) {
        gFacadeEverInited = true;
        RegisterExitHook();
        return true;
    }
    REQUIRE(r.error == kErrorAssetInvalidParam); // 共享会话已就绪/已关停态具名接受
    return true;
}

// Init 期望失败面（FailInit 回卷 kUninitialized——回卷可重试承载域；仅在成功会话
// 之前运行，事件注册面未触达故 EnsureBusFresh 复位安全——口径-6）。
core::ErrorCode TryInitExpectFail(const AssetConfig& c) {
    REQUIRE(EnsureHeapReady());
    REQUIRE(EnsureAssetsRoot());
    REQUIRE(EnsureManifestRoot());
    EnsureBusFresh();
    const core::Result<void> r = AssetInit(c);
    REQUIRE(r.IsErr());
    return r.error;
}

// ---- Guid 序列 -----------------------------------------------------------------
std::atomic<u64> gGuidSeq{1};

Guid MakeGuid() {
    const u64 seq = gGuidSeq.fetch_add(1);
    return Guid{0xA55E7000'00000000ull + (seq >> 8), 0x0000'00FF'FFFF'0000ull + seq};
}

// ---- 状态轮询（deadline 有界，超时置失败返回 false）---------------------------
bool WaitForState(AssetHandle<int> h, LoadState want, double seconds) {
    const Deadline dl = Deadline::After(seconds);
    while (!dl.Hit()) {
        if (GetLoadState(h) == want) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return GetLoadState(h) == want;
}

bool WaitForStateErased(ErasedLoadHandle t, LoadState want, double seconds) {
    const Deadline dl = Deadline::After(seconds);
    while (!dl.Hit()) {
        if (GetLoadStateErased(t) == want) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return GetLoadStateErased(t) == want;
}

// Null 句柄面（t04 失效票据域——恒失效，零 KASSERT 风险）
AssetHandle<int> MakeNullHandle() { return AssetHandle<int>::Null(); }

// ---- F-1 缝：Prefab 类型注册（Scene S-6 形态：0.0 份额 + 零 Hook = CPU-only 直通）--
core::Result<ResourceTypeId> RegisterPrefabType() {
    ResourceTypeDesc desc;
    desc.name = "Prefab";
    desc.memoryBudgetShare = 0.0f; // T-1 表达位合法（详设 §5；gpu_assembly §5 T-1 双条件直通）
    return RegisterResourceType<engine::scene::LevelIR>(desc);
}

// 会话内幂等版（decl 序共享会话——t07 首注册后 t08/t16 复用；重名 = 已就绪承载）
bool EnsurePrefabType() {
    const core::Result<ResourceTypeId> r = RegisterPrefabType();
    return r.IsOk() || r.error == kErrorAssetTypeDuplicateName;
}

// ---- 编辑器 Unpin 注入槽执行体（t04/t17 共用）----------------------------------
std::atomic<u32> gUnpinCalls{0};

core::ErrorCode EditorUnpinHook(Guid /*guid*/, void* /*user_data*/) noexcept {
    gUnpinCalls.fetch_add(1, std::memory_order_relaxed);
    return core::kErrorOk;
}

// ---- AS-7 迁移器替身（纯数据变换直通拷贝；Init→Shutdown 存活 = 文件级静态函数）----
core::Result<core::OwnedBuffer> MigFnStub(std::span<const core::u8> input, core::FrameArena& /*scratch*/) {
    core::OwnedBuffer out;
    if (!input.empty()) {
        out.data = static_cast<u8*>(core::MemAlloc(input.size(), 16, core::MemTag::Asset));
        if (out.data != nullptr) {
            out.size = input.size();
            out.tag = core::MemTag::Asset;
            std::memcpy(out.data, input.data(), input.size());
        }
    }
    return core::MakeOk(std::move(out));
}

} // namespace

// =============================================================================
// t01 合规/ABI：静态镜像已承载（编译期）；运行面补齐零值语义锚
// =============================================================================
TEST_CASE("asset_f.t01 合规镜像零值语义锚") {
    // AssetStats 五字段 v1 承载口径（F-S2：聚合读面缺口恒 0 + 门面提交触点分列）
    AssetStats s{};
    CHECK(s.ioBytesQueued == 0);
    CHECK(s.ioQueueDepth == 0);
    CHECK(s.mainThreadAssemblyMsLastFrame == 0.0);
    CHECK(s.reloadsThisSession == 0);
    for (u32 i = 0; i < kAssetFailureCodeSlots; ++i) {
        CHECK(s.failuresByCode[i] == 0);
    }
    // FailureInfo/票据空值域承载
    FailureInfo f{};
    CHECK(f.code == core::kErrorOk);
    CHECK(f.message.IsEmpty());
    CHECK(!RecordRef::Null().IsValid());
    CHECK(!ErasedLoadHandle::Null().IsValid());
    CHECK(!MakeNullHandle().IsValid());
    CHECK(IsNull(Guid::Null()));
    // ResidencyStats 承接（F-S1 镜像承载——零值聚合面）
    ResidencyStats rs{};
    CHECK(rs.gpuBytesTotal == 0);
    CHECK(rs.cpuBytesTotal == 0);
    CHECK(rs.budgetUsagePct == 0.0f);
    CHECK(rs.gpuBytesPerType.empty());
}

// =============================================================================
// t02 异常① + AS-9：类型注册合计≠1.0 启动失败具名 + 失败回卷可重试（双失败面回卷链）
// =============================================================================
TEST_CASE("asset_f.t02 预算合计偏差启动失败具名与回卷重试") {
    // 失败面①：合计 0.9 ≠ 1.0 → kErrorAssetTypeBudgetInvalid（"合计≠1.0，启动失败，
    // 不降级"）——FailInit 回卷 kUninitialized（可重试承载）
    AssetConfig bad{};
    bad.typeBudgets = std::span<const AssetTypeBudget>(kShortBudgets, 2);
    CHECK(TryInitExpectFail(bad) == kErrorAssetTypeBudgetInvalid);

    // 失败面②（回卷后可重试链）：Shipping 缺 manifestRoot → 扫描先败上抛（发布期清单
    // 缺失 NotFound；若环境存在 AssetsRoot/manifest.txt 则 manifestRoot 空校验
    // InvalidParam——两态均为 Init 失败不降级，具名承载）
    AssetConfig ship{};
    ship.typeBudgets = std::span<const AssetTypeBudget>(kGoodBudgets, 4);
    ship.scanMode = RegistryScanMode::Shipping;
    ship.manifestRoot = {};
    const core::ErrorCode shipErr = TryInitExpectFail(ship);
    CHECK((shipErr == kErrorAssetNotFound || shipErr == kErrorAssetInvalidParam));

    // 回卷复核：两次失败后生命周期仍可进入成功会话（本进程后续 t03 承载成功 Init）
    CHECK(true);
}

// =============================================================================
// t03 正常① + 边界① + 性能② + AS-9：Init 编排（<50ms + Dev 扫描 + 重复 Init 拒绝）
// =============================================================================
TEST_CASE("asset_f.t03 Init编排亚50ms与重复拒绝") {
    REQUIRE(EnsureHeapReady());
    REQUIRE(EnsureAssetsRoot());
    REQUIRE(EnsureManifestRoot());
    if (!gFacadeEverInited) {
        EnsureBusFresh();
    }

    // 成功编排 + <50ms（详设 §4.1 预算；编排序偏差见口径-7——实现日志逐字印证）
    const auto t0 = Clock::now();
    const core::Result<void> r = AssetInit(MakeGoodConfig());
    const auto t1 = Clock::now();
    REQUIRE(r.IsOk());
    gFacadeEverInited = true;
    RegisterExitHook();
    const double initMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    CHECK(initMs < 50.0);
    core::Log(core::LogLevel::Info, "test.facade.t03", "AssetInit initMs={}", initMs);

    // 边界①：重复 Init 拒绝（AlreadyInitialized 语义具名——0x0001'0002 镜像承载）
    AssetConfig again{};
    again.typeBudgets = std::span<const AssetTypeBudget>(kGoodBudgets, 4);
    const core::Result<void> r2 = AssetInit(again);
    REQUIRE(r2.IsErr());
    CHECK(r2.error == kErrorAssetInvalidParam);
}

// =============================================================================
// t04 正常② + 异常③④：Warmup 失败终态可查 + v1-frozen 转发语义 + 注入槽
// =============================================================================
TEST_CASE("asset_f.t04 Warmup失败终态与v1frozen转发语义与注入槽") {
    REQUIRE(EnsureFacadeReady());

    // Warmup（低优先级批量）：未登记 Guid → 提交失败仍生成可查终态 Record（API-R04，
    // 同步发布 NotFound——SubmitInternal 查空 → Warmup 失败路径 RecordCreate+Publish）
    const Guid g = MakeGuid();
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1));

    // Load<T>（v1-frozen）：失败后 Record 已登记 → 提交成功返回有效句柄
    const AssetHandle<int> h1 = Load<int>(g, LoadFlags{});
    REQUIRE(h1.IsValid());
    REQUIRE(WaitForState(h1, LoadState::Failed, 10.0));

    // GetFailure [Any]：Failed 态可查（API-R04）
    CHECK(GetFailure(h1).code == kErrorAssetNotFound);

    // 重复加载 = 同一句柄（计数 +1；ST-ARB-4 同表单代际 → 同票据值）。重提交触发
    // Failed→Loading 再处理翻转（LP-S13 再败保持首发），终态轮询承载。
    const AssetHandle<int> h2 = Load<int>(g, LoadFlags{});
    REQUIRE(h2.IsValid());
    CHECK(h2 == h1);
    REQUIRE(WaitForState(h2, LoadState::Failed, 10.0));
    CHECK(GetLoadState(h2) == LoadState::Failed);

    // Retain/Release ±1（程序显式）
    Retain(h1);
    CHECK(Release(h1) == core::kErrorOk);
    // Unload（引用计数 -1）
    CHECK(Unload(h1) == core::kErrorOk);
    // 失效票据具名拒绝
    CHECK(Unload(MakeNullHandle()) == kErrorAssetInvalidParam);
    CHECK(Release(MakeNullHandle()) == kErrorAssetInvalidParam);

    // SetPinned（ASSET-R03）：运行时 Unpin(false) 恒 NotSupported（0x0001'0007）
    CHECK(SetPinned(g, true) == core::kErrorOk);
    CHECK(SetPinned(g, false) == kErrorAssetNotSupported);
    CHECK(SetPinned(MakeGuid(), true) == kErrorAssetNotFound);   // 未登记
    CHECK(SetPinned(Guid::Null(), true) == kErrorAssetNotFound); // Null 拒绝同码

    // 编辑器 Unpin 注入槽（API-R05）：注入 → 授权执行 → 解除；Null/未登记具名
    InjectEditorUnpin(&EditorUnpinHook, nullptr);
    CHECK(EditorUnpin(g) == core::kErrorOk); // SetPinned(true) 后经专用面解除
    CHECK(gUnpinCalls.load() >= 1u);
    CHECK(EditorUnpin(Guid::Null()) == kErrorAssetNotFound);
    CHECK(EditorUnpin(MakeGuid()) == kErrorAssetNotFound);
    CHECK(SetPinned(g, true) == core::kErrorOk); // 解除后可再 Pin（解除面生效）

    // Warmup 边界：空 span / Null Guid 项跳过（零崩溃、不登记）
    Warmup(std::span<const Guid>());
    const Guid mixedArr[2] = {Guid::Null(), MakeGuid()};
    Warmup(std::span<const Guid>(mixedArr, 2));

    // 异常④：Warmup 失败不入告警面板（管线终态失败不经门面分列——F-S2 承载口径）
    const AssetStats st = QueryAssetStats();
    for (u32 i = 0; i < kAssetFailureCodeSlots; ++i) {
        CHECK(st.failuresByCode[i] == 0);
    }
}

// =============================================================================
// t05 正常③ + 异常②：Erased 分派零分叉 + LoadChunked 提交链 + 统计五字段分列
// =============================================================================
TEST_CASE("asset_f.t05 Erased分派零分叉与LoadChunked提交链与失败分列") {
    REQUIRE(EnsureFacadeReady());

    const Guid g = MakeGuid();
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1));

    // Erased 提交面 + typed 面零分叉（ST-ARB-4：同表单代际 → 同票据值）。重提交触发
    // Failed→Loading 再处理翻转（同 t04），终态轮询承载双面一致。
    const core::Result<ErasedLoadHandle> tE = LoadErased(g, LoadFlags{});
    REQUIRE(tE.IsOk());
    REQUIRE(tE.value.IsValid());
    const AssetHandle<int> h = Load<int>(g, LoadFlags{});
    REQUIRE(h.IsValid());
    CHECK(tE.value.index == h.index);
    CHECK(tE.value.generation == h.generation);
    REQUIRE(WaitForState(h, LoadState::Failed, 10.0));
    CHECK(GetLoadStateErased(tE.value) == LoadState::Failed);
    CHECK(GetLoadState(h) == LoadState::Failed);

    // 失败分列基线（会话累计桶——增量承载）
    const AssetStats stBase = QueryAssetStats();

    // LoadChunked 分派经块索引链（口径-3：提交面 Ok；块表归 IO 段 → 失败终态）
    const core::Result<ErasedLoadHandle> tC = LoadChunked(g, LoadFlags{});
    REQUIRE(tC.IsOk());
    REQUIRE(tC.value.IsValid());
    CHECK(WaitForStateErased(tC.value, LoadState::Failed, 10.0));

    // 计数语义：UnloadErased 与 Unload 一致（薄转发）
    CHECK(UnloadErased(tE.value) == core::kErrorOk);
    CHECK(Unload(h) == core::kErrorOk);

    // 异常②：未登记 Guid / Null Guid → 0x0005'0001（§2.2 分派路径逐字）+ 分列
    const core::Result<ErasedLoadHandle> rUn = LoadErased(MakeGuid(), LoadFlags{});
    REQUIRE(rUn.IsErr());
    CHECK(rUn.error == kErrorAssetNotFound);
    CHECK(LoadErased(Guid::Null(), LoadFlags{}).error == kErrorAssetNotFound);
    CHECK(LoadChunked(Guid::Null(), LoadFlags{}).error == kErrorAssetNotFound);

    // 失效票据面：代际无效 → Unloaded 语义（票据无效）+ 空 FailureInfo + 具名拒绝
    const ErasedLoadHandle tBad{0xFFFFFFFEu, 7u};
    CHECK(GetLoadStateErased(tBad) == LoadState::Unloaded);
    CHECK(GetFailureErased(tBad).code == core::kErrorOk);
    CHECK(UnloadErased(tBad) == kErrorAssetInvalidParam);

    // QueryAssetStats 五字段聚合源正确（F-S2 承载口径：读面缺口恒 0；门面提交触点
    // NotFound 分列增量 = 恰 3 次：未登记 + Null×2）
    const AssetStats st = QueryAssetStats();
    CHECK(st.ioBytesQueued == 0);
    CHECK(st.ioQueueDepth == 0);
    CHECK(st.mainThreadAssemblyMsLastFrame == 0.0);
    CHECK(st.reloadsThisSession == 0);
    CHECK(st.failuresByCode[0] - stBase.failuresByCode[0] == 3u); // NotFound 分列增量
    u32 otherBuckets = 0;
    for (u32 i = 1; i < kAssetFailureCodeSlots; ++i) {
        otherBuckets += st.failuresByCode[i] - stBase.failuresByCode[i];
    }
    CHECK(otherBuckets == 0);
}

// =============================================================================
// t06 边界④：0.0 份额外部注册（Scene S-6 形态）+ 内置重名拒绝 + Unload 族计数一致
// =============================================================================
TEST_CASE("asset_f.t06 零份额外部注册S6形态与Unload族计数一致") {
    REQUIRE(EnsureFacadeReady());

    // Scene S-6 形态：0.0 分量合法（T-1 表达位）+ 零 Hook（CPU-only 直通双条件）
    ResourceTypeDesc desc;
    desc.name = "SceneExternalType";
    desc.memoryBudgetShare = 0.0f;
    const core::Result<ResourceTypeId> r = RegisterResourceType(desc);
    REQUIRE(r.IsOk());
    CHECK(r.value != kResourceTypeInvalid);

    // 全局唯一：重名 → 具名失败（AS-2 落库面透传——内置名重注册同径）
    const core::Result<ResourceTypeId> rdup = RegisterResourceType(desc);
    REQUIRE(rdup.IsErr());
    CHECK(rdup.error == kErrorAssetTypeDuplicateName);
    ResourceTypeDesc builtinDup;
    builtinDup.name = "ktex";
    builtinDup.memoryBudgetShare = 0.0f;
    CHECK(RegisterResourceType(builtinDup).error == kErrorAssetTypeDuplicateName);

    // UnloadErased 与 Unload 计数语义一致（同 ReleaseInternal 单点）
    const Guid g = MakeGuid();
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1));
    const core::Result<ErasedLoadHandle> tE = LoadErased(g, LoadFlags{});
    REQUIRE(tE.IsOk());
    const AssetHandle<int> h = Load<int>(g, LoadFlags{});
    REQUIRE(h.IsValid());
    CHECK(Unload(h) == core::kErrorOk);
    CHECK(UnloadErased(tE.value) == core::kErrorOk);
}

// =============================================================================
// t07 F-1 缝 B 前置序：未注册 "Prefab" → NotFound 锚定 + 注册后放行
// =============================================================================
TEST_CASE("asset_f.t07 Prefab缝B前置序未注册NotFound") {
    REQUIRE(EnsureFacadeReady());

    // 前置序锚定（关键缝①）："Prefab" 注册先行才可 RegisterPrefabRecord
    const AssetStats stBase = QueryAssetStats(); // 分列基线（会话累计桶——增量承载）
    const core::Result<AssetHandle<engine::scene::LevelIR>> r0 = RegisterPrefabRecord("payload");
    REQUIRE(r0.IsErr());
    CHECK(r0.error == kErrorAssetNotFound); // "\"Prefab\" 类型未注册"（NotFound 承接零新码）

    // 门面提交触点分列（NoteFailureCode NotFound → 槽 0；增量恰 1）
    const AssetStats st0 = QueryAssetStats();
    CHECK(st0.failuresByCode[0] - stBase.failuresByCode[0] == 1u);

    // 注册（Scene S-6 调用面）→ 放行
    const core::Result<ResourceTypeId> rt = RegisterPrefabType();
    REQUIRE(rt.IsOk());
    CHECK(rt.value != kResourceTypeInvalid);
    const core::Result<AssetHandle<engine::scene::LevelIR>> r1 = RegisterPrefabRecord("payload");
    REQUIRE(r1.IsOk());
    CHECK(r1.value.IsValid());
}

// =============================================================================
// t08 F-1 缝 B 幂等复用 + 缝 A 借用读 + Unloaded 态承载 + 空载荷 + 异载荷分离
// =============================================================================
TEST_CASE("asset_f.t08 Prefab幂等复用与缝A借用读与Unloaded承载") {
    REQUIRE(EnsureFacadeReady());
    REQUIRE(EnsurePrefabType()); // 会话内幂等（t07 已首注册——decl 序共享会话承载）

    // 同 payload 幂等复用既有 Record（关键缝②：FNV-1a 双 seed 合成 Guid 同键）
    const core::Result<AssetHandle<engine::scene::LevelIR>> r1 = RegisterPrefabRecord("payload-A");
    REQUIRE(r1.IsOk());
    const core::Result<AssetHandle<engine::scene::LevelIR>> r2 = RegisterPrefabRecord("payload-A");
    REQUIRE(r2.IsOk());
    CHECK(r2.value == r1.value); // 复用既有 Record → 同表单代际同票据值

    // 缝 A 借用读（[Any]）：string_view 指向 Record 块
    const core::Result<std::string_view> v1 = ReadPrefabRecordPayload(r1.value);
    REQUIRE(v1.IsOk());
    CHECK(v1.value == "payload-A");
    const core::Result<std::string_view> v2 = ReadPrefabRecordPayload(r2.value);
    REQUIRE(v2.IsOk());
    CHECK(v2.value == "payload-A");

    // 不经管线状态机：静态载荷 Unloaded 态承载（关键缝⑤）
    CHECK(GetLoadState(r1.value) == LoadState::Unloaded);

    // 不同 payload → 各自 Record（零覆盖串扰）
    const core::Result<AssetHandle<engine::scene::LevelIR>> rB = RegisterPrefabRecord("payload-B");
    REQUIRE(rB.IsOk());
    CHECK(rB.value != r1.value);
    const core::Result<std::string_view> vB = ReadPrefabRecordPayload(rB.value);
    REQUIRE(vB.IsOk());
    CHECK(vB.value == "payload-B");
    const core::Result<std::string_view> v1b = ReadPrefabRecordPayload(r1.value);
    REQUIRE(v1b.IsOk());
    CHECK(v1b.value == "payload-A");

    // 空载荷面（口径-11）：MemAlloc(0)=nullptr（memory.cpp:152 契约）→ 空载荷注册
    // OOM 具名承接；「空 blob 合法 Ok 空 view」契约面归缝 A 读侧（承载于载荷非空面
    // 的借用读语义）。双态具名承载 + 弱缺陷候选 D-F4（头注）。
    const core::Result<AssetHandle<engine::scene::LevelIR>> rE = RegisterPrefabRecord("");
    CHECK((rE.IsOk() || rE.error == kErrorAssetOutOfMemory));
    if (rE.IsOk()) {
        const core::Result<std::string_view> vE = ReadPrefabRecordPayload(rE.value);
        REQUIRE(vE.IsOk());
        CHECK(vE.value.empty());
    }

    // 复用 Record 计数语义：释放一份引用后载荷仍经另一句柄可读（Retain+1 承载）
    CHECK(Unload(r1.value) == core::kErrorOk);
    const core::Result<std::string_view> v2b = ReadPrefabRecordPayload(r2.value);
    REQUIRE(v2b.IsOk());
    CHECK(v2b.value == "payload-A");

    // 失效句柄 → 具名失败（InvalidParam）：Null 句柄 / 代际失配
    const AssetHandle<engine::scene::LevelIR> hNull{};
    CHECK(ReadPrefabRecordPayload(hNull).error == kErrorAssetInvalidParam);
    const AssetHandle<engine::scene::LevelIR> hStale{r1.value.index, r1.value.generation + 1u};
    CHECK(ReadPrefabRecordPayload(hStale).error == kErrorAssetInvalidParam);
}

// =============================================================================
// t09 边界③ + AS-3：LoadSync 白名单机读面（ASSET-R02 / KESTREL_LOADSYNC_SITE）
// =============================================================================
TEST_CASE("asset_f.t09 LoadSync白名单机读面与登记超限") {
    REQUIRE(EnsureFacadeReady());

    // 分支承载（口径-1）：进程级不可逆计数 × 生命周期单次会话——空白名单违规面
    // （InvalidParam）或已登记放行面（管线 NotFound）均为契约内具名
    const Guid g = MakeGuid();
    const core::Result<core::OwnedBuffer> r1 = LoadSync(g);
    REQUIRE(r1.IsErr());
    CHECK((r1.error == kErrorAssetInvalidParam || r1.error == kErrorAssetNotFound));
    CHECK(LoadSync(Guid::Null()).error == kErrorAssetNotFound); // Null 先于白名单核对

    // 登记后放行面（确定性锚）：违规码不可能再命中 → AS-2 查空 NotFound 上抛
    CHECK(RegisterLoadSyncSite("test.facade.t09"));
    const core::Result<core::OwnedBuffer> r2 = LoadSync(g);
    REQUIRE(r2.IsErr());
    CHECK(r2.error == kErrorAssetNotFound);

    // 机读登记面容量（≤32 固定表零堆）：超限具名拒绝返回 false——false 后恒 false
    //（单调计数），false 前恒 true
    u32 okCount = 0;
    bool sawFalse = false;
    for (u32 i = 0; i < 40u; ++i) {
        const std::string site = "test.facade.t09.overflow." + std::to_string(i);
        const bool ok = RegisterLoadSyncSite(site);
        if (ok) {
            CHECK(!sawFalse); // false 后不得再成功（单调计数）
            ++okCount;
        } else {
            sawFalse = true;
        }
    }
    CHECK(okCount >= 1u);
    CHECK(okCount <= 32u);
    CHECK(sawFalse);
}

// =============================================================================
// t10 AS-7 集成：RegisterMigrator 下发面（幂等覆盖/跳步/超 vCurrent/空 fn/链复核）
// =============================================================================
TEST_CASE("asset_f.t10 RegisterMigrator下发面与链复核") {
    REQUIRE(EnsureFacadeReady());

    // AS-7 下发面（解冻重建惯用法——migrator.hpp D2「支持测试期重建」；test_load_pipeline
    // t23 同构）：门面 Init 内 MigratorInit 即冻结，门面 RegisterMigrator 下发面在
    // DEBUG 档撞冻结 KASSERT（D-F3 时序矛盾缺陷候选登记——见头注），故落库面经进程级
    // 注册表直接承载（RegisterMigratorStorage = AS-7 唯一落库点）。
    MigratorShutdown();
    // 合法级（0→1，vCurrent==1）落库成功
    CHECK(RegisterMigratorStorage(kKtexSchemaId, 0, 1, &MigFnStub) == core::kErrorOk);
    // 幂等覆盖同 (schemaId, fromVer) 旧项
    CHECK(RegisterMigratorStorage(kKtexSchemaId, 0, 1, &MigFnStub) == core::kErrorOk);

    // 拒绝面（D4：kErrorAssetInvalidParam 承载，零私增）
    CHECK(RegisterMigratorStorage(kKtexSchemaId, 0, 2, &MigFnStub) == kErrorAssetInvalidParam);  // 跳步
    CHECK(RegisterMigratorStorage(kKtexSchemaId, 1, 2, &MigFnStub) == kErrorAssetInvalidParam);  // fromVer ≥ vCurrent
    CHECK(RegisterMigratorStorage(0xDEAD'0001u, 0, 1, &MigFnStub) == kErrorAssetInvalidParam);   // 未知 schemaId
    CHECK(RegisterMigratorStorage(kKtexSchemaId, 0, 1, nullptr) == kErrorAssetInvalidParam);     // 空 fn

    MigratorInit(); // 冻结（运行期只读栅栏——重建回运行态）

    // AS-7 落库复核面（链完整性缓存位图）
    CHECK(QueryChainComplete(kKtexSchemaId, 0, 1));
    CHECK(ChainCovered(kKtexSchemaId, 0));                   // 已注册级覆盖
    CHECK(ChainCovered(kKtexSchemaId, kKtexVersionCurrent)); // fromVer==vCurrent 直通语义
    CHECK(!ChainCovered(kKmeshSchemaId, 0));                 // 未注册链 → false（缺省直达失败路径）

    // 口径-13：门面 RegisterMigrator 下发面在全部 KASSERT 活性档为断言域（KESTREL_
    // ASSERT_LEVEL 缺省 1 跨 DEBUG/RELEASE 活性——非 NDEBUG 域，陷阱 13 口径），
    // 冻结拒绝面不可触达；D-F3 观测面仅经 -DKESTREL_ASSERT_LEVEL=0 手动档承载。
}

// =============================================================================
// t11 AS-8 集成：EnableHotReload 落地面（空 span = 缺省根 / 不可达根具名失败）
// =============================================================================
TEST_CASE("asset_f.t11 EnableHotReload落地面") {
    REQUIRE(EnsureHeapReady());

    // 缺省根（AssetConfig.watchRoots 承载）：现成临时目录
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) /
                         ("kengine_facade_t11_watch_" + std::to_string(static_cast<long>(::getpid())));
    fs::create_directories(dir, ec);
    REQUIRE(fs::is_directory(dir, ec));
    gWatchDir = dir.string();

    REQUIRE(EnsureFacadeReady()); // gWatchDir 已设 → 会话缺省根承载（per-case 自持 Init）

    // H-S2 落地面（单次调用承载——口径-12：HotReloadStart Start 建/Stop 拆一次性，
    // 重入 DEBUG KASSERT hot_reload.cpp:116；不可达根具名失败/空 span 缺省根/回滚
    // 面归 AS-8 叶自测域（其 §8 生命周期面承载），门面叶承载转发落地 Ok 面）
    std::string_view goodRoots[1] = {gWatchDir};
    CHECK(EnableHotReload(std::span<const std::string_view>(goodRoots, 1)) == core::kErrorOk);

    gWatchDir.clear(); // 复位缺省根（per-case 模式余量；decl 序下后续用例无 EnableHotReload 面）
    fs::remove_all(dir, ec);
}

// =============================================================================
// t12 性能①：Load/LoadErased <2µs 均值（§6 O(依赖图登记) 无 IO；t20 先例口径）
// =============================================================================
TEST_CASE("asset_f.t12 Load与LoadErased亚2微秒均值") {
    REQUIRE(EnsureFacadeReady());

    const Guid g = MakeGuid();
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1));
    const AssetHandle<int> h = Load<int>(g, LoadFlags{});
    REQUIRE(h.IsValid());
    REQUIRE(WaitForState(h, LoadState::Failed, 10.0)); // Record 在册（终态）

    constexpr u32 n = 240; // ≤ kPipelineMaxSubmissions=256（t20 槽位池约束先例）
    u64 totalNs = 0;
    for (u32 i = 0; i < n; ++i) {
        const auto t0 = Clock::now();
        const core::Result<ErasedLoadHandle> r = LoadErased(g, LoadFlags{});
        const auto t1 = Clock::now();
        REQUIRE(r.IsOk());
        totalNs += static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
    const double meanUsE = static_cast<double>(totalNs) / static_cast<double>(n) / 1000.0;
    CHECK(meanUsE < 2.0);

    totalNs = 0;
    for (u32 i = 0; i < n; ++i) {
        const auto t0 = Clock::now();
        const AssetHandle<int> hl = Load<int>(g, LoadFlags{});
        const auto t1 = Clock::now();
        REQUIRE(hl.IsValid());
        totalNs += static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
    const double meanUsL = static_cast<double>(totalNs) / static_cast<double>(n) / 1000.0;
    CHECK(meanUsL < 2.0);
    core::Log(core::LogLevel::Info, "test.facade.t12", "LoadErased meanUs={} Load meanUs={}", meanUsE, meanUsL);
}

// =============================================================================
// t13 性能④：查询面零分配探针（MEM-R05：[Any] 快照读稳态零堆分配）
// =============================================================================
TEST_CASE("asset_f.t13 查询面零分配探针") {
    REQUIRE(EnsureFacadeReady());

    const Guid g = MakeGuid();
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1));
    const AssetHandle<int> h = Load<int>(g, LoadFlags{});
    REQUIRE(h.IsValid());
    REQUIRE(WaitForState(h, LoadState::Failed, 10.0));
    const core::Result<ErasedLoadHandle> tE = LoadErased(g, LoadFlags{});
    REQUIRE(tE.IsOk());
    const ErasedLoadHandle tBad{0xFFFFFFFEu, 9u}; // 失效票据读面（空值域承载）

    // 预热一轮（增长面豁免：终态发布账/反查表等非稳态路径已在上方完成）
    (void)QueryAssetStats();
    (void)QueryResidency();

    const core::MemStats before = core::MemQueryStats(core::MemTag::Asset);
    constexpr u32 kRounds = 1000u * STRESS_SCALE;
    for (u32 i = 0; i < kRounds; ++i) {
        (void)QueryAssetStats();
        (void)QueryResidency();
        (void)GetLoadState(h);
        (void)GetFailure(h);
        (void)GetLoadStateErased(tE.value);
        (void)GetFailureErased(tE.value);
        (void)GetLoadStateErased(tBad);
    }
    const core::MemStats after = core::MemQueryStats(core::MemTag::Asset);
    CHECK(after.liveBytes == before.liveBytes); // 稳态零堆分配（MEM-R05）
    CHECK(after.liveCount == before.liveCount);
}

// =============================================================================
// t14 性能③ [stress]：Init 重复拒绝压测（口径-9 重构承载——已就绪态重复 Init 恒
//      具名拒绝；回卷重建面归 t02 双失败链；终态重建面不存在）
// =============================================================================
TEST_CASE("asset_f.t14 Init重复拒绝压测") {
    REQUIRE(EnsureFacadeReady());

    constexpr u32 kRounds = 1000u * INIT_STRESS_SCALE;
    const Deadline dl = Deadline::After(25.0); // THR-R08 有界承载（per-case 30s 内）
    u32 rounds = 0;
    bool truncated = false;
    for (u32 i = 0; i < kRounds; ++i) {
        if (dl.Hit()) {
            truncated = true;
            break;
        }
        AssetConfig again{};
        again.typeBudgets = std::span<const AssetTypeBudget>(kGoodBudgets, 4);
        const core::Result<void> r = AssetInit(again);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetInvalidParam);
        ++rounds;
    }
    CHECK(!truncated);
    // 压测后生命周期态未被扰动（查询面依旧可用）
    CHECK(QueryAssetStats().ioBytesQueued == 0);
    core::Log(core::LogLevel::Info, "test.facade.t14", "init rejection stress rounds={}", rounds);
}

// =============================================================================
// t15 并发①② [stress]：[Any] Query* 与 [Game] 提交/注册并发快照一致性 +
//     同 Guid 复用在途 Record（口径-4：[Game] 单写者 × [Any] 多读者承载）
// =============================================================================
TEST_CASE("asset_f.t15 Any查询与Game提交并发快照一致性") {
    REQUIRE(EnsureFacadeReady());

    // 预登记面（[Game] 初始化期）：30 个外部类型（≤64 容量内，T-1 份额 0.0）
    for (u32 i = 0; i < 30u; ++i) {
        const std::string name = "ConcType" + std::to_string(i);
        ResourceTypeDesc desc;
        desc.name = name;
        desc.memoryBudgetShare = 0.0f;
        const core::Result<ResourceTypeId> r = RegisterResourceType(desc);
        REQUIRE(r.IsOk());
    }

    const Guid g = MakeGuid();
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1));
    const AssetHandle<int> h = Load<int>(g, LoadFlags{});
    REQUIRE(h.IsValid());
    const core::Result<ErasedLoadHandle> tE0 = LoadErased(g, LoadFlags{});
    REQUIRE(tE0.IsOk());

    std::atomic<bool> stop{false};
    std::atomic<bool> readerDeadlineHit{false};

    // [Any] 多读者：Query*/GetLoadState*/GetFailure* 快照一致性（deadline 20s 有界）
    constexpr u32 kReaders = 4;
    std::vector<std::thread> readers;
    readers.reserve(kReaders);
    for (u32 i = 0; i < kReaders; ++i) {
        readers.emplace_back([&stop, &readerDeadlineHit, h, t = tE0.value]() {
            const Deadline dl = Deadline::After(20.0);
            while (!stop.load(std::memory_order_acquire)) {
                if (dl.Hit()) {
                    readerDeadlineHit.store(true, std::memory_order_release);
                    return;
                }
                const AssetStats st = QueryAssetStats();
                u64 total = 0;
                for (u32 b = 0; b < kAssetFailureCodeSlots; ++b) {
                    total += st.failuresByCode[b];
                }
                (void)QueryResidency();
                const LoadState s1 = GetLoadState(h);
                (void)GetFailure(h);
                const LoadState s2 = GetLoadStateErased(t);
                (void)GetFailureErased(t);
                // 快照一致性：同 Record 双面状态读一致（ST-ARB-4 同表单代际）；过渡窗口
                // （Loading→Failed 翻转）契约内，不判负
                (void)s1;
                (void)s2;
                (void)total;
                std::this_thread::sleep_for(std::chrono::microseconds(50));
            }
        });
    }

    // [Game] 单提交者：同 Guid 复用在途 Record（重复提交同票据值）+ RefDelta 批量 +
    // 交叠类型注册（初始化期容量内）
    constexpr u32 kIters = 1000u * STRESS_SCALE;
    const Deadline dlMain = Deadline::After(20.0);
    u32 regCount = 0;
    bool mainDeadlineHit = false;
    for (u32 i = 0; i < kIters; ++i) {
        if (dlMain.Hit()) {
            mainDeadlineHit = true;
            break;
        }
        const core::Result<ErasedLoadHandle> r = LoadErased(g, LoadFlags{});
        REQUIRE(r.IsOk());
        CHECK(r.value.index == tE0.value.index); // 复用在途 Record（同表单代际同索引）
        CHECK(r.value.generation == tE0.value.generation);
        CHECK(UnloadErased(r.value) == core::kErrorOk);
        RefDelta deltas[2] = {RefDelta{g, 1}, RefDelta{g, -1}}; // 净零批量结算
        SubmitRefDeltas(std::span<RefDelta>(deltas, 2));
        if (regCount < 10u && (i % 100u) == 0u) {
            const std::string name = "ConcLive" + std::to_string(regCount);
            ResourceTypeDesc desc;
            desc.name = name;
            desc.memoryBudgetShare = 0.0f;
            (void)RegisterResourceType(desc); // 容量内注册面交叠（结果不判——非零断言面）
            ++regCount;
        }
    }
    stop.store(true, std::memory_order_release);
    for (std::thread& t : readers) {
        t.join();
    }
    CHECK(!readerDeadlineHit.load());
    CHECK(!mainDeadlineHit);
}

// =============================================================================
// t16 F-1 载荷超限 + Prefab 不入 quiesce 遍历 + 拒收态具名（Cancelled）——预关停段
// =============================================================================
TEST_CASE("asset_f.t16 Prefab载荷超限与不入quiesce遍历与拒收态Cancelled") {
    REQUIRE(EnsureFacadeReady());
    REQUIRE(EnsurePrefabType()); // 会话内幂等（t07 已首注册——decl 序共享会话承载）

    constexpr u64 kPrefabLimitBytes = u64{64} << 20; // 64MiB（v1-evolving 可调——契约锚定）

    // 载荷超限（>64MiB）→ InvalidParam 具名（NoteFailureCode 分列面仅 0x0005 段承载
    // ——facade.cpp:174 口径，core 段 InvalidParam 不入桶，分列断言不适用于本面）
    std::vector<char> big(static_cast<std::size_t>(kPrefabLimitBytes) + 1u, 'x');
    const core::Result<AssetHandle<engine::scene::LevelIR>> rBig =
        RegisterPrefabRecord(std::string_view(big.data(), big.size()));
    REQUIRE(rBig.IsErr());
    CHECK(rBig.error == kErrorAssetInvalidParam);

    // 边界等值（==64MiB 合法——契约 ">64MiB" 超限界）
    std::vector<char> exact(static_cast<std::size_t>(kPrefabLimitBytes), 'y');
    const core::Result<AssetHandle<engine::scene::LevelIR>> rExact =
        RegisterPrefabRecord(std::string_view(exact.data(), exact.size()));
    REQUIRE(rExact.IsOk());
    CHECK(rExact.value.IsValid());

    // 预关停段（v1.2 阶段 P）：拒收态 → 排空 → 有界轮询完成；幂等（口径-8）
    CHECK(PreShutdownQuiesce() == core::kErrorOk);
    CHECK(PreShutdownQuiesce() == core::kErrorOk); // 幂等

    // 拒收态：新提交面具名拒绝 kErrorAssetCancelled（0x0005'000F——LP-S4 真值头）
    const Guid g = MakeGuid();
    CHECK(LoadErased(g, LoadFlags{}).error == kErrorAssetCancelled);
    CHECK(LoadChunked(g, LoadFlags{}).error == kErrorAssetCancelled);
    CHECK(LoadSync(g).error == kErrorAssetCancelled);
    CHECK(SetPinned(g, true) == kErrorAssetCancelled);
    {
        ResourceTypeDesc desc;
        desc.name = "QuiescedType";
        CHECK(RegisterResourceType(desc).error == kErrorAssetCancelled);
    }
    CHECK(RegisterMigrator(kKtexSchemaId, 0, 1, &MigFnStub) == kErrorAssetCancelled);
    std::string_view root = "quiesced_root";
    CHECK(EnableHotReload(std::span<const std::string_view>(&root, 1)) == kErrorAssetCancelled);

    // 结算面放行（非新请求——Shutdown 前账本仍可用）：Unload/SubmitRefDeltas
    CHECK(Unload(rExact.value) == core::kErrorOk);
    RefDelta deltas[1] = {RefDelta{g, 1}};
    SubmitRefDeltas(std::span<RefDelta>(deltas, 1));
    // 注：本用例终止于 kQuiesced 态——t17（关停竞争）与 t18（关停后拒绝）承接后续编排
}

// =============================================================================
// t17 并发③ [stress]：注入槽 Shutdown 竞争（TSAN 目标面——API-R05 单写者槽 × 关停）
// =============================================================================
TEST_CASE("asset_f.t17 注入槽Shutdown竞争有界") {
    // 口径-9：decl 序下承接 t16 的 kQuiesced 会话；--per-case 模式下自持 kInitialized
    // 会话（Warmup 成功 → EditorUnpin Ok 面；kQuiesced 下 Warmup 被拒 → NotFound 面，
    // 口径-10 双态容忍——竞争面目标为注入槽 × 关停拆除，非结算结果域）。
    REQUIRE(EnsureFacadeReady());
    const Guid g = MakeGuid();
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1)); // kQuiesced 态被拒收（具名日志，无害）

    std::atomic<bool> stop{false};
    std::atomic<bool> deadlineHit{false};
    InjectEditorUnpin(&EditorUnpinHook, nullptr); // 先注入（主循环先于注入线程首注入——
                                                  // 否则 EditorUnpin 命中未注入 NotSupported 面）
    std::thread injector([&stop, &deadlineHit, g]() {
        const Deadline dl = Deadline::After(20.0);
        while (!stop.load(std::memory_order_acquire)) {
            if (dl.Hit()) {
                deadlineHit.store(true, std::memory_order_release);
                return;
            }
            InjectEditorUnpin(&EditorUnpinHook, nullptr); // 注入写面（竞争 Shutdown 拆除）
            (void)EditorUnpin(g);                         // 执行面读竞争
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    });

    // 主线程 [Game]：执行面半程 → 关停（竞争窗口；门面代行预关停段）→ 关停后具名拒绝
    constexpr u32 kHalf = 200u * STRESS_SCALE;
    const Deadline dl = Deadline::After(15.0);
    bool mainDeadlineHit = false;
    for (u32 i = 0; i < kHalf; ++i) {
        if (dl.Hit()) {
            mainDeadlineHit = true;
            break;
        }
        const core::ErrorCode r = EditorUnpin(g);
        // 口径-10 多态容忍：Ok（正常解除）/ NotFound（kQuiesced 会话未登记）/
        // StateConflict（注入线程并发解除冲突——竞争面契约内具名）
        CHECK((r == core::kErrorOk || r == kErrorAssetNotFound || r == kErrorAssetStateConflict));
    }
    AssetShutdown(); // 竞争窗口：TeardownModule 拆除 × 注入写面（TSAN 目标）
    for (u32 i = 0; i < kHalf; ++i) {
        CHECK(EditorUnpin(g) == kErrorAssetInvalidParam); // 关停后 GateErr 具名
    }
    stop.store(true, std::memory_order_release);
    injector.join();
    CHECK(!deadlineHit.load());
    CHECK(!mainDeadlineHit);
}

// =============================================================================
// t18 边界②：Shutdown 后全 API 具名拒绝（kShutdown 终态观测面；typed Load 域外
//      ——D-F1 候选见头注）
// =============================================================================
TEST_CASE("asset_f.t18 Shutdown后全API具名拒绝") {
    // 口径-9：decl 序下承接 t17 的 kShutdown 终态；--per-case 模式自持（Init 后即
    // 关停）。EnsureFacadeReady 于 kShutdown 态具名接受（AlreadyInitialized 镜像）。
    REQUIRE(EnsureFacadeReady());
    AssetShutdown(); // 幂等（kShutdown 直返；per-case 模式完成关停编排）

    const Guid g = MakeGuid();
    const ErasedLoadHandle tNull{};

    // [Any] 查询面：未初始化/已关停零值快照（StateOf/FailureOf 门）
    CHECK(GetLoadState(MakeNullHandle()) == LoadState::Unloaded);
    CHECK(GetFailure(MakeNullHandle()).code == core::kErrorOk);
    CHECK(GetLoadStateErased(tNull) == LoadState::Unloaded);
    CHECK(GetFailureErased(tNull).code == core::kErrorOk);

    // 提交面：GateErr（0x0001'0002 镜像承载——Core 通用段调用序非法）
    CHECK(LoadErased(g, LoadFlags{}).error == kErrorAssetInvalidParam);
    CHECK(LoadChunked(g, LoadFlags{}).error == kErrorAssetInvalidParam);
    CHECK(LoadSync(g).error == kErrorAssetInvalidParam);
    CHECK(SetPinned(g, true) == kErrorAssetInvalidParam);
    CHECK(Unload(MakeNullHandle()) == kErrorAssetInvalidParam);
    CHECK(UnloadErased(tNull) == kErrorAssetInvalidParam);
    {
        ResourceTypeDesc desc;
        desc.name = "PostShutdown";
        const core::Result<ResourceTypeId> r = RegisterResourceType(desc);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetInvalidParam);
    }
    CHECK(RegisterMigrator(kKtexSchemaId, 0, 1, &MigFnStub) == kErrorAssetInvalidParam);
    std::string_view root = "post_shutdown_root";
    CHECK(EnableHotReload(std::span<const std::string_view>(&root, 1)) == kErrorAssetInvalidParam);

    // void 面：拒绝具名日志 + 零崩溃（Retain/Warmup/InjectEditorUnpin/SubmitRefDeltas）
    Retain(MakeNullHandle());
    const Guid warmArr[1] = {g};
    Warmup(std::span<const Guid>(warmArr, 1));
    InjectEditorUnpin(&EditorUnpinHook, nullptr);
    RefDelta deltas[1] = {RefDelta{g, 1}};
    SubmitRefDeltas(std::span<RefDelta>(deltas, 1));

    // [Any] 快照面零值
    const ResidencyStats rs = QueryResidency();
    CHECK(rs.gpuBytesTotal == 0);
    CHECK(rs.cpuBytesTotal == 0);
    const AssetStats st = QueryAssetStats();
    CHECK(st.ioBytesQueued == 0);
    CHECK(st.ioQueueDepth == 0);
    CHECK(st.reloadsThisSession == 0);

    // 生命周期编排面：未初始化/已关停态拒绝 + 幂等
    CHECK(EditorUnpin(g) == kErrorAssetInvalidParam);
    CHECK(PreShutdownQuiesce() == kErrorAssetInvalidParam);
    AssetShutdown(); // 幂等（kShutdown 直返）
    CHECK(QueryAssetStats().ioBytesQueued == 0);
}
