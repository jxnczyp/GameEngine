// =============================================================================
// Asset/registry 叶（AS-2 注册表与生命周期核心）· 单元测试（test_registry.cpp）
// 依据：docs/asset/registry_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/asset/registry.hpp 模块内消费面契约（Record 生命周期与状态翻转 /
//       双句柄代际 / 引用计数与 RefDelta / 类型注册表存储 / Record 字段细粒度写读面）
//       + src/asset/registry.cpp 实现（磁盘为准；只读禁改）
// harness 风格：同构 tests/asset/test_guid.cpp（Catch2 amalgamated 自带 main /
//       "asset_rg.tNN" 命名 / 用例 ↔ §8 清单映射头注 / 4 空格缩进 / steady_clock
//       截止纪律）；EnsureHeapReady 幂等惯例同 tests/core/test_memory.cpp。
// 缝承接口径（#M14 前置 4）：
//   R-S1 FailureInfo/ErasedLoadHandle/RecordRef 暂承载 registry.hpp——测试按当前
//        承载面写（类型面/语义以 hpp 为准，asset_handle.h 扩面迁移后类型面不变）；
//   R-S3 asset_errors.h 未落位——错误码断言按实现 hpp 内镜像常量锚定（t01
//        static_assert 镜像组：0002/0004/0007/0008；0004 = 主会话仲裁直修
//        【0x0005'0009→0x0005'0004，与 persistence NotChunked 撞号勘误】，
//        0004/000A 待批注记口径照写；测试断言一律常量名锚定、禁 hardcode 字面量）；
//   R-S4 ValidateBudgetTotal 为 §4 Init 合计=1.0 终验编排位——t10 承载；
//   R-S5 ViewDeps/ViewGpuHandles const 读侧（主会话直修缝）：span 语义（当次调用、
//        禁缓存内部指针）以 t09 行为级锚定（内容正确性 + 每次调用重解析——不缓存
//        span 复用跨写面）。
// 直修背景（#M14 前置 2）：实现侧经主会话直修三处（core::Guid→asset::Guid ×12 /
//        R-S5 const Data const_cast 缝 ×2 + 头注回填锚 / nodiscard 吞败）——本
//        测试按直修后行为面锚定；R-S5 两处读侧语义有专门断言（t09）。
// 替身 TU 口径：无——被测叶自足闭包（registry.cpp + core 实现面），零替身 TU、
//        零预声明缝、零模板显式实例化需求；scene-B「真值 TU 入链重定义」预警
//        不适用（本文件零替身符号，登记表为空）。
//
// ============================ 运行说明（强制，#M14 口径） ====================
// 1. 整进程运行口径声明：本文件零进程级可变状态——每用例自建 Registry/FrameArena
//    （栈对象，用例退出即销毁）、自建测试数据；EnsureHeapReady 为进程级幂等
//    （GeneralHeapInit 重复 Init 拒绝视为就绪，与顺序无关）。--order decl 不适用
//    （无声明序耦合）；双模式兼容：整进程顺序运行与 tools/run_test.sh --per-case
//    逐用例隔离运行均通过；零跨用例状态依赖（Catch2 默认随机序可直接运行）。
//    文件尾 #if defined(REGISTRY_TEST_ASSERT_TRAP) 陷阱段为独立编译档（见下），
//    默认档（正常用例）在 DEBUG/RELEASE 下均不触发任何 KASSERT/abort。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/轮询循环一律
//    steady_clock 截止时间（worker 5s）退出，无无限阻塞等待；任何 TIMEOUT 视为
//    测试失败：
//      tools/run_test.sh ./test_registry             # 整进程 60s
//      tools/run_test.sh ./test_registry --per-case  # 逐用例隔离 30s/用例
// 3. DEBUG 断言陷阱段（文件尾 #if defined(REGISTRY_TEST_ASSERT_TRAP)，独立编译）：
//    发布契约违例（二次写入/顺序违例）与写面失效票据（Mutate/AllocHandle/
//    BumpGeneration 统一拦截）在 DEBUG 档 KASSERT = std::abort()，不能与正常用例
//    同进程（test_scene_hierarchy / test_mat 先例口径）。验证：单独 TU + 该宏 +
//    不定义 NDEBUG 编译，逐用例名过滤运行（退出码 134 / 信号 -6 = 通过）：
//      ./test_registry_asserts "asset_rg.trap01*"
//    RELEASE 主档（KESTREL_ASSERT_LEVEL 默认 1 = Minimal，KASSERT 仍生效）同样
//    依赖本分段隔离——正常用例全程避开违约路径。
//
// ============================ 编译命令（主会话执行） =========================
// 正常档（DEBUG）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_registry.cpp \
//     src/asset/registry.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_registry
// 陷阱档（独立 TU，不定义 NDEBUG；REGISTRY_TEST_ASSERT_TRAP 段参与编译）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DREGISTRY_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_registry.cpp \
//     src/asset/registry.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_registry_asserts
// 链接闭包注记：registry.cpp 零 asset 出边（Hook 仅指针存储不调用，§1.4）——
//   src/asset/ 下其余 TU（decoders.cpp/guid.cpp）不在本闭包；FailureInfo.message
//   构造经公开字段直填（memcpy），零 FixedStr256::Set 符号依赖。
//
// 主会话闸门命令：
//   python3 tools/gate.py fast asset/registry   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/registry   # 全闸门：DEBUG+RELEASE+trap 三态
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①状态机全迁移穷举（Unloaded→Loading→Ready→Evicting→Unloaded / →Failed 各支）
//   → t03（5×5 CAS 全矩阵：from 匹配 Ok + from 不匹配/失效票据 Conflict）
// 正常②Retain/Release 守恒 → t07（含瞬时负值合法 + 归正）
// 正常③重复 RecordCreate 返回既有 Record（重复 Load 计数语义数据位）→ t02
// 正常④类型注册落库 + Hook 指针读回一致 → t10
// 边界①瞬时负 refcount 合法且下帧归正 → t07（无池逐项降级路径）/ t08（结算池路径）
// 边界②0.0 份额注册通过合计校验（T-1 正例）→ t10（Scene S-6 形态：gpuAssembler=空）
// 边界③合计 0.999/1.001 拒绝（容差外）→ t10（0.999 = 终验 false；1.001 = 注册
//   即时拒绝 kErrorAssetTypeBudgetInvalid；容差内 1.00001 通过）
// 边界④代际递增后旧句柄（AssetHandle 与 ErasedLoadHandle 双票据）校验全部失效
//   → t05（含伪造代际/Null 票据/连续 bump）
// 边界⑤热重载 version+1 且代际不变（句柄仍有效）→ t06
// 异常①PublishFailure 后二次写入被拒（不可变契约）→ 正常档 t04（首发信息持续
//   可读 = 不可变观测锚）+ trap TU trap01（DEBUG 断言终止路径——双档分段承接）
// 异常②from 不匹配 Transition → Conflict → t03（CAS 矩阵 Conflict 面）
// 异常③重名类型注册失败 → t10
// 异常④Evicting→Load 中断重入路径 → t03（CAS 面）+ t16（时序化：重入→仲裁→恢复）
// 异常⑤Pinned 解除拒绝的数据判定（执行面归 AS-11）→ t16（数据面 SetPinned/
//   IsPinned 锚定；解除拒绝判定执行面 = AS-11——SKIP 注记，非本叶观测面）
// 异常⑥Failed 原因链可查（ReadFailure 语义）→ t04（配对发布 + 未 Failed 空值 +
//   失效票据空值）
// 并发①PublishFailure→Failed 配对的并发读者无数据竞争 → t13
// 并发②[Any] ReadLoadState 与 [Game] 翻转并发一致性 → t13（值域 + 发布配对一致）
// 并发③双票据同表并发校验 → t14（代际镜像对账 + 单调性）
// 并发④RefDelta 并发提交合并正确性 → t15（[Game] 单写者契约下批量结算 +
//   [Any] ReadRefcount 并发观测 + 终值对账；合并语义本体 = t08）
// 性能①满载 1 万条 O(1) 摊还回归 → t11（Lookup/Validate 聚合时序，10× 宽松阈值
//   防 CI 抖动；p99<1µs 精确预算归 M1 回归基准集）
// 性能②每帧路径零分配断言（分配探针）→ t09（MemQueryStats Asset+PerFrame 双 Tag
//   delta==0——黑盒可探的分配记账面）
// 集成①与 AS-3：中断重入 → t16
// 集成②与 AS-4：驱逐后代际失效 → t16（驱逐序全链：Evicting→释放→Bump→Unloaded
//   留存元数据 + 双票据失效）
// 集成③与 AS-8：版本单调 → t06
// 集成④与 AS-11：重复 Load 同句柄 → t02（重复 RecordCreate 同票据 + 引用计数不漂移）
//
// SKIP/对账注记（缺项对账）：
//   SKIP-1 代际回绕 Warn（边界行部分）：0xFFFFFFFF→1 回绕需 4.29e9 次
//     BumpGeneration（无代际注记公共面，纯循环超时间/内存预算）——回绕分支
//     （registry.cpp 代际回绕告警）留专项注入/集成期验证；回绕不中断语义的
//     行为面（重置为 1 后票据仍可签发）由 t05 连续 bump 间接承载。
//   SKIP-2 MergeAndSettle 池耗尽降级（返回 false → 逐项净结算）黑盒不可达：
//     FrameArena 容量耗尽走 C-ARB-2 溢出链（GeneralHeap 兜底），Alloc 黑盒内
//     不返回 nullptr——逐项降级净效应等效性经无池构造路径（t07/t08 双路径对照）
//     承接（settlement_pool=nullptr 构造 = §5 降级口径的直测位）。
//   SKIP-3 RecordCreate 上限/OOM 拒绝路径（池耗尽 Warn/deps OOM 回滚/主索引 OOM）：
//     确定性分配器无失败注入面，黑盒不可达；kMaxSegments 钳制 Warn 需 >1,048,576
//     条（内存预算外）——增长面本身经 t11 段扩容承接（懒扩容 + O(1) 摊还）。
//   SKIP-4 Pinned 解除拒绝判定执行面 = AS-11（详设 §2/§8 异常行明示）——本叶
//     数据面（SetPinned/IsPinned）t16 承载，判定执行面归 AS-11 叶测试。
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 比对结论：1 项缺陷候选（D-R1，已返修落盘并硬化，见下），其余实现行为与冻结
//   契约逐条一致（CAS 矩阵/发布契约配对/双票据同表代际/RefDelta 合并净结算/
//   类型注册校验链/0.0 份额 T-1/字段读写面/Shutdown 幂等——全部对账通过）。
// 缺陷候选 D-R1（BumpGeneration 后主索引存量票据代际未同步——回传 module-implementer
//   裁定）：guid_index_ 于 RecordCreate 时以 RecordRef{index, 1} 落库
//   （registry.cpp :137），BumpGeneration 仅递增记录代际（:232）不回写主索引；
//   驱逐后（代际 ≥2）"GUID 仍可重载"（详设 §2 BumpGeneration 行）路径失效：
//   LookupTypeByGuid/RecordCreate（重复 Load = 返回既有 Record）返回存量
//   RecordRef{index, 旧代际} = 失效票据——后续 Transition/AllocHandle（Resolve
//   代际不匹配）/Mutate 族（DEBUG KASSERT abort）全部受阻；无池路径 SubmitRefDelta
//  Batch（ApplyDelta → guid_index_ Find → Mutate）对驱逐后记录将触发 DEBUG abort。
//   契约依据：详设 §2「BumpGeneration…GUID 仍可重载」/§3「驱逐后留存元数据…GUID
//   仍可重载」/§2「LookupTypeByGuid：Guid → Record」。
//   【已返修落盘（2026-12-02，impl-asset-registry）】采纳「查找路径重铸」口径：
//   新增 internal 助手 CoinTicket(index)（index 位仅承载身份，代际以 Record 原子
//   值单点承载，越界/代际 0 → Null 票据，O(1) 零分配），RecordCreate 重复 Load
//   路径/LookupTypeByGuid/ApplyDelta（无池降级路径）三处消费点改走重铸；
//   BumpGeneration 本体未改（仍仅递增代际 + 旧句柄失效——契约语义不变）；
//   MergeAndSettle 按 rec_index 直落 refcount 本就不经票据代际，无需改动。
//   测试已同步硬化（软观测注记移除）：t05/t16 重载票据有效性 +
//   rel.generation == 记录当前代际 改为 REQUIRE，并以重载票据驱动翻转做端到端
//   有效性验证（返修前失效票据此处为 Conflict）。
// 登记-1（口径注记，非缺陷）：Transition 为通用 CAS 翻转面（详设 §2「CAS 翻转，
//   from 不匹配 → Conflict」），状态机合法性（如 Unloaded→Ready 是否合法序）为
//   调用方纪律——穷举矩阵按 CAS 语义验证（from 匹配即 Ok），与 §5「状态机穷举
//   测试覆盖」口径一致；非法序的仲裁路径（Evicting→Load 重入）t16 时序化锚定。
// 登记-2（口径注记，非缺陷）：Record.type 字段写面（SetType）无公共读访问器
//   （读面经 LookupTypeDesc 走类型注册表、非记录字段）——t09 以写面无崩溃 +
//   全用例一致性承接；读面缺口如需锚定建议实现侧提供 DEBUG 观测锚点（非本叶契约）。
// 登记-3（口径注记，非缺陷）：t10 合计校验时序 = 逐笔 RegisterTypeStorage 仅做
//   单笔/越顶校验（R-S4：合计==1.0 无法在序列中途判定）→ 0.999 形态在逐笔路径
//   合法通过、由 ValidateBudgetTotal 终验拒绝（详设 §4「合计=1.0 校验，失败=启动
//   失败」编排位）——两段校验面分别锚定（t10 边界③）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/registry.hpp"

namespace asset = engine::asset;
namespace core = engine::core;

using core::u32;
using core::u64;
using core::u8;

// =============================================================================
// 冻结面编译期镜像（比对基准 = 冻结详设 §2 契约 + 实现 hpp 承载面；t01 合规锚点）
// =============================================================================
static_assert(asset::kErrorAssetStateConflict == 0x0005'000Bu,
              "错误码镜像（asset_errors.h 唯一真值头落位裁定，主会话直修 2026-12-02）："
              "Asset 段 000B StateConflict——Transition from 不匹配/CAS 失败/失效票据"
              "（原镜像 0002 弃用——0002 = CorruptData Core §7 终态）");
static_assert(asset::kErrorAssetTypeDuplicateName == 0x0005'000Cu,
              "错误码镜像（asset_errors.h 落位裁定）：Asset 段 000C TypeDuplicateName"
              "——类型名全局唯一冲突（原镜像 0007 弃用——0007 = MigratorMissing 终态）");
static_assert(asset::kErrorAssetTypeBudgetInvalid == 0x0005'000Du,
              "错误码镜像（asset_errors.h 落位裁定）：Asset 段 000D TypeBudgetInvalid"
              "——share 越界/合计越顶（原镜像 0008 弃用——0008 = MigrationFailed 终态）");
static_assert(asset::kErrorAssetTypeInvalidParam == 0x0005'000Eu,
              "错误码镜像（asset_errors.h 落位裁定）：Asset 段 000E TypeInvalidParam"
              "——类型名非法/超长/容量耗尽（原镜像 0004 弃用——0004 = DependencyCycle 终态；"
              "叶专属申请记法自 000A 起顺位承接，guardian 闸门待批）");
static_assert(asset::kResourceTypeInvalid == 0u,
              "ResourceTypeId 契约：0 = 无效，存储位从 1 起（registry.hpp）");
static_assert(static_cast<u8>(asset::LoadState::Unloaded) == 0 &&
                  static_cast<u8>(asset::LoadState::Loading) == 1 &&
                  static_cast<u8>(asset::LoadState::Ready) == 2 &&
                  static_cast<u8>(asset::LoadState::Failed) == 3 &&
                  static_cast<u8>(asset::LoadState::Evicting) == 4,
              "LoadState v1-frozen 枚举值序（详设 §2：05 §2.1 状态机）");
static_assert(std::is_trivially_copyable_v<asset::RecordRef> &&
                  std::is_trivially_copyable_v<asset::ErasedLoadHandle> &&
                  std::is_trivially_copyable_v<asset::FailureInfo>,
              "RecordRef/ErasedLoadHandle/FailureInfo 值语义票据（R-S1 承载面：值语义，零分配）");
static_assert(sizeof(asset::AssetHandle<void>) == 8 &&
                  alignof(asset::AssetHandle<void>) == 4 &&
                  std::is_trivially_copyable_v<asset::AssetHandle<void>>,
              "AssetHandle<T> = core::Handle<T> 契约：8 bytes / align 4 / trivially copyable");
// 主会话直修：IsValid() 非 constexpr（实现 :63/:74 运行时谓词）——static_assert 改
// t02 起步段运行时锚（Null 票据语义面保留，见 NullRefRuntimeAnchor）；
// Null 票据常量性质经字段值直接断言（index/generation 字面值可 constexpr）。
static_assert(asset::RecordRef::Null().index == 0xFFFFFFFFu && asset::RecordRef::Null().generation == 0u,
              "Null 票据契约：index=0xFFFFFFFF / generation=0 保留 Null 语义（MEM-R04 同构）");
static_assert(std::is_same_v<decltype(&asset::Registry::Transition),
                             core::ErrorCode (asset::Registry::*)(asset::RecordRef,
                                                                  asset::LoadState,
                                                                  asset::LoadState)>,
              "Transition 签名镜像（详设 §2 逐字：CAS 翻转面）");
static_assert(std::is_same_v<decltype(&asset::Registry::ReadLoadState),
                             asset::LoadState (asset::Registry::*)(asset::RecordRef) const noexcept>,
              "ReadLoadState 签名镜像（详设 §2：[Any] 原子读 O(1)）");
static_assert(std::is_same_v<decltype(&asset::Registry::SubmitRefDeltaBatch),
                             void (asset::Registry::*)(std::span<const asset::RefDelta>) noexcept>,
              "SubmitRefDeltaBatch 签名镜像（详设 §2.5：同帧合并结算）");
static_assert(std::is_same_v<decltype(&asset::Registry::RegisterTypeStorage),
                             core::Result<asset::ResourceTypeId> (asset::Registry::*)(
                                 const asset::ResourceTypeDesc&)>,
              "RegisterTypeStorage 签名镜像（详设 §2：Result 承载具名失败）");
static_assert(std::is_same_v<decltype(&asset::Registry::ValidateHandle),
                             asset::RecordRef (asset::Registry::*)(asset::AssetHandle<void>)
                                 const noexcept>,
              "ValidateHandle 签名镜像（详设 §2：[Any] 代际校验 O(1)）");
static_assert(std::is_same_v<decltype(&asset::Registry::ValidateBudgetTotal),
                             bool (asset::Registry::*)() const noexcept>,
              "ValidateBudgetTotal 签名镜像（R-S4：§4 Init 合计终验编排位）");

namespace {

// ---- 测试数据源（确定性构造，无随机依赖）------------------------------------

asset::Guid MakeGuid(u64 seq) {
    // hi 非零、lo 非零且随 seq 严格递增——seq 全值域两两相异且恒非 Null。
    return asset::Guid{0xA55E7000'00000000ull + (seq >> 8), 0x0000'00FF'FFFF'0000ull + seq};
}

// FailureInfo 构造（公开字段直填——零 FixedStr256::Set 符号依赖，链接闭包注记）。
asset::FailureInfo MakeFailureInfo(core::ErrorCode code, std::string_view msg) {
    asset::FailureInfo f{};
    f.code = code;
    const std::size_t n =
        msg.size() < sizeof(f.message.chars) ? msg.size() : sizeof(f.message.chars) - 1;
    if (n > 0) {
        std::memcpy(f.message.chars, msg.data(), n);
    }
    f.message.size = static_cast<core::u32>(n);
    return f;
}

// Hook 指针桩（本 TU 测试侧函数——非替身：被测面仅存指针不调用，§1.4）。
asset::DecodeResult TestLoaderHook(const asset::DecodeContext&) {
    return asset::DecodeResult{};
}
void TestGpuAssemblerHook(const asset::DecodeContext&, void*) {}
void TestEvictorHook(void*) {}

asset::ResourceTypeDesc MakeDesc(std::string_view name, float share, bool cpuOnly) {
    asset::ResourceTypeDesc d{};
    d.name = name;
    d.memoryBudgetShare = share;
    d.loader = &TestLoaderHook;
    d.gpuAssembler = cpuOnly ? nullptr : &TestGpuAssemblerHook;
    d.evictor = &TestEvictorHook;
    return d;
}

// ---- heap 就绪惯例（test_memory.cpp EnsureHeapReady 同口径：幂等）------------
constexpr core::AllocProfile kTestProfile{u64{64} << 20, u64{1} << 20}; // 64MB / 1MB
constexpr core::ErrorCode kExpectInfraErr = 0x0014u; // memory.cpp 重复 Init 占位段

bool EnsureHeapReady() {
    const core::Result<void> r = core::GeneralHeapInit(kTestProfile);
    return r.IsOk() || r.TryUnwrap() == kExpectInfraErr;
}

// ---- 代际探测（公共面黑盒观测记录当前代际——ValidateHandle 逐值试探）----------
u32 ProbeGeneration(const asset::Registry& reg, u32 index) {
    for (u32 g = 1; g <= 32; ++g) {
        if (reg.ValidateHandle(asset::AssetHandle<void>{index, g}).IsValid()) {
            return g;
        }
    }
    return 0;
}

// ---- 状态机穷举驱动（t03）：以被测 CAS 单步定位目标态（登记-1 口径）-----------
void DriveTo(asset::Registry& reg, asset::RecordRef rec, asset::LoadState target) {
    if (target == asset::LoadState::Failed) {
        // 发布契约前置（顺序违例路径归 trap TU——正常档先发布后翻转）
        reg.PublishFailure(rec, MakeFailureInfo(0x41u, "matrix publish"));
    }
    REQUIRE(reg.Transition(rec, reg.ReadLoadState(rec), target) == core::kErrorOk);
    REQUIRE(reg.ReadLoadState(rec) == target);
}

// ---- 并发用例统一截止时间（强制：steady_clock，超时置失败标志后退出）----------
using SteadyClock = std::chrono::steady_clock;

bool DeadlineHit(const SteadyClock::time_point& tp) {
    return SteadyClock::now() >= tp;
}

constexpr std::chrono::seconds kWorkerDeadline{5}; // 并发 worker 截止时间

} // namespace

// =============================================================================
// asset_rg.t01 —— 合规锚点（错误码镜像 + 值类型契约 + 签名 v1-frozen 镜像）
// §8：合规行（R-S1~S4 承载面/错误码通道）——编译期部分以文件头 static_assert
//     镜像组锚定（R-S3：asset_errors.h 未落位，按实现 hpp 镜像常量锚定）；
//     全仓符号 grep 归主会话闸门（test_prefab t01 先例）。本用例承载运行期镜像值。
// =============================================================================
TEST_CASE("asset_rg.t01 合规锚点 编译期镜像与值类型契约") {
    // Null 票据运行期值域（与 static_assert 互补——static 成员函数路径）
    const asset::RecordRef nullRef = asset::RecordRef::Null();
    REQUIRE(nullRef.index == 0xFFFFFFFFu);
    REQUIRE(nullRef.generation == 0u);
    const asset::ErasedLoadHandle nullEh = asset::ErasedLoadHandle::Null();
    REQUIRE(nullEh.index == 0xFFFFFFFFu);
    REQUIRE(nullEh.generation == 0u);
    // LoadState 值域运行期镜像
    REQUIRE(asset::LoadState::Unloaded == static_cast<asset::LoadState>(0));
    REQUIRE(asset::LoadState::Loading == static_cast<asset::LoadState>(1));
    REQUIRE(asset::LoadState::Ready == static_cast<asset::LoadState>(2));
    REQUIRE(asset::LoadState::Failed == static_cast<asset::LoadState>(3));
    REQUIRE(asset::LoadState::Evicting == static_cast<asset::LoadState>(4));
    // 镜像错误码两两相异（分段无重叠）
    REQUIRE(asset::kErrorAssetStateConflict != asset::kErrorAssetTypeDuplicateName);
    REQUIRE(asset::kErrorAssetTypeDuplicateName != asset::kErrorAssetTypeBudgetInvalid);
    REQUIRE(asset::kErrorAssetTypeBudgetInvalid != asset::kErrorAssetTypeInvalidParam);
    // App/Renderer/RAHI/Scene 符号零引用（X08）：本 TU include 面白名单 =
    // asset/registry.hpp（自含 asset.h/decoders.hpp/guid.hpp/core 契约头）——
    // 全仓 grep 归闸门；t01 行为级零外泄（零跨模块调用面）。
}

// =============================================================================
// asset_rg.t02 —— RecordCreate 基础语义（§8 正常③ + 集成④ + §2 RecordCreate 行）
// 创建（Unloaded 初始/代际 1 票据/deps 拷贝）+ 主索引回寻 + 重复 RecordCreate 同
// 票据（重复 Load 计数语义数据位——引用计数不漂移）+ Null Guid 拒绝 + 未登记回寻。
// =============================================================================
TEST_CASE("asset_rg.t02 RecordCreate 基础语义与重复 Load 同票据") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(64);

    const asset::Guid g1 = MakeGuid(1);
    const asset::Guid g2 = MakeGuid(2);
    const asset::Guid g3 = MakeGuid(3);

    // ---- 创建：初始 Unloaded、代际 1、主索引回寻一致 ----
    const std::vector<asset::Guid> deps{g2, g3};
    const asset::RecordRef rec = reg.RecordCreate(g1, deps, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    REQUIRE(rec.index == 0u);
    REQUIRE(rec.generation == 1u); // 代际 0 保留 Null 语义（MEM-R04），首记从 1 起
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
    REQUIRE(reg.ReadRefcount(rec) == 0);

    // deps 拷贝（Record 持有——调用方 span 生命周期无关）
    const std::span<const asset::Guid> view = reg.ViewDeps(rec);
    REQUIRE(view.size() == 2u);
    REQUIRE(((view[0].hi == g2.hi) && (view[0].lo == g2.lo))); // 主会话直修：Catch && 守卫整体括号
    REQUIRE(((view[1].hi == g3.hi) && (view[1].lo == g3.lo))); // 同上

    // 主索引：LookupTypeByGuid 回寻同一票据
    const asset::RecordRef found = reg.LookupTypeByGuid(g1);
    REQUIRE(found.IsValid());
    REQUIRE(found.index == rec.index);
    REQUIRE(found.generation == rec.generation);

    // ---- 重复 RecordCreate = 返回既有 Record（重复 Load 计数语义数据位，§2）----
    const asset::RecordRef again = reg.RecordCreate(g1, {}, asset::LoadFlags{});
    REQUIRE(again.IsValid());
    REQUIRE(again.index == rec.index);
    REQUIRE(again.generation == rec.generation);
    REQUIRE(reg.ReadRefcount(rec) == 0); // 重复创建不产生引用计数漂移（计数归 Retain/delta）
    REQUIRE(reg.ViewDeps(rec).size() == 2u); // deps 不被重复创建覆盖

    // ---- 未登记 Guid / Null Guid 回寻 = 空可选值承载 ----
    const asset::RecordRef missing = reg.LookupTypeByGuid(MakeGuid(999));
    REQUIRE(!missing.IsValid());
    const asset::RecordRef nullLookup = reg.LookupTypeByGuid(asset::Guid::Null());
    REQUIRE(!nullLookup.IsValid());

    // ---- Null Guid 创建拒绝 = Null 票据（API-R04 Warn 不静默——日志通道行为级）----
    const asset::RecordRef rejected = reg.RecordCreate(asset::Guid::Null(), deps, asset::LoadFlags{});
    REQUIRE(!rejected.IsValid());
    REQUIRE(reg.LookupTypeByGuid(asset::Guid::Null()).IsValid() == false); // 拒绝路径零入账

    // ---- 多依赖记录（依赖图登记面）----
    const std::vector<asset::Guid> wide{g1, g2, g3, MakeGuid(4), MakeGuid(5)};
    const asset::RecordRef recWide = reg.RecordCreate(MakeGuid(6), wide, asset::LoadFlags{});
    REQUIRE(recWide.IsValid());
    REQUIRE(recWide.index == rec.index + 1u); // 顺序入账（O(1) 摊还索引分配）
    REQUIRE(reg.ViewDeps(recWide).size() == 5u);
}

// =============================================================================
// asset_rg.t03 —— 状态机 CAS 穷举矩阵（§8 正常① + 异常② + §5 Conflict 行）
// 5×5 全 (from,to) 矩阵：from 匹配 → CAS Ok 且 ReadLoadState==to；from 不匹配
// （全部异态参数）→ Conflict；失效票据 → Conflict（空值域承载无崩溃）。
// 状态机合法性为调用方纪律（登记-1）——本用例验证 CAS 语义与 Conflict 仲裁位本体。
// =============================================================================
TEST_CASE("asset_rg.t03 状态机 CAS 穷举与 Conflict 仲裁面") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(64);

    const std::array<asset::LoadState, 5> states{
        asset::LoadState::Unloaded, asset::LoadState::Loading, asset::LoadState::Ready,
        asset::LoadState::Failed, asset::LoadState::Evicting};

    u32 seq = 100;
    for (const asset::LoadState from : states) {
        for (const asset::LoadState to : states) {
            // 每对 (from,to) 独立记录——穷举互不串扰
            const asset::RecordRef rec = reg.RecordCreate(MakeGuid(seq++), {}, asset::LoadFlags{});
            REQUIRE(rec.IsValid());
            DriveTo(reg, rec, from); // 发布契约前置由 DriveTo 承接（from==Failed 分支）

            // from 匹配 → CAS Ok（含 from==to 同值 CAS——写同值成功）
            if (to == asset::LoadState::Failed && from != asset::LoadState::Failed) {
                // 主会话直修（gate）：to==Failed 的翻转需先 PublishFailure（§5 行 2
                // 发布契约配对——DriveTo 仅覆盖 from==Failed 分支；每对独立记录，
                // 无二次写入面）
                reg.PublishFailure(rec, MakeFailureInfo(0x42u, "matrix publish to"));
            }
            REQUIRE(reg.Transition(rec, from, to) == core::kErrorOk);
            REQUIRE(reg.ReadLoadState(rec) == to);

            // from 不匹配 → Conflict（全部异态参数逐一遍历——CAS 失败路径）
            for (const asset::LoadState wrong : states) {
                if (wrong == to) {
                    continue; // wrong==current(to) 的同值 CAS 属 from 匹配语义，不属违约
                }
                REQUIRE(reg.Transition(rec, wrong, to) == asset::kErrorAssetStateConflict);
            }
        }
    }

    // ---- 失效票据 → Conflict（§2「失效票据 → Conflict」；空值域承载无崩溃）----
    const asset::RecordRef live = reg.RecordCreate(MakeGuid(seq++), {}, asset::LoadFlags{});
    REQUIRE(live.IsValid());
    const asset::RecordRef stale{live.index, 999u}; // 代际伪造（Resolve 失配 → nullptr）
    REQUIRE(reg.Transition(stale, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            asset::kErrorAssetStateConflict);
    REQUIRE(reg.Transition(asset::RecordRef::Null(), asset::LoadState::Unloaded,
                           asset::LoadState::Loading) == asset::kErrorAssetStateConflict);
    const asset::RecordRef beyond{0xFFFFFFFEu, 1u}; // 越界索引
    REQUIRE(reg.Transition(beyond, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            asset::kErrorAssetStateConflict);
}

// =============================================================================
// asset_rg.t04 —— 发布契约与 Failed 原因链（§8 异常①⑥ + §4 配对发布时序）
// PublishFailure→Transition(→Failed) 严格配对（正常档"先发布后翻转"面）；未 Failed
// 读取返回空可选值；Failed 后原因链可查（code/message 配对）；首发信息持续可读 =
// 不可变契约观测锚（二次写入拒绝的 DEBUG 断言路径归 trap TU trap01——双档分段）。
// =============================================================================
TEST_CASE("asset_rg.t04 发布契约与 Failed 原因链") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);

    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(200), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());

    // ---- 未 Failed：空可选值承载（§2 ReadFailure 行）----
    const asset::FailureInfo f0 = reg.ReadFailure(rec);
    REQUIRE(f0.code == core::kErrorOk);
    REQUIRE(f0.message.IsEmpty());

    // ---- 未 Failed 时发布：state 仍 Unloaded → ReadFailure 仍空（state 配对面）----
    const asset::FailureInfo info = MakeFailureInfo(0x5E0u, "decode failure: bad magic");
    reg.PublishFailure(rec, info);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded); // 发布不翻转状态
    REQUIRE(reg.ReadFailure(rec).message.IsEmpty()); // state != Failed → 空（§2 语义）
    REQUIRE(reg.ReadFailure(rec).code == core::kErrorOk);

    // ---- 加载失败支：Unloaded→Loading→Failed（先发布后翻转，§4 配对）----
    REQUIRE(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            core::kErrorOk);
    REQUIRE(reg.ReadFailure(rec).message.IsEmpty()); // Loading 态仍空
    REQUIRE(reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Failed) ==
            core::kErrorOk);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Failed);

    // ---- 原因链可查：code/message 逐字段配对 ----
    const asset::FailureInfo f1 = reg.ReadFailure(rec);
    REQUIRE(f1.code == info.code);
    REQUIRE(f1.message.View() == info.message.View());

    // ---- 不可变观测锚（二次写入拒绝归 trap TU）：首发信息持续可读、状态稳定 ----
    REQUIRE(reg.ReadFailure(rec).code == info.code);
    REQUIRE(reg.ReadFailure(rec).message.View() == info.message.View());
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Failed);

    // ---- Ready 支（GPU 装配失败形态）：另一记录 Ready→Failed 亦可查 ----
    const asset::RecordRef rec2 = reg.RecordCreate(MakeGuid(201), {}, asset::LoadFlags{});
    REQUIRE(rec2.IsValid());
    REQUIRE(reg.Transition(rec2, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            core::kErrorOk);
    REQUIRE(reg.Transition(rec2, asset::LoadState::Loading, asset::LoadState::Ready) ==
            core::kErrorOk);
    const asset::FailureInfo info2 = MakeFailureInfo(0x5E1u, "gpu assemble failed");
    reg.PublishFailure(rec2, info2);
    REQUIRE(reg.Transition(rec2, asset::LoadState::Ready, asset::LoadState::Failed) ==
            core::kErrorOk);
    const asset::FailureInfo f2 = reg.ReadFailure(rec2);
    REQUIRE(f2.code == info2.code);
    REQUIRE(f2.message.View() == info2.message.View());
    REQUIRE(reg.ReadFailure(rec).code == info.code); // 记录间原因链互不串扰

    // ---- 失效票据 → 空可选值（无崩溃）----
    const asset::FailureInfo fnull = reg.ReadFailure(asset::RecordRef::Null());
    REQUIRE(fnull.code == core::kErrorOk);
    REQUIRE(fnull.message.IsEmpty());
}

// =============================================================================
// asset_rg.t05 —— 双句柄代际（§8 边界④ + §2 双票据契约 + R-1 方案 A 同表）
// AllocHandle/AllocErasedHandle 同表单代际；BumpGeneration 后两种票据旧句柄全部
// 失效；连续 bump 单调；伪造代际/Null 票据校验失效；GUID 重载语义（D-R1 硬化：
// 查找重铸后重载票据有效且代际同步）。
// =============================================================================
TEST_CASE("asset_rg.t05 双票据同表代际与失效语义") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);

    const asset::Guid g = MakeGuid(300);
    const asset::RecordRef rec = reg.RecordCreate(g, {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());

    // ---- 同表签发：双票据并存、代际一致（R-1 方案 A）----
    const asset::AssetHandle<void> h1 = reg.AllocHandle(rec);
    const asset::ErasedLoadHandle e1 = reg.AllocErasedHandle(rec);
    REQUIRE(h1.IsValid());
    REQUIRE(h1.index == rec.index);
    REQUIRE(h1.generation == 1u);
    REQUIRE(e1.IsValid());
    REQUIRE(e1.index == rec.index);
    REQUIRE(e1.generation == 1u);

    // ---- 校验：双票据 → 同一 RecordRef；Null/伪造代际 → 空可选值 ----
    const asset::RecordRef vh1 = reg.ValidateHandle(h1);
    REQUIRE(vh1.IsValid());
    REQUIRE(vh1.index == rec.index);
    REQUIRE(vh1.generation == 1u);
    const asset::RecordRef ve1 = reg.ValidateErasedHandle(e1);
    REQUIRE(ve1.IsValid());
    REQUIRE(ve1.index == rec.index);
    REQUIRE(ve1.generation == 1u);
    REQUIRE(!reg.ValidateHandle(asset::AssetHandle<void>::Null()).IsValid());
    REQUIRE(!reg.ValidateErasedHandle(asset::ErasedLoadHandle::Null()).IsValid());
    const asset::AssetHandle<void> forged{rec.index, 9u};
    REQUIRE(!reg.ValidateHandle(forged).IsValid());
    const asset::ErasedLoadHandle forgedE{rec.index, 0u}; // 代际 0 = Null 语义域
    REQUIRE(!reg.ValidateErasedHandle(forgedE).IsValid());

    // ---- 驱逐序：BumpGeneration → 两种票据旧句柄全部失效（§2）----
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded); // bump 不触状态
    reg.BumpGeneration(rec);
    REQUIRE(!reg.ValidateHandle(h1).IsValid());
    REQUIRE(!reg.ValidateErasedHandle(e1).IsValid());
    const asset::RecordRef vhOld = reg.ValidateHandle(h1);
    REQUIRE(!vhOld.IsValid());

    // ---- 新票据 = 代际 2；连续 bump 单调（回绕重置分支归 SKIP-1）----
    // 主会话直修（gate）：BumpGeneration 后旧 rec 票据同表失效（AllocHandle 对
    // 失效票据 DEBUG KASSERT，registry.cpp:198 契约面）——重取走 GUID 重铸通道
    // （D-R1 CoinTicket 口径，§2「GUID 仍可重载」；与下方 :591 rel 段同源）。
    asset::RecordRef cur = reg.LookupTypeByGuid(g);
    REQUIRE(cur.IsValid());
    const asset::AssetHandle<void> h2 = reg.AllocHandle(cur);
    REQUIRE(h2.IsValid());
    REQUIRE(h2.generation == 2u);
    REQUIRE(reg.ValidateHandle(h2).IsValid());
    REQUIRE(reg.ValidateErasedHandle(reg.AllocErasedHandle(cur)).IsValid());
    reg.BumpGeneration(cur);
    cur = reg.LookupTypeByGuid(g);
    REQUIRE(cur.IsValid());
    const asset::AssetHandle<void> h3 = reg.AllocHandle(cur);
    REQUIRE(h3.generation == 3u);
    REQUIRE(!reg.ValidateHandle(h2).IsValid());
    REQUIRE(reg.ValidateHandle(h3).IsValid());

    // ---- GUID 仍可重载（§2）：重载票据有效且代际同步【D-R1 返修硬化】----
    // CoinTicket 重铸口径：index 位仅承载身份、代际以 Record 原子值单点承载——
    // LookupTypeByGuid 命中即返回有效票据（返修前为失效票据{index, 旧代际}）。
    const asset::RecordRef rel = reg.LookupTypeByGuid(g);
    REQUIRE(rel.IsValid());
    REQUIRE(rel.index == rec.index); // 主索引 index 稳定（身份位承载）
    const u32 curGen = ProbeGeneration(reg, rec.index);
    REQUIRE(curGen == 3u); // 记录当前代际（两次 bump：1→2→3）
    REQUIRE(rel.generation == curGen); // 【D-R1 硬化】重载票据代际 = 记录当前代际
    // 端到端有效性：重载票据可直接驱动翻转（返修前失效票据此处 Conflict）
    REQUIRE(reg.Transition(rel, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            core::kErrorOk);
    // 重复 Load 路径同走重铸：RecordCreate 返回既有 Record → 有效票据
    const asset::RecordRef rel2 = reg.RecordCreate(g, {}, asset::LoadFlags{});
    REQUIRE(rel2.IsValid());
    REQUIRE(rel2.index == rec.index);
    REQUIRE(rel2.generation == curGen); // 【D-R1 硬化】重复 Load 票据代际同步
}

// =============================================================================
// asset_rg.t06 —— 热重载版本单调与代际不变（§8 边界⑤ + 集成③ AS-8 口径）
// SetVersion 单调递增承载 + ReadVersion 读面；version 更新不触代际——句柄仍有效
// （ASSET-R05：热重载不换句柄、只换内容版本）。
// =============================================================================
TEST_CASE("asset_rg.t06 热重载版本单调且代际不变") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);

    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(400), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    const asset::AssetHandle<void> h = reg.AllocHandle(rec);
    REQUIRE(h.IsValid());
    const asset::ErasedLoadHandle eh = reg.AllocErasedHandle(rec);
    REQUIRE(eh.IsValid());

    // ---- 初始版本 0，SetVersion 单调递增承载（写侧 AS-8 纪律，本叶只承载）----
    REQUIRE(reg.ReadVersion(rec) == 0u);
    reg.SetVersion(rec, 1u);
    REQUIRE(reg.ReadVersion(rec) == 1u);
    reg.SetVersion(rec, 7u);
    REQUIRE(reg.ReadVersion(rec) == 7u);

    // ---- version+1 不触代际：双票据仍有效（ASSET-R05）----
    const asset::RecordRef vh = reg.ValidateHandle(h);
    REQUIRE(vh.IsValid());
    REQUIRE(vh.generation == 1u);
    const asset::RecordRef veh = reg.ValidateErasedHandle(eh);
    REQUIRE(veh.IsValid());
    REQUIRE(veh.generation == 1u);
    const asset::AssetHandle<void> hAfter = reg.AllocHandle(rec);
    REQUIRE(hAfter.generation == 1u); // 代际未递增——热重载不换句柄

    // ---- 失效票据读面：0 承载（空值域）----
    REQUIRE(reg.ReadVersion(asset::RecordRef::Null()) == 0u);
}

// =============================================================================
// asset_rg.t07 —— 引用计数守恒与瞬时负值（§8 正常② + 边界①；无池降级路径直测）
// settlement_pool=nullptr 构造（§5 降级口径：逐项净结算路径）——Retain/Release
// 守恒、Release 越零瞬时负值合法、正 delta 批量归正、SubmitRefDeltaBatch 逐项
// 净结算与合并净效应等效。
// =============================================================================
TEST_CASE("asset_rg.t07 引用计数守恒与瞬时负值（无池降级路径）") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16); // settlement_pool = nullptr → 逐项净结算降级路径（§5）

    const asset::Guid g = MakeGuid(500);
    const asset::RecordRef rec = reg.RecordCreate(g, {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    REQUIRE(reg.ReadRefcount(rec) == 0);

    // ---- Retain/Release 守恒（§2.4）----
    reg.RetainInternal(rec);
    reg.RetainInternal(rec);
    reg.RetainInternal(rec);
    REQUIRE(reg.ReadRefcount(rec) == 3);
    reg.ReleaseInternal(rec);
    REQUIRE(reg.ReadRefcount(rec) == 2);
    reg.RetainInternal(rec);
    reg.RetainInternal(rec);
    REQUIRE(reg.ReadRefcount(rec) == 4);
    reg.ReleaseInternal(rec);
    reg.ReleaseInternal(rec);
    reg.ReleaseInternal(rec);
    reg.ReleaseInternal(rec);
    REQUIRE(reg.ReadRefcount(rec) == 0); // 守恒归零

    // ---- 瞬时负 refcount 合法（§5 行：下帧结算后归正）----
    reg.ReleaseInternal(rec);
    reg.ReleaseInternal(rec);
    REQUIRE(reg.ReadRefcount(rec) == -2); // 负值合法语义（不钳制）
    reg.RetainInternal(rec);
    reg.RetainInternal(rec);
    REQUIRE(reg.ReadRefcount(rec) == 0); // 归正

    // ---- 无池批量结算：逐项净结算与合并净效应等效（§5 降级口径）----
    const std::vector<asset::RefDelta> batch{
        asset::RefDelta{g, +5}, asset::RefDelta{g, +3}, asset::RefDelta{g, -1}};
    reg.SubmitRefDeltaBatch(batch);
    REQUIRE(reg.ReadRefcount(rec) == 7); // (5+3-1) 单次净结算

    // ---- 未登记 Guid 丢弃 + Null Guid 拒绝（不静默——日志通道；净效应零影响）----
    const std::vector<asset::RefDelta> junk{
        asset::RefDelta{MakeGuid(998), +7}, asset::RefDelta{asset::Guid::Null(), +3},
        asset::RefDelta{g, -7}};
    reg.SubmitRefDeltaBatch(junk);
    REQUIRE(reg.ReadRefcount(rec) == 0); // 仅已登记项净结算归正，非法输入丢弃

    // ---- 失效票据读面：0 承载 ----
    REQUIRE(reg.ReadRefcount(asset::RecordRef::Null()) == 0);
}

// =============================================================================
// asset_rg.t08 —— RefDelta 结算池合并（§2.5 R-5 方案 A + §8 并发④合并语义本体）
// FrameArena 结算池路径：同帧同资源多 delta 合并单次落地；瞬时负值；未登记/Null
// 输入丢弃（与逐项路径语义一致）；空批直通；池耗尽降级归 SKIP-2（黑盒不可达）。
// =============================================================================
TEST_CASE("asset_rg.t08 RefDelta 结算池合并语义") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena; // R-5 方案 A：结算池（帧界 Reset 回收——测试为非帧语境，bump 单调）
    REQUIRE(arena.Init(1u << 20));
    asset::Registry reg(64, &arena);

    const asset::Guid gA = MakeGuid(600);
    const asset::Guid gB = MakeGuid(601);
    const asset::Guid gC = MakeGuid(602);
    const asset::RecordRef recA = reg.RecordCreate(gA, {}, asset::LoadFlags{});
    const asset::RecordRef recB = reg.RecordCreate(gB, {}, asset::LoadFlags{});
    const asset::RecordRef recC = reg.RecordCreate(gC, {}, asset::LoadFlags{});
    REQUIRE((recA.IsValid() && recB.IsValid() && recC.IsValid())); // 主会话直修：&& 整体括号

    // ---- 同帧同资源合并：A(+2+3)、B(-5-1)、C(+1)；未登记/Null 输入丢弃 ----
    const std::vector<asset::RefDelta> batch{
        asset::RefDelta{gA, +2},  asset::RefDelta{gA, +3},
        asset::RefDelta{gB, -5},  asset::RefDelta{gC, +1},
        asset::RefDelta{MakeGuid(997), +7}, // 未登记 → 丢弃不静默
        asset::RefDelta{asset::Guid::Null(), +3}, // Null Guid → 跳过（空身份非法输入）
        asset::RefDelta{gB, -1}};
    reg.SubmitRefDeltaBatch(batch);
    REQUIRE(reg.ReadRefcount(recA) == 5); // 同资源多 delta 合并净结算
    REQUIRE(reg.ReadRefcount(recB) == -6); // 瞬时负值合法（§2.5）
    REQUIRE(reg.ReadRefcount(recC) == 1);
    REQUIRE(reg.ReadRefcount(reg.LookupTypeByGuid(MakeGuid(997))) == 0); // 未登记零入账

    // ---- 下帧归正：B 正 delta 批量 → 归零（§5 瞬时负值语义闭环）----
    const std::vector<asset::RefDelta> fixup{asset::RefDelta{gB, +6}};
    reg.SubmitRefDeltaBatch(fixup);
    REQUIRE(reg.ReadRefcount(recB) == 0);

    // ---- 空批直通（零副作用）----
    const std::vector<asset::RefDelta> empty{};
    reg.SubmitRefDeltaBatch(empty);
    REQUIRE(reg.ReadRefcount(recA) == 5);
    REQUIRE(reg.ReadRefcount(recB) == 0);
    REQUIRE(reg.ReadRefcount(recC) == 1);

    // ---- 全非法输入批（净效应零）----
    const std::vector<asset::RefDelta> allJunk{
        asset::RefDelta{asset::Guid::Null(), +1},
        asset::RefDelta{MakeGuid(996), +2}};
    reg.SubmitRefDeltaBatch(allJunk);
    REQUIRE(reg.ReadRefcount(recA) == 5);
    REQUIRE(reg.ReadRefcount(recB) == 0);
    REQUIRE(reg.ReadRefcount(recC) == 1);
}

// =============================================================================
// asset_rg.t09 —— 读侧访问器语义 + 每帧路径零分配探针（§8 性能② + R-S5 锚定）
// ViewDeps/ViewCpuBlob/ViewGpuHandles/ReadVersion/ReadLastUseFrame/IsPinned 当次
// 解析语义（R-S5 直修缝：span 当次调用、禁缓存内部指针——行为级锚定：写面覆盖后
// 再取视图取到新内容）；稳态读路径 + 结算路径 MemQueryStats（Asset/PerFrame 双
// Tag）delta==0（MEM-R05 黑盒分配记账面）。
// =============================================================================
TEST_CASE("asset_rg.t09 读侧访问器语义与稳态零分配探针") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(8u << 20)); // 结算池容量余量 > 全用例 bump 总量（防溢出链干扰探针）
    asset::Registry reg(64, &arena);

    const asset::Guid g = MakeGuid(700);
    const asset::RecordRef rec = reg.RecordCreate(g, {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());

    // ---- 装配面（写侧各叶口径）：一次型写面全部就位 ----
    const core::Result<asset::ResourceTypeId> ty = reg.RegisterTypeStorage(MakeDesc("T9", 1.0f, false));
    REQUIRE(ty.IsOk());
    reg.SetType(rec, ty.value); // Record.type 写面（无公共读访问器——登记-2）
    core::OwnedBuffer blob;
    blob.data = static_cast<u8*>(core::MemAlloc(32, 16, core::MemTag::Asset));
    REQUIRE(blob.data != nullptr);
    blob.size = 32;
    blob.tag = core::MemTag::Asset;
    for (int b = 0; b < 32; ++b) {
        blob.data[b] = static_cast<u8>(0x70 + b);
    }
    reg.SetCpuBlob(rec, std::move(blob)); // 一次性所有权移交（platform.hpp 契约）
    const std::vector<u64> handles{7u, 8u, 9u};
    reg.WriteGpuHandles(rec, handles); // 写侧 AS-5：句柄值集覆盖写
    reg.SetVersion(rec, 3u);
    reg.SetLastUseFrame(rec, 42u);
    reg.SetPinned(rec, true);
    const asset::AssetHandle<void> h = reg.AllocHandle(rec);
    REQUIRE(h.IsValid());
    const asset::ErasedLoadHandle eh = reg.AllocErasedHandle(rec);
    REQUIRE(eh.IsValid());
    const std::vector<asset::RefDelta> warm{asset::RefDelta{g, +2}};
    reg.SubmitRefDeltaBatch(warm);
    REQUIRE(reg.ReadRefcount(rec) == 2);

    // ---- 分配探针基线（装配面分配完毕后采样）----
    const core::MemStats assetBase = core::MemQueryStats(core::MemTag::Asset);
    const core::MemStats pfBase = core::MemQueryStats(core::MemTag::PerFrame);

    // ---- 稳态读路径 + 零净结算批量 ×500（每帧路径——MEM-R05 零堆分配）----
    const std::vector<asset::RefDelta> zeroNet{asset::RefDelta{g, +1}, asset::RefDelta{g, -1}};
    for (int round = 0; round < 500; ++round) {
        REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
        const asset::FailureInfo f = reg.ReadFailure(rec);
        REQUIRE(f.message.IsEmpty());
        REQUIRE(reg.ReadRefcount(rec) == 2);
        const asset::RecordRef vh = reg.ValidateHandle(h);
        REQUIRE(vh.IsValid());
        REQUIRE(vh.generation == 1u);
        REQUIRE(reg.ValidateErasedHandle(eh).IsValid());
        const std::span<const asset::Guid> deps = reg.ViewDeps(rec); // R-S5 读侧：当次解析
        REQUIRE(deps.size() == 0u);
        const std::span<const u8> blobView = reg.ViewCpuBlob(rec);
        REQUIRE(blobView.size() == 32u);
        REQUIRE(blobView[0] == 0x70);
        REQUIRE(blobView[31] == 0x70 + 31);
        const std::span<const u64> gpu = reg.ViewGpuHandles(rec);
        REQUIRE(gpu.size() == 3u);
        REQUIRE(((gpu[0] == 7u) && (gpu[1] == 8u) && (gpu[2] == 9u))); // 同上（整体括号）
        REQUIRE(reg.ReadVersion(rec) == 3u);
        REQUIRE(reg.ReadLastUseFrame(rec) == 42u);
        REQUIRE(reg.IsPinned(rec));
        reg.SubmitRefDeltaBatch(zeroNet); // 同帧合并净 0——稳态结算路径零分配
    }
    REQUIRE(reg.ReadRefcount(rec) == 2); // 零净结算批不漂移

    // ---- 探针对账：Asset + PerFrame 双 Tag liveCount/liveBytes delta==0 ----
    const core::MemStats assetAfter = core::MemQueryStats(core::MemTag::Asset);
    const core::MemStats pfAfter = core::MemQueryStats(core::MemTag::PerFrame);
    REQUIRE(assetAfter.liveCount == assetBase.liveCount);
    REQUIRE(assetAfter.liveBytes == assetBase.liveBytes);
    REQUIRE(pfAfter.liveCount == pfBase.liveCount);
    REQUIRE(pfAfter.liveBytes == pfBase.liveBytes);

    // ---- R-S5 写面覆盖后再取视图：当次调用语义（禁缓存内部指针的行为级锚）----
    const std::vector<u64> overwritten{42u};
    reg.WriteGpuHandles(rec, overwritten);
    const std::span<const u64> gpuNew = reg.ViewGpuHandles(rec);
    REQUIRE(gpuNew.size() == 1u);
    REQUIRE(gpuNew[0] == 42u);
    reg.FreeCpuBlob(rec); // 驱逐序释放（幂等——OwnedBuffer 契约）
    reg.FreeCpuBlob(rec);
    REQUIRE(reg.ViewCpuBlob(rec).size() == 0u); // 释放后空视图（禁悬挂）
}

// =============================================================================
// asset_rg.t10 —— 类型注册表存储校验链（§8 正常④ + 边界②③ + 异常③ + R-S4 终验）
// 落库 + Hook 指针读回一致；重名/空名/超长/容量耗尽/share 越界/合计越顶具名失败；
// 0.0 份额 T-1 正例（Scene S-6 形态）；0.999 终验拒绝 / 1.001 注册即时拒绝 /
// 容差内 1.00001 通过；无效 type 读面（nullptr/0.0f）。
// =============================================================================
TEST_CASE("asset_rg.t10 类型注册校验链与 0.0 份额 T-1 正例") {
    REQUIRE(EnsureHeapReady());

    // ---- 正常落库 + Hook 指针读回一致（§8 正常④）----
    {
        asset::Registry reg(16);
        const asset::ResourceTypeDesc desc = MakeDesc("GpuTex", 1.0f, false);
        const core::Result<asset::ResourceTypeId> r = reg.RegisterTypeStorage(desc);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1u); // 存储位从 1 起（0 = kResourceTypeInvalid）
        const asset::ResourceTypeDesc* back = reg.LookupTypeDesc(r.value);
        REQUIRE(back != nullptr);
        REQUIRE(back->name == std::string_view("GpuTex")); // name 稳定池副本（当次调用语义）
        REQUIRE(back->memoryBudgetShare == 1.0f);
        REQUIRE(back->loader == &TestLoaderHook); // Hook 指针逐位读回（仅存不调，§1.4）
        REQUIRE(back->gpuAssembler == &TestGpuAssemblerHook);
        REQUIRE(back->evictor == &TestEvictorHook);
        REQUIRE(reg.LookupTypeShare(r.value) == 1.0f);
        REQUIRE(reg.ValidateBudgetTotal()); // 合计 1.0 终验通过（§4 Init 编排位）
        // 无效 type 读面（kResourceTypeInvalid / 越界）
        REQUIRE(reg.LookupTypeDesc(asset::kResourceTypeInvalid) == nullptr);
        REQUIRE(reg.LookupTypeDesc(2u) == nullptr);
        REQUIRE(reg.LookupTypeShare(asset::kResourceTypeInvalid) == 0.0f);
        REQUIRE(reg.LookupTypeShare(2u) == 0.0f);
    }

    // ---- 异常③重名 + 名字非法/超长（具名失败链）----
    {
        asset::Registry reg(16);
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("Mat", 0.5f, true)).IsOk());
        const core::Result<asset::ResourceTypeId> dup =
            reg.RegisterTypeStorage(MakeDesc("Mat", 0.5f, true));
        REQUIRE(dup.IsErr());
        REQUIRE(dup.error == asset::kErrorAssetTypeDuplicateName);
        const core::Result<asset::ResourceTypeId> empty = reg.RegisterTypeStorage(MakeDesc("", 0.0f, true));
        REQUIRE(empty.IsErr());
        REQUIRE(empty.error == asset::kErrorAssetTypeInvalidParam);
        const std::string longName(64, 'x'); // kMaxTypeNameBytes=64 含 NUL 槽 → 64 拒
        const core::Result<asset::ResourceTypeId> over = reg.RegisterTypeStorage(MakeDesc(longName, 0.0f, true));
        REQUIRE(over.IsErr());
        REQUIRE(over.error == asset::kErrorAssetTypeInvalidParam);
        const std::string maxName(63, 'x'); // 63 字节恰为容许上界
        const core::Result<asset::ResourceTypeId> maxOk = reg.RegisterTypeStorage(MakeDesc(maxName, 0.0f, true));
        REQUIRE(maxOk.IsOk());
    }

    // ---- share 越界拒绝（[0,1] 外）----
    {
        asset::Registry reg(16);
        const core::Result<asset::ResourceTypeId> neg = reg.RegisterTypeStorage(MakeDesc("Neg", -0.25f, true));
        REQUIRE(neg.IsErr());
        REQUIRE(neg.error == asset::kErrorAssetTypeBudgetInvalid);
        const core::Result<asset::ResourceTypeId> over = reg.RegisterTypeStorage(MakeDesc("Over", 1.5f, true));
        REQUIRE(over.IsErr());
        REQUIRE(over.error == asset::kErrorAssetTypeBudgetInvalid);
        REQUIRE(!reg.ValidateBudgetTotal()); // 拒绝路径零入账 → 合计仍 0
        REQUIRE(reg.LookupTypeDesc(1u) == nullptr); // 拒绝项零残留
    }

    // ---- 边界③：合计 0.999（终验拒绝）/ 1.001（注册即时拒绝）/ 容差内通过 ----
    {
        asset::Registry reg(16);
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("A", 0.5f, true)).IsOk());
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("B", 0.499f, true)).IsOk());
        REQUIRE(!reg.ValidateBudgetTotal()); // 0.999 < 1.0-1e-4 → 终验拒绝（R-S4 编排位）
        const core::Result<asset::ResourceTypeId> over =
            reg.RegisterTypeStorage(MakeDesc("C", 0.002f, true)); // 0.999+0.002=1.001 > 1.0+1e-4
        REQUIRE(over.IsErr());
        REQUIRE(over.error == asset::kErrorAssetTypeBudgetInvalid); // 合计越顶即时拒绝
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("D", 0.0005f, true)).IsOk()); // 拒绝后合计未污染
        REQUIRE(!reg.ValidateBudgetTotal()); // 0.9995 仍不足
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("E", 0.0005f, true)).IsOk()); // 补足 1.0
        REQUIRE(reg.ValidateBudgetTotal());
    }
    {
        asset::Registry reg(16);
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("A", 0.5f, true)).IsOk());
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("B", 0.5f, true)).IsOk());
        REQUIRE(reg.ValidateBudgetTotal()); // 恰 1.0
        // 容差内（1e-4）：1.00001 通过
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("C", 0.00001f, true)).IsOk());
        REQUIRE(reg.ValidateBudgetTotal());
    }

    // ---- 边界② T-1 正例：0.0 份额分量合法（Scene S-6 形态：gpuAssembler=空）----
    {
        asset::Registry reg(16);
        const asset::ResourceTypeDesc s6 = MakeDesc("Level", 0.0f, true); // CPU-only 直通形态
        const core::Result<asset::ResourceTypeId> r0 = reg.RegisterTypeStorage(s6);
        REQUIRE(r0.IsOk()); // ★ 0.0 合法（详设 §5 结论：零新增机制可表达）
        REQUIRE(reg.LookupTypeShare(r0.value) == 0.0f); // AS-4 按 share>0 过滤 → 不入 GPU 分列
        const asset::ResourceTypeDesc* back0 = reg.LookupTypeDesc(r0.value);
        REQUIRE(back0 != nullptr);
        REQUIRE(back0->gpuAssembler == nullptr); // 空 gpuAssembler = 装配直通表达位
        REQUIRE(reg.LookupTypeDesc(asset::kResourceTypeInvalid) == nullptr);
        // 仅 0.0 分量 → 合计 0.0 ≠ 1.0 → 终验拒绝（启动失败语义承载）
        REQUIRE(!reg.ValidateBudgetTotal());
        // 0.0 + 1.0 组合 → 合计恰 1.0 → 终验通过（0.0 分量不破坏合计校验）
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("GpuOnly", 1.0f, false)).IsOk());
        REQUIRE(reg.ValidateBudgetTotal());
    }

    // ---- 类型表容量耗尽（64 上限）+ 合计恰 1.0（64 × 1/64 精确二进制和）----
    {
        asset::Registry reg(256);
        for (u32 i = 0; i < 64; ++i) {
            const std::string name = "T" + std::to_string(i);
            const core::Result<asset::ResourceTypeId> r =
                reg.RegisterTypeStorage(MakeDesc(name, 0.015625f, true)); // 1/64（2^-6 精确）
            REQUIRE(r.IsOk());
            REQUIRE(r.value == i + 1u); // 存储位顺序从 1 起
        }
        REQUIRE(reg.ValidateBudgetTotal()); // 64 × 0.015625 = 1.0（f32 精确）
        const core::Result<asset::ResourceTypeId> exhausted =
            reg.RegisterTypeStorage(MakeDesc("T64", 0.0f, true));
        REQUIRE(exhausted.IsErr());
        REQUIRE(exhausted.error == asset::kErrorAssetTypeInvalidParam); // 容量耗尽具名失败
    }
}

// =============================================================================
// asset_rg.t11 —— Record 池段扩容 O(1) 摊还 + 满载 1 万条回归（§8 性能① + §5 增长面）
// 跨段扩容（kRecordsPerSegment=256 边界 + 懒扩容）全记录可寻址；满载 1 万条
// LookupTypeByGuid/ValidateHandle 聚合时序回归（设计预算 p99<1µs——测试阈值 10×
// 宽松防 CI 抖动，精确预算归 M1 回归基准集）；万条 RefDelta 批量结算（设计预算
// <100µs——阈值 50× 宽松同口径）。
// =============================================================================
TEST_CASE("asset_rg.t11 池段扩容与满载 1 万条 O(1) 摊还回归") {
    REQUIRE(EnsureHeapReady());

    // ---- 跨段扩容：max_records=256（1 段预分配）+ 300 条（懒扩容第 2 段）----
    {
        asset::Registry reg(256);
        std::vector<asset::RecordRef> refs;
        for (u32 i = 0; i < 300; ++i) {
            const asset::RecordRef rec = reg.RecordCreate(MakeGuid(1000 + i), {}, asset::LoadFlags{});
            REQUIRE(rec.IsValid()); // 跨段索引（256 边界两侧）全部 O(1) 摊还入账
            refs.push_back(rec);
        }
        REQUIRE(refs[0].index == 0u);
        REQUIRE(refs[255].index == 255u); // 第 1 段末
        REQUIRE(refs[256].index == 256u); // 第 2 段首（懒扩容承接）
        for (u32 i = 0; i < 300; ++i) {
            const asset::RecordRef found = reg.LookupTypeByGuid(MakeGuid(1000 + i));
            REQUIRE(found.IsValid());
            REQUIRE(found.index == refs[i].index);
        }
        REQUIRE(reg.LookupTypeByGuid(MakeGuid(2000)).IsValid() == false); // 未登记零误配
    }

    // ---- 满载 1 万条回归（§6 压测指标数据面）----
    core::FrameArena arena;
    REQUIRE(arena.Init(4u << 20)); // 万条批量结算表 bump 容量余量
    asset::Registry reg(12000, &arena);
    constexpr u32 kLoad = 10000;
    std::vector<asset::Guid> guids;
    std::vector<asset::RecordRef> refs;
    guids.reserve(kLoad);
    refs.reserve(kLoad);
    for (u32 i = 0; i < kLoad; ++i) {
        const asset::Guid g = MakeGuid(2000 + i);
        const asset::RecordRef rec = reg.RecordCreate(g, {}, asset::LoadFlags{});
        REQUIRE(rec.IsValid());
        guids.push_back(g);
        refs.push_back(rec);
    }
    std::vector<asset::AssetHandle<void>> handles;
    handles.reserve(kLoad);
    for (u32 i = 0; i < kLoad; ++i) {
        const asset::AssetHandle<void> h = reg.AllocHandle(refs[i]);
        REQUIRE(h.IsValid());
        handles.push_back(h);
    }

    bool lookupBad = false;
    const auto t0 = SteadyClock::now();
    for (u32 i = 0; i < kLoad; ++i) {
        const asset::RecordRef found = reg.LookupTypeByGuid(guids[i]);
        if (!found.IsValid() || found.index != refs[i].index) {
            lookupBad = true;
            break;
        }
    }
    const u64 lookupUs = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::microseconds>(SteadyClock::now() - t0).count());
    REQUIRE(!lookupBad);
    REQUIRE(lookupUs < 100000); // 设计预算 10ms 聚合（p99<1µs × 1 万）——10× 宽松

    bool validateBad = false;
    const auto t1 = SteadyClock::now();
    for (u32 i = 0; i < kLoad; ++i) {
        const asset::RecordRef rr = reg.ValidateHandle(handles[i]);
        if (!rr.IsValid() || rr.index != refs[i].index) {
            validateBad = true;
            break;
        }
    }
    const u64 validateUs = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::microseconds>(SteadyClock::now() - t1).count());
    REQUIRE(!validateBad);
    REQUIRE(validateUs < 100000); // 同上口径

    // ---- 万条 RefDelta 批量结算（O(批量) + 合并语义）----
    std::vector<asset::RefDelta> deltas;
    deltas.reserve(kLoad);
    for (u32 i = 0; i < kLoad; ++i) {
        deltas.push_back(asset::RefDelta{guids[i], +1});
    }
    const auto t2 = SteadyClock::now();
    reg.SubmitRefDeltaBatch(deltas);
    const u64 settleUs = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::microseconds>(SteadyClock::now() - t2).count());
    REQUIRE(settleUs < 5000); // 设计预算 <100µs——50× 宽松防 CI 抖动（M1 承接精确预算）
    for (u32 i = 0; i < kLoad; ++i) {
        REQUIRE(reg.ReadRefcount(refs[i]) == 1); // 批量结算逐项落地正确
    }
}

// =============================================================================
// asset_rg.t12 —— Shutdown 编排与幂等（§4 销毁时序 + §3 关停口径 + 析构零残留）
// Shutdown 清空记录池与主索引（CPU 残余释放）→ 票据/回寻/读面全空值域承载；
// 重复 Shutdown 幂等；析构后 Asset Tag 分配零残留（MemQueryStats 记账面）。
// =============================================================================
TEST_CASE("asset_rg.t12 Shutdown 编排幂等与析构零残留") {
    REQUIRE(EnsureHeapReady());
    const core::MemStats base = core::MemQueryStats(core::MemTag::Asset);

    {
        core::FrameArena arena;
        REQUIRE(arena.Init(64u << 10));
        asset::Registry reg(16, &arena);

        const asset::Guid g = MakeGuid(800);
        const asset::RecordRef rec = reg.RecordCreate(g, {}, asset::LoadFlags{});
        REQUIRE(rec.IsValid());
        core::OwnedBuffer blob;
        blob.data = static_cast<u8*>(core::MemAlloc(16, 16, core::MemTag::Asset));
        REQUIRE(blob.data != nullptr);
        blob.size = 16;
        blob.tag = core::MemTag::Asset;
        reg.SetCpuBlob(rec, std::move(blob));
        const asset::AssetHandle<void> h = reg.AllocHandle(rec);
        REQUIRE(h.IsValid());
        REQUIRE(reg.RegisterTypeStorage(MakeDesc("T12", 1.0f, true)).IsOk());

        // ---- Shutdown：清空记录池与主索引（CPU 残余释放——cpuBlob 随记录析构归还）----
        reg.Shutdown();
        REQUIRE(!reg.LookupTypeByGuid(g).IsValid()); // 主索引清空
        REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded); // 票据失效空值域承载
        REQUIRE(!reg.ValidateHandle(h).IsValid()); // 句柄票据失效（record_count_=0）
        REQUIRE(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
                asset::kErrorAssetStateConflict); // CAS 面失效票据 Conflict
        REQUIRE(reg.ReadRefcount(rec) == 0);
        REQUIRE(reg.ViewCpuBlob(rec).size() == 0u); // CPU 残余已释放

        // ---- 幂等（§4 销毁编排口径）----
        reg.Shutdown();
        reg.Shutdown();
        REQUIRE(!reg.LookupTypeByGuid(g).IsValid());
    }

    // ---- 析构零残留（Asset Tag 记账面回归 0 增量——段池/主索引/deps/blob 全归还）----
    const core::MemStats after = core::MemQueryStats(core::MemTag::Asset);
    REQUIRE(after.liveCount == base.liveCount);
    REQUIRE(after.liveBytes == base.liveBytes);
}

// =============================================================================
// asset_rg.t13 —— 并发①②：发布契约配对 + ReadLoadState 与 [Game] 翻转并发
// （§8 并发①②）。线程纪律：主线程 = 唯一 [Game] 写者（THR-R03：翻转/发布
// [Game]，读面 [Any] 无锁）；worker 仅触 [Any] 读面，Catch2 断言非线程安全 →
// worker 只记 atomic 标志，join 后断言；时间纪律：steady_clock 截止（5s）。
// 发布配对一致性（THR-R03 可见性）：state==Failed（acquire）→ failure 写可见
// （release 先行）；state!=Failed → ReadFailure 空。
// =============================================================================
TEST_CASE("asset_rg.t13 发布契约与状态翻转并发一致性") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);

    constexpr int kRecords = 4;
    std::vector<asset::RecordRef> recs;
    recs.reserve(kRecords);
    for (int i = 0; i < kRecords; ++i) {
        const asset::RecordRef rec = reg.RecordCreate(MakeGuid(900 + static_cast<u64>(i)), {},
                                                      asset::LoadFlags{});
        REQUIRE(rec.IsValid());
        recs.push_back(rec);
    }

    // 发布契约：每记录恰一次 PublishFailure（此后不可变——后续 Failed 窗口复用首发）
    asset::FailureInfo infos[kRecords];
    for (int i = 0; i < kRecords; ++i) {
        infos[i] = MakeFailureInfo(static_cast<core::ErrorCode>(100 + i),
                                   "failure of rec " + std::to_string(i));
    }

    std::atomic<bool> stop{false};
    std::atomic<bool> bad{false};
    std::atomic<u64> readIters{0};

    auto reader = [&](int id) {
        (void)id;
        const auto deadline = SteadyClock::now() + kWorkerDeadline;
        u64 localMaxGen = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            if (DeadlineHit(deadline)) {
                break; // 截止时间退出（无无限等待）
            }
            for (int i = 0; i < kRecords; ++i) {
                const asset::RecordRef rec = recs[static_cast<std::size_t>(i)];
                const asset::LoadState s = reg.ReadLoadState(rec); // [Any] 原子读
                const u8 sRaw = static_cast<u8>(s);
                if (sRaw > 4) {
                    bad.store(true, std::memory_order_relaxed); // 值域外（撕裂/脏读）
                    return;
                }
                const asset::FailureInfo f = reg.ReadFailure(rec);
                // 主会话直修（gate）：并发翻转下状态采样与 f 采样存在读序窗口——
                // s=Failed 采样后写者可立即回翻 Unloaded（f 复读为空），反向亦然；
                // 唯一无歧义不变量 = 「f 非空必等于首发信息」（f 非空 ⇒ ReadFailure
                // 态自检通过 = 采样点处于 Failed 窗口 ⇒ 发布可见性 + 发布后不可变
                // §4 同时得证）；空 f 与任意态组合均为合法读序（态-内容配对的
                // 单线程验证归 t04，违例路径归 trap TU）。
                if (!f.message.IsEmpty() &&
                    (f.code != infos[i].code ||
                     f.message.View() != infos[i].message.View())) {
                    bad.store(true, std::memory_order_relaxed); // 内容 ≠ 首发信息 → 违约
                    return;
                }
                const asset::RecordRef probe = reg.ValidateHandle(asset::AssetHandle<void>{
                    rec.index, static_cast<u32>(localMaxGen + 1)});
                if (probe.IsValid()) {
                    localMaxGen = probe.generation; // 代际单调观测
                }
            }
            readIters.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::vector<std::thread> readers;
    for (int w = 0; w < 2; ++w) {
        readers.emplace_back(reader, w);
    }

    // ---- [Game] 唯一写者：翻转循环（Unloaded→Loading→Failed→Unloaded）----
    // 注：写者循环内零 REQUIRE（异常路径下读者线程须先 join——失败标志统一断言）
    bool writerBad = false;
    auto writerCheck = [&writerBad](core::ErrorCode e, core::ErrorCode expect) {
        if (e != expect) {
            writerBad = true;
        }
    };
    constexpr int kRounds = 200;
    for (int round = 0; round < kRounds && !writerBad; ++round) {
        for (int i = 0; i < kRecords && !writerBad; ++i) {
            const asset::RecordRef rec = recs[static_cast<std::size_t>(i)];
            writerCheck(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading),
                        core::kErrorOk);
            if (!writerBad && round == 0) {
                reg.PublishFailure(rec, infos[i]); // 每记录恰一次首发（不可变契约）
            }
            if (!writerBad) {
                writerCheck(
                    reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Failed),
                    core::kErrorOk);
            }
            if (!writerBad) {
                std::this_thread::sleep_for(std::chrono::microseconds(50)); // Failed 窗口（读者观测窗）
                writerCheck(
                    reg.Transition(rec, asset::LoadState::Failed, asset::LoadState::Unloaded),
                    core::kErrorOk);
            }
        }
        if (bad.load(std::memory_order_relaxed)) {
            break;
        }
    }

    stop.store(true, std::memory_order_relaxed);
    for (std::thread& t : readers) {
        t.join(); // worker 受自身 5s 截止约束，join 有界
    }

    REQUIRE(!writerBad); // [Game] 写者翻转链路零违约（join 后统一断言）
    REQUIRE(!bad.load());
    REQUIRE(readIters.load() > 0);
    // 终态一致性：全部回归 Unloaded、首发原因链仍可查（Failed 复用首发信息）
    for (int i = 0; i < kRecords; ++i) {
        const asset::RecordRef rec = recs[static_cast<std::size_t>(i)];
        REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
    }
}

// =============================================================================
// asset_rg.t14 —— 并发③：双票据同表并发校验（§8 并发③）
// 写者（[Game] 主线程）BumpGeneration 循环 + 代际镜像原子 + 最新票据原子发布；
// 读者（[Any]）ValidateErasedHandle/ValidateHandle 并发校验——断言面：有效结果
// 必然代际匹配票据本体且 ≥ 镜像快照（写序不变量）、观测代际单调不回退。
// =============================================================================
TEST_CASE("asset_rg.t14 双票据同表并发校验") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);

    const asset::Guid g950 = MakeGuid(950);
    const asset::RecordRef rec = reg.RecordCreate(g950, {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    const asset::ErasedLoadHandle e0 = reg.AllocErasedHandle(rec); // 代际 1 旧票据
    REQUIRE(e0.IsValid());
    const asset::AssetHandle<void> h0 = reg.AllocHandle(rec);
    REQUIRE(h0.IsValid());

    std::atomic<u32> genMirror{1u};                       // 写者 bump 后回写（写序不变量载体）
    std::atomic<asset::ErasedLoadHandle> latest{e0};      // 最新代际票据发布
    std::atomic<bool> bad{false};
    std::atomic<u64> checkIters{0};

    auto validator = [&]() {
        const auto deadline = SteadyClock::now() + kWorkerDeadline;
        u32 maxSeenGen = 0;
        while (!bad.load(std::memory_order_relaxed)) {
            if (DeadlineHit(deadline)) {
                break;
            }
            const u32 m = genMirror.load(std::memory_order_relaxed);
            const asset::ErasedLoadHandle eh = latest.load(std::memory_order_relaxed);
            const asset::RecordRef rr = reg.ValidateErasedHandle(eh);
            if (rr.IsValid()) {
                // 有效 ⇒ 票据代际 == 校验时当前代际 ≥ 镜像快照（写序不变量）
                if (rr.generation != eh.generation || rr.index != eh.index ||
                    rr.generation < m) {
                    bad.store(true, std::memory_order_relaxed);
                    return;
                }
                if (rr.generation < maxSeenGen) {
                    bad.store(true, std::memory_order_relaxed); // 代际单调不回退
                    return;
                }
                maxSeenGen = rr.generation;
            }
            // 旧票据（代际 1）：Null 或代际 1 票据（bump 后恒 Null——正确失效）
            const asset::RecordRef old = reg.ValidateErasedHandle(e0);
            if (old.IsValid() && (old.generation != 1u || old.index != rec.index)) {
                bad.store(true, std::memory_order_relaxed);
                return;
            }
            // AssetHandle 形态同表校验
            const asset::RecordRef vh = reg.ValidateHandle(h0);
            if (vh.IsValid() && vh.generation != 1u) {
                bad.store(true, std::memory_order_relaxed);
                return;
            }
            checkIters.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::vector<std::thread> validators;
    for (int w = 0; w < 2; ++w) {
        validators.emplace_back(validator);
    }

    // ---- [Game] 写者：连续 bump + 镜像/最新票据发布 ----
    // 主会话直修（gate）：BumpGeneration 后旧票据失效（§2 契约面，AllocErasedHandle
    // 对失效票据 DEBUG KASSERT）——写者每轮经 GUID 重铸通道重取（LookupTypeByGuid
    // → CoinTicket，D-R1 口径）再签发最新票据。
    constexpr int kBumps = 500;
    asset::RecordRef cur = rec;
    for (int i = 0; i < kBumps; ++i) {
        reg.BumpGeneration(cur);
        genMirror.store(genMirror.load(std::memory_order_relaxed) + 1u,
                        std::memory_order_relaxed);
        cur = reg.LookupTypeByGuid(g950);
        latest.store(reg.AllocErasedHandle(cur), std::memory_order_relaxed);
        if (bad.load(std::memory_order_relaxed)) {
            break;
        }
    }

    for (std::thread& t : validators) {
        t.join();
    }

    REQUIRE(!bad.load());
    REQUIRE(checkIters.load() > 0);
    // 终态：最新票据有效（代际 = 1 + kBumps）；全部旧票据失效
    const asset::RecordRef finalRr = reg.ValidateErasedHandle(latest.load());
    REQUIRE(finalRr.IsValid());
    REQUIRE(finalRr.generation == static_cast<u32>(1 + kBumps));
    REQUIRE(!reg.ValidateErasedHandle(e0).IsValid());
    REQUIRE(!reg.ValidateHandle(h0).IsValid());
}

// =============================================================================
// asset_rg.t15 —— 并发④：RefDelta 批量结算与 [Any] 读面并发（§8 并发④）
// 线程契约：SubmitRefDeltaBatch 为 [Game] 单写者（THR-R03 + FrameArena 单线程
// 约束——并发提交同一注册表属违约面，非本用例口径）；读者 [Any] ReadRefcount/
// ReadLoadState 并发观测（原子读无撕裂）；终值对账 = 批量净结算守恒。
// =============================================================================
TEST_CASE("asset_rg.t15 RefDelta 结算与 Any 读面并发") {
    REQUIRE(EnsureHeapReady());
    core::FrameArena arena;
    REQUIRE(arena.Init(1u << 20));
    asset::Registry reg(64, &arena);

    constexpr int kRecords = 4;
    std::vector<asset::Guid> guids;
    std::vector<asset::RecordRef> recs;
    for (int i = 0; i < kRecords; ++i) {
        const asset::Guid g = MakeGuid(970 + static_cast<u64>(i));
        const asset::RecordRef rec = reg.RecordCreate(g, {}, asset::LoadFlags{});
        REQUIRE(rec.IsValid());
        guids.push_back(g);
        recs.push_back(rec);
    }
    // 每轮净额（同批同资源合并语义）：A:0 / B:+2 / C:+3 / D:+1
    std::vector<asset::RefDelta> round;
    round.reserve(6);
    round.push_back(asset::RefDelta{guids[0], +1});
    round.push_back(asset::RefDelta{guids[1], +2});
    round.push_back(asset::RefDelta{guids[0], -1});
    round.push_back(asset::RefDelta{guids[2], +3});
    round.push_back(asset::RefDelta{guids[3], +1});
    round.push_back(asset::RefDelta{guids[0], 0});

    std::atomic<bool> bad{false};
    std::atomic<u64> readIters{0};

    auto reader = [&]() {
        const auto deadline = SteadyClock::now() + kWorkerDeadline;
        while (!bad.load(std::memory_order_relaxed)) {
            if (DeadlineHit(deadline)) {
                break;
            }
            for (int i = 0; i < kRecords; ++i) {
                const asset::RecordRef rec = recs[static_cast<std::size_t>(i)];
                const std::int32_t rc = reg.ReadRefcount(rec); // [Any] 原子读（无撕裂承载）
                if (rc < -1000000 || rc > 1000000) {
                    bad.store(true, std::memory_order_relaxed); // 越合理值域（脏读面）
                    return;
                }
                if (reg.ReadLoadState(rec) != asset::LoadState::Unloaded) {
                    bad.store(true, std::memory_order_relaxed); // 本用例零状态翻转
                    return;
                }
            }
            readIters.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::vector<std::thread> readers;
    for (int w = 0; w < 2; ++w) {
        readers.emplace_back(reader);
    }

    // ---- [Game] 单写者：批量结算循环 ----
    constexpr int kRounds = 500;
    for (int i = 0; i < kRounds; ++i) {
        reg.SubmitRefDeltaBatch(round);
    }

    for (std::thread& t : readers) {
        t.join();
    }

    REQUIRE(!bad.load());
    REQUIRE(readIters.load() > 0);
    // 终值对账：合并净结算守恒（同批同资源合并 → 每轮净额 × 轮数）
    REQUIRE(reg.ReadRefcount(recs[0]) == 0); // (+1-1+0) 合并净 0
    REQUIRE(reg.ReadRefcount(recs[1]) == kRounds * 2);
    REQUIRE(reg.ReadRefcount(recs[2]) == kRounds * 3);
    REQUIRE(reg.ReadRefcount(recs[3]) == kRounds * 1);
}

// =============================================================================
// asset_rg.t16 —— 集成①②⑤：驱逐时序全链 + 中断重入仲裁 + Pinned 数据面
// （§8 集成①② + 异常④⑤）。AS-3 中断重入：Ready→Evicting 后 Evicting→Loading
// 重入 CAS 通过 → 二次 Evicting 收口 Conflict → Loading→Ready 恢复；AS-4 驱逐序：
// Ready→Evicting → FreeCpuBlob → BumpGeneration（双票据失效）→ Evicting→Unloaded
// 留存元数据（version/refcount/lastUseFrame/pinned 不清）；AS-11 Pinned 数据面。
// =============================================================================
TEST_CASE("asset_rg.t16 驱逐时序全链与中断重入仲裁") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);

    const asset::Guid g = MakeGuid(990);
    const asset::RecordRef rec = reg.RecordCreate(g, {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());

    // ---- 装配面就位（AS-3 解码块移交 / AS-5 句柄写 / AS-8 版本 / AS-4 LRU 键）----
    core::OwnedBuffer blob;
    blob.data = static_cast<u8*>(core::MemAlloc(8, 16, core::MemTag::Asset));
    REQUIRE(blob.data != nullptr);
    blob.size = 8;
    blob.tag = core::MemTag::Asset;
    reg.SetCpuBlob(rec, std::move(blob));
    reg.WriteGpuHandles(rec, std::vector<u64>{11u, 22u});
    reg.SetVersion(rec, 5u);
    reg.SetLastUseFrame(rec, 100u);
    reg.SetPinned(rec, true); // AS-11 数据面（Pinned 解除拒绝判定执行面归 AS-11——SKIP-4）
    REQUIRE(reg.IsPinned(rec));
    reg.RetainInternal(rec);
    reg.RetainInternal(rec);
    const asset::AssetHandle<void> h = reg.AllocHandle(rec);
    const asset::ErasedLoadHandle eh = reg.AllocErasedHandle(rec);
    REQUIRE((h.IsValid() && eh.IsValid())); // 主会话直修：Catch && 守卫整体括号

    // ---- AS-3 中断重入仲裁（§5 行 1：Evicting→Load 中断重入路径）----
    REQUIRE(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            core::kErrorOk);
    REQUIRE(reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Ready) ==
            core::kErrorOk);
    REQUIRE(reg.Transition(rec, asset::LoadState::Ready, asset::LoadState::Evicting) ==
            core::kErrorOk);
    REQUIRE(reg.Transition(rec, asset::LoadState::Evicting, asset::LoadState::Loading) ==
            core::kErrorOk); // 中断重入 CAS 通过（AS-3 依此仲裁重入）
    REQUIRE(reg.Transition(rec, asset::LoadState::Evicting, asset::LoadState::Unloaded) ==
            asset::kErrorAssetStateConflict); // 收口冲突：状态已重入 Loading（仲裁位）
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Loading);
    REQUIRE(reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Ready) ==
            core::kErrorOk); // 重入恢复口径

    // ---- AS-4 驱逐序（§4 时序：Evicting → 释放 → Bump → Unloaded 留存元数据）----
    REQUIRE(reg.Transition(rec, asset::LoadState::Ready, asset::LoadState::Evicting) ==
            core::kErrorOk);
    reg.FreeCpuBlob(rec); // cpuBlob 释放步（AS-4 驱逐序）
    REQUIRE(reg.ViewCpuBlob(rec).size() == 0u);
    reg.BumpGeneration(rec); // 代际递增步
    REQUIRE(!reg.ValidateHandle(h).IsValid()); // 旧句柄失效
    REQUIRE(!reg.ValidateErasedHandle(eh).IsValid());
    // 主会话直修（gate）：bump 后 rec 旧票据失效（§2「两种票据旧句柄全部失效」）
    // ——收口翻转与留存元数据读写面须持重铸票据（LookupTypeByGuid→CoinTicket，
    // D-R1 口径）；用失效票据读面落空值域承载，会掩盖留存语义断言。
    const asset::RecordRef recBumped = reg.LookupTypeByGuid(g);
    REQUIRE(recBumped.IsValid());
    REQUIRE(reg.Transition(recBumped, asset::LoadState::Evicting, asset::LoadState::Unloaded) ==
            core::kErrorOk);
    // 留存元数据（§3：驱逐后留存元数据——Unloaded 态、代际已递增）
    REQUIRE(reg.ReadLoadState(recBumped) == asset::LoadState::Unloaded);
    REQUIRE(reg.ReadVersion(recBumped) == 5u);
    REQUIRE(reg.ReadRefcount(recBumped) == 2);
    REQUIRE(reg.ReadLastUseFrame(recBumped) == 100u);
    REQUIRE(reg.IsPinned(recBumped));
    REQUIRE(reg.ViewGpuHandles(recBumped).size() == 2u); // 句柄值留存（销毁权归 evictor 钩子）
    REQUIRE(ProbeGeneration(reg, rec.index) == 2u); // 代际已递增

    // ---- GUID 重载语义【D-R1 返修硬化：RecordCreate 重复路径同走重铸】----
    const asset::RecordRef rel = reg.RecordCreate(g, {}, asset::LoadFlags{});
    REQUIRE(rel.index == rec.index); // 既有 Record（重复 Load 语义数据位）
    REQUIRE(rel.IsValid());
    const u32 curGen = ProbeGeneration(reg, rec.index);
    REQUIRE(curGen == 2u); // 驱逐后记录代际（留存元数据口径）
    REQUIRE(rel.generation == curGen); // 【D-R1 硬化】重载票据代际 = 记录当前代际
    // 端到端有效性：重载票据可驱动翻转（返修前失效票据此处 Conflict）
    REQUIRE(reg.Transition(rel, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            core::kErrorOk);

    // ---- AS-11 Pinned 数据面（解除拒绝判定执行面归 AS-11——SKIP-4 注记）----
    reg.SetPinned(recBumped, false);
    REQUIRE(!reg.IsPinned(recBumped));
    reg.SetPinned(recBumped, true);
    REQUIRE(reg.IsPinned(recBumped));
}

// =============================================================================
// DEBUG 断言触发段（DEBUG-only，RELEASE 构建跳过方式见文件头注释）：
// 默认不编译；主会话以单独 TU + -DREGISTRY_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 验证断言路径（断言触发即 abort，为预期行为——用独立可执行分解验证，逐用例名
// 过滤运行，退出码 134 / 信号 -6 = 通过；test_scene_hierarchy/test_mat 先例口径）。
// 覆盖：发布契约违例（二次写入/顺序违例）+ 写面失效票据统一拦截（Mutate/
// AllocHandle/BumpGeneration/PublishFailure）。
// =============================================================================
#if defined(REGISTRY_TEST_ASSERT_TRAP)

TEST_CASE("asset_rg.trap01 PublishFailure 二次写入 DEBUG 断言终止（发布契约不可变）") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);
    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(5000), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    reg.PublishFailure(rec, MakeFailureInfo(1u, "first")); // 首发合法
    reg.PublishFailure(rec, MakeFailureInfo(2u, "second")); // 二次写入 → KASSERT abort
}

TEST_CASE("asset_rg.trap02 Transition→Failed 未先 PublishFailure DEBUG 断言终止（顺序违例）") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);
    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(5001), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    REQUIRE(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            core::kErrorOk);
    (void)reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Failed); // 未发布 → abort
}

TEST_CASE("asset_rg.trap03 AllocHandle 失效票据 DEBUG 断言终止") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);
    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(5002), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    const asset::RecordRef stale{rec.index, 999u};
    (void)reg.AllocHandle(stale); // KASSERT abort
}

TEST_CASE("asset_rg.trap04 AllocErasedHandle 失效票据 DEBUG 断言终止") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);
    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(5003), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    const asset::RecordRef stale{rec.index, 999u};
    (void)reg.AllocErasedHandle(stale); // KASSERT abort
}

TEST_CASE("asset_rg.trap05 BumpGeneration 失效票据 DEBUG 断言终止") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);
    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(5004), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    reg.BumpGeneration(rec);
    const asset::RecordRef old{rec.index, 1u}; // bump 前旧代际票据
    reg.BumpGeneration(old); // KASSERT abort
}

TEST_CASE("asset_rg.trap06 PublishFailure 失效票据 DEBUG 断言终止") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);
    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(5005), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    const asset::RecordRef stale{rec.index, 999u};
    reg.PublishFailure(stale, MakeFailureInfo(1u, "stale")); // KASSERT abort
}

TEST_CASE("asset_rg.trap07 RetainInternal 失效票据 DEBUG 断言终止（Mutate 统一拦截——"
          "细粒度写面代表：Release/Set*/FreeCpuBlob/WriteGpuHandles 同模板）") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg(16);
    const asset::RecordRef rec = reg.RecordCreate(MakeGuid(5006), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    const asset::RecordRef stale{rec.index, 999u};
    reg.RetainInternal(stale); // Mutate KASSERT abort
}

#endif // REGISTRY_TEST_ASSERT_TRAP
