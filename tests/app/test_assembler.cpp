// =============================================================================
// App APP-3 装配器（assembler）· 单元测试（test_assembler.cpp）
// 依据：docs/app/assembler_detailed_design.md §8 单元测试清单（派发内联副本，
//       sha256 前 16 位 7131bb9fbd57be99）+ §2 对外公开 API 契约（4e022a8dfff345b3）
// 被测面：include/app/assembler.hpp（RunAssemblyPhases / ExecuteShutdownSequence /
//       AssemblyContext）+ 契约头三件套（engine_main.h EngineMain / game_module_abi.h
//       IGameModule·RegisterGameModule / app_runtime_state.h 运行态移交面）+
//       src/app/assembler.cpp 编排实现。
// harness 风格：同构 tests/scene/test_facade.cpp（4 空格缩进 / steady_clock 截止
//       纪律 / 每用例自持状态自建自毁）。
//
// ========================= 主会话注入裁定锚（测试设计依据） =====================
// ① Log Fatal 语义裁定：core::Log(Fatal)=std::abort 原语保留；关停失败路径 =
//    Error 级 + FATAL 前缀 + ProcessTerminate(3)（assembler.cpp
//    TerminateOnShutdownFailure）。本文件禁以 Fatal 级日志承载关停失败断言（abort
//    会杀死测试进程）；关停超时/卡死面全部经子进程隔离断言（退出码 3）。
// ② kPhaseTable 单一真源：正向=装配序（详设 §4.1 v1-frozen）；逆向 + 两处 §4.3
//    逐字例外（插件 OnShutdown 前置位 rowIndex==3；Renderer 行 preSegment=
//    Asset.PreShutdownQuiesce）=关停序。phaseAssembled 位次断言按该冻结表位次：
//    0=Core/1=Profiler/2=Ecs/3=GamePlugins/4=Asset/5=Renderer/6=Physics/7=Scene/
//    8=Services/9=Editor/10=Finalize（Finalize 行无装配动作步 = 旗标恒 false）。
// ③ 构建档位缺席泛化：Renderer/Physics/Services/Editor 行 present=false → 步骤
//    跳过 + 一次性 Info、位次不变、缺席行 init/shutdown=nullptr（t05 断言
//    phaseAssembled 缺席行恒 false + editorEnabled=false 全链通过）。
// ④ 装配失败回滚仅步进已装配段（g_assembly.phaseAssembled）：失败路径经测试侧
//    镜像 ctx（按观测就绪面构造 phaseAssembled）驱动 ExecuteShutdownSequence
//    断言（Err 载体 Result 值域为 T{} 不携带部分态——部分旗标仅存于实现内部
//    g_assembly，测试以公开 ctx 面镜像承载）。
// ⑤ 插件实例静态期承载零 delete；进程级唯一引擎假设：装配/关停 = 进程级会话面，
//    全部用例按「冷启 → 断言 → 关停回清」编排；静态注册表 append-only（进程级
//    唯一）——故障注入插件做成「开关位默认关」形态（登记一次，注入经开关置位），
//    消除注册表累积对后续用例的污染面（拒绝/AlreadyExists 类面注记同族）。
// 静态析构序坑：插件实例 = 命名空间级静态（构造先于测试运行，退出期析构逆序）；
//    本测试 TU 无跨静态析构排空依赖面（bus 类静态坑不适用）。
// RunMainLoop 替身摘除（主会话指定本 TU 合并承接，2026-12-02，app-B 交付后）：
//    APP-4 实现（src/app/mainloop_driver.cpp）已就位并纳入本 TU 编译闭包——原
//    RunMainLoop 测试替身（LastObservedState/SetStubInjection/ClearStubInjection）
//    摘除，原经替身注入的观测/注入面改经真实 RunMainLoop 通道（逐用例保形态）：
//    ①退出注入 = detail::BindPluginFrameStep 帧步缝（APP-4 交付报告登记的注入
//      缝——AsmLoopProbe/AsmProbeBind 承载，第 n 帧注入 CollectExitRequest）；
//    ②fatal 注入 = watchdog 真实触发侧（shutdownStepSeconds 趋零快照预算 → 帧窗口
//      监督超时 → fatal 请求——APP-4 口径登记①，非替身直写；t11 承载）；
//    ③快照观测 = 消费面重编排（t09：RunAssemblyPhases → APP-3 移交面镜像构造
//      AppRuntimeState → 真实 RunMainLoop 单周期 → shutdownRequest 唯一写面 +
//      ExecuteShutdownSequence 闭环；EngineMain 全链由 t10/t11/t12/t13 子进程与
//      本用例面②降档锚继续承载）。
//    注：RunMainLoop 依赖进程级一次性静态面（平台窗口事件注册/生命周期订阅），
//    整进程 decl 参考口径下 t09 为首个（且唯一）真实驱动 RunMainLoop 的用例；
//    t10/t11/t12 的 EngineMain 在整进程口径经既有 AlreadyInitialized 降档分支
//    收敛为回滚路径锚（语义正确面），per-case 主跑口径全量承载。
//
// ============================== 运行说明（强制） ==============================
// 1. 顺序约束：进程级唯一引擎假设 + 静态注册表 append-only（t03 空表用例必须先于
//    任何 RegisterGameModule 调用；故障注入开关位默认关）——整进程按声明序运行
//    （本仓 amalgamated 出厂默认 runOrder=Declared，随机序会破坏注册表时序前提；
//    每用例自持状态：冷启自建 / 关停自毁 / 断言用 CHECK 非中止形态保证清理链路
//    执行，禁跨用例隐式依赖——t01/t02/t16~t20 纯面用例与装配无耦合，任意序亦安全）。
//    双模式兼容口径（裁定 B 整合落地）：**双口径均全量绿**——
//    ①逐用例（--per-case，主闸门口径）：每用例独立进程，面覆盖全量；
//    ②整进程（默认声明序，参考口径）：装配面用例（t05b/t06/t09/t12）带单会话
//      终态降档分支——decl 序下会话面被前置用例终结时降档为 0x0001'0002 终态具名
//      锚验证 + 回清零残留（裁定 B 语义正确面，非缺陷；面覆盖归口径①）；
//    ③子进程（t10/t13/t14/t15 派生 + [.child] 四例）：TW_CHILD_MODE 环境变量守卫，
//      宿主进程直跑时 SKIP（不占超时预算）；子进程 = 独立会话面，双口径全量承载。
//    二进制落位约束：EngineRoot = exe.parent_path().parent_path()（platform.cpp
//    InitPathsOnce）→ 二进制须置于两级目录（如 <repo>/bin/）使 AssetsRoot 落于
//    可写盘；/tmp 一级落位 → EngineRoot="/" → GUID 扫描根 /assets 不可建（t05 实证）。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；等待/轮询一律
//    steady_clock 截止时间退出（子进程监督 = WNOHANG 轮询 + 20s 截止 + SIGKILL
//    兜底；压测循环 = 25s 内部截止）；无无限阻塞等待；任何 TIMEOUT 视为失败：
//      tools/run_test.sh ./test_assembler                # 整进程 60s
//      tools/run_test.sh ./test_assembler --per-case     # 逐用例 30s
// 3. 压力分档（DEF-3 仲裁裁定 B，2026-12-02）：§8「1000 次冷启关停无泄漏」意图 =
//    关停路径泄漏/悬挂验证；引擎进程模型 = 每 run 一周期（asset/scene 门面进程级
//    单次生命周期为两簇 tested 冻结契约基线）→ 进程语义下「千次冷启」= 千进程/
//    千会话循环（详设勘误随跨簇对账批登记，主会话承接）。t13 双面承载：①单会话
//    第二装配周期 AlreadyInitialized 具名拒绝锚 + 回清零残留；②子进程完整周期
//    ×kChildCycleSamples 抽样（预算内降档锚）父侧记账零孤儿。[stress] 标签维持；
//    主跑口径 = per-case（已确立）。
//    主会话闸门（主会话代行）：
//      python3 tools/gate.py fast app/assembler   # 快闸门：DEBUG 单态（返修循环）
//      python3 tools/gate.py full app/assembler   # 全闸门：DEBUG+RELEASE+trap 三态
// 4. trap 段申报：本文件 trap/断言中止面承载 = 0（EXPECT_GUARDS = 0——§8 用例
//    全部经值域 Result/ExitCode 断言，零 KASSERT 中止路径承载；Core::Init/ECS::Init
//    双 Init 注入缝为 DEBUG/RELEASE KASSERT 中止面，本文件主动绕开，见 SKIP 清单）。
// 5. 合规扫描用例（t16~t20）为文件文本扫描（注释剥离后匹配符号面）；要求工作目录
//    或可上行定位到项目根（include/app/assembler.hpp 锚）；定位失败 = 显式失败
//    （不静默跳过）。
//
// ============================ 编译命令（主会话执行） ===========================
// 派发契约命令 + 补链实现 TU（被测叶 + config_source + 全 asset/core/scene/ecs/
// rahi/profiler 依赖闭包；math header-only；asset facade 真值链 + scene facade
// 真值链含 loaders/importers/persistence 等子目录——find 补链）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/app/test_assembler.cpp \
//     src/app/assembler.cpp src/app/config_source.cpp src/app/mainloop_driver.cpp \
//     src/core/*.cpp src/core/*/*.cpp src/asset/*.cpp src/asset/*/*.cpp \
//     src/scene/*.cpp src/ecs/*.cpp src/rahi/*.cpp \
//     src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/profiler/*.cpp -o test_assembler
//   （mainloop_driver.cpp 为 RunMainLoop 替身摘除后的链接闭包补链——真实定义承接）
//
// ================================ SKIP 清单 ===================================
// （§8 覆盖映射的不可承载项，逐条登记回传主会话）
// S1 阶段 1 失败注入：InitEcs 行唯一失败源 = ECS::Init 双 Init（DEBUG/RELEASE
//    KASSERT 中止——src/ecs/world_facade.cpp:351）或 WorldState OOM（不可注入）
//    ——进程内无安全注入缝（中止会杀死测试进程，裁定锚①同族），SKIP。
// S2 发布档位静态注册表空项行为：实现 = 开发口径 v1（交付报告登记），发布期
//    退出/错误屏归 APP-1 平台面未排产，SKIP（开发档位行为 = t03 全路径承载）。
// S3 static_assert 负向 compile-fail 用例（布局/签名不符应编译失败）：闸门无
//    compile-fail 通道——以 t02 正向 static_assert 全组（多态/虚析构/抽象性/
//    工厂 noexcept 签名双向可转换性）为代理承载，负向面 SKIP。
// S4 子进程注入 Core 关停段同步卡死（含日志锁占用）：Core::Shutdown 内部 join
//    编排无注入缝（Core 段卡死 = join 失败直走 ProcessTerminate(3)，属 Core
//    平台叶实测面），SKIP（watchdog 覆盖关停全步经 t14 插件段卡死等价承载）。
// S5 watchdog 到期与完成并发 / 旧代号唤醒细粒度仲裁：Core platform watchdog 叶
//    职责（SetDeadline/ConfirmStep 原子互斥语义归 core 平台叶测试）；本叶经 t15
//    迟到确认集成级承载（截止时刻后确认 → 认领终止 = 退出码 3），细粒度面 SKIP。
// S6 Renderer §4.5 GPU 完成未知 / 纯账本残留销毁行为：本构建档位无 Renderer/RAHI
//    设备面（缺席行泛化③）——GPU 完成态注入面归 asset/lifecycle 叶测试；本叶
//    PreShutdownQuiesce 调用面经冷启回归（t05/t13）承载，SKIP。
// S7 AppRuntimeState 移交后写句柄字段 = 断言失败（运行期断言面）：写语义 =
//    APP3-T1 方案 A 头注释固化（APP-4 写句柄字段经 const 引用 = 编译期封死），
//    无运行期断言实现点——经 t09 快照完整性 + const 引用承载面承载，SKIP。
//
// ============================== §8 覆盖映射 ===================================
// 装配：t05（阶段顺序矩阵 0~5 全序 + phaseAssembled 位次 + Editor 裁剪态全链）/
//       t06（阶段 0 失败注入·无降级 + Core 步内回滚）/ t07（阶段 2
//       RegisterComponents 失败注入）/ t07b（阶段 2 RegisterSystems 失败注入）/
//       t08（阶段 3 损坏清单 C7 上抛注入）/ t05 隐含（阶段 4 软降级 = Editor 行
//       缺席跳过全链通过）
// 关停：t05 尾段（严格逆序 + 插件 OnShutdown 前置位逆序 + 全模块归零）/ t03+
//       t07/t08（初始化失败回滚·仅步进已装配段）/ t14（子进程 OnShutdown 同步
//       卡死 → 退出码 3 + 零后续析构）/ t15（迟到确认 → 到期认领 → 退出码 3）/
//       t01 尾段（正常停用及 join = ExecuteShutdownSequence 返回即 Disable 有界
//       join 完成）/ t13（1000 次冷启关停无泄漏 [stress]）
// 退出码：t01（映射表全路径 0/1/3 四来源 + fatal 覆盖）/ t03（装配失败 → 3）/
//       t07b（读写集校验失败 → ExitCode=3）/ t14+t15（关停超时后 ExitCode=3 =
//       进程级终止路径 §4.5）
// 插件：t02（ABI 面编译期校验代理）/ t03（静态注册表空项 → 开发档位中止）/
//       t12（OnUpdate 空实现缺失回调默认行为 + 装配器零 OnUpdate 消费点 P2-6）
// 运行态移交：t09（填充→移交→快照完整性 watchdogTimeouts 等 APP-4 消费面）/
//       t10（移交后关停请求单元读侧三来源映射）
// 合规：t16（App 编译单元无 RAHI 细节符号）/ t17（GetNativeHandle 授权名单）/
//       t18（模块间私传指针 internal 符号零引用）/ t19（平台条件编译宏零命中）/
//       t20（engine_main.h / game_module_abi.h / app_runtime_state.h /
//       engine_config.h 唯一定义点扫描）
// =============================================================================

#include <catch_amalgamated.hpp>

#include "app/app_runtime_state.h"
#include "app/assembler.hpp"
#include "app/config_source.hpp"
#include "app/mainloop_driver.hpp"
#include "asset/facade.hpp"
#include "core/runtime.hpp"
#include "ecs/ecs.hpp"
#include "ecs/ecs_public_types.h"
#include "scene/facade.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <mach-o/dyld.h>
#include <sys/wait.h>
#include <unistd.h>

// ==================== RunMainLoop 真实通道注入缝（替身摘除）======================
// 原 RunMainLoop 测试替身摘除（APP-4 实现就位，头注「RunMainLoop 替身摘除」锚）。
// 退出注入经 detail::BindPluginFrameStep 帧步缝承载（PluginFrameStepFn = 裸函数
// 指针零捕获 → 活跃探针经文件级指针分发；第 n 帧注入 CollectExitRequest——
// 落位注记：注入动作于 RunMainLoop 入口 ResetSessionState 之后生效，先注入后入
// 循环会被清零）。fatal 注入不经本缝（watchdog 真实触发侧——t11 承载）。

namespace {

// 模块命名空间别名（测试 TU 私域；禁 using namespace 注入——限定扩展陷阱先例）
namespace core = engine::core;
namespace asset = engine::asset;
namespace scene = engine::scene;
namespace ecs = engine::ecs;

using engine::app::AssemblyContext;
using engine::app::EngineConfig;
using engine::app::ExecuteShutdownSequence;
using engine::app::ExitCode;
using engine::app::IGameModule;
using engine::app::RegisterGameModule;
using engine::app::RunAssemblyPhases;
using engine::app::ShutdownSource;

// ---- 压力分档常量（DEF-3 仲裁裁定 B：§8 千次冷启 = 千进程/千会话循环承载）------
#ifdef STRESS_FULL
inline constexpr core::u32 STRESS_SCALE = 1000;
#else
inline constexpr core::u32 STRESS_SCALE = 1000;
#endif
inline constexpr core::u32 kChildCycleSamples = 40;      // 泄漏验证抽样轮数（裁定 B 降档锚，≤50 预算）
inline constexpr double kChildCycleDeadlineSeconds = 24.0; // 面②内部截止（<30s per-case 预算）

// ---- 子进程注入参数（THR-R08 有界监督口径）------------------------------------
inline constexpr double kChildWatchdogStepSeconds = 0.6;  // 子进程关停步截止时间
inline constexpr double kChildWaitSeconds = 20.0;         // 宿主侧监督截止（WNOHANG 轮询）
inline constexpr int kChildExitAssembleFail = 4;          // 子进程装配失败信号（缺陷区分码）
inline constexpr int kChildExitNoHang = 5;                // 子进程未卡死正常返回（缺陷信号）

// ---- 测试注入码（仅断言透传路径；非登记码——禁私增约束面向引擎模块）------------
inline constexpr core::ErrorCode kTestComponentsFailCode = 0x0001'00AA;

// ---- 观测面（单线程测试窗口；Catch2 默认声明序）-------------------------------
std::vector<std::string> g_shutdownLog;   // 插件 OnShutdown 调用序（逆序断言承载）
std::vector<std::string> g_assemblyLog;   // 插件装配回调调用序（阶段 2 编排承载）
bool g_onUpdateCalled = false;            // OnUpdate 消费点观测（P2-6 零消费断言）
bool g_injectComponentsFail = false;      // 阶段 2 失败注入开关（默认关——注册表防污染）
bool g_injectSystemsFail = false;         // 读写集校验失败注入开关（默认关）

void ResetObservation() {
    g_shutdownLog.clear();
    g_assemblyLog.clear();
    g_onUpdateCalled = false;
    g_injectComponentsFail = false;
    g_injectSystemsFail = false;
}

// ---- RunMainLoop 帧步注入探针（detail::BindPluginFrameStep 接缝——替身摘除）----
struct AsmLoopProbe {
    core::u64 frameCount = 0;
    core::u64 exitAfterFrames = 0;
    ShutdownSource exitSource = ShutdownSource::Normal;
    std::function<void(core::u64)> onFrame;  // 每帧注入动作（可空——如超窗挂起）

    void Step(const core::FrameTime& ft) {
        (void)ft;
        ++frameCount;
        if (onFrame) {
            onFrame(frameCount);
        }
        if (exitAfterFrames != 0 && frameCount >= exitAfterFrames) {
            engine::app::CollectExitRequest(exitSource);
        }
    }
};

AsmLoopProbe* g_asmLoopProbe = nullptr;

void AsmFrameStepTrampoline(const core::FrameTime& ft) {
    if (g_asmLoopProbe != nullptr) {
        g_asmLoopProbe->Step(ft);
    }
}

// 接缝绑定守卫（构造绑定 / 析构复位空槽 = 帧步跳过——APP-4 契约形态）。
class AsmProbeBind {
public:
    explicit AsmProbeBind(AsmLoopProbe& probe) : probe_(&probe) {
        g_asmLoopProbe = probe_;
        engine::app::detail::BindPluginFrameStep(&AsmFrameStepTrampoline);
    }
    ~AsmProbeBind() {
        engine::app::detail::BindPluginFrameStep(nullptr);
        g_asmLoopProbe = nullptr;
    }
    AsmProbeBind(const AsmProbeBind&) = delete;
    AsmProbeBind& operator=(const AsmProbeBind&) = delete;

private:
    AsmLoopProbe* probe_;
};

// ======================= 插件替身（静态期承载，零 delete——裁定锚⑤）============
class RecordingModule final : public IGameModule {
public:
    explicit RecordingModule(std::string_view name) : name_(name) {}
    core::Result<void> RegisterComponents() override {
        g_assemblyLog.push_back(name_ + ".RegisterComponents");
        return core::MakeOk();
    }
    core::Result<void> RegisterSystems() override {
        g_assemblyLog.push_back(name_ + ".RegisterSystems");
        return core::MakeOk();
    }
    void OnUpdate(const core::FrameTime& frameTime) override {
        (void)frameTime;
        g_onUpdateCalled = true;
    }
    void OnShutdown() override { g_shutdownLog.push_back(name_ + ".OnShutdown"); }

private:
    std::string name_;
};

RecordingModule g_moduleA{"GoodA"};  // 命名空间级静态（进程静态期承载；App 不 delete）
RecordingModule g_moduleB{"GoodB"};

IGameModule* MakeModuleA() noexcept { return &g_moduleA; }
IGameModule* MakeModuleB() noexcept { return &g_moduleB; }

class FailComponentsModule final : public IGameModule {
public:
    core::Result<void> RegisterComponents() override {
        if (g_injectComponentsFail) {
            return core::Result<void>{kTestComponentsFailCode};
        }
        return core::MakeOk();
    }
    core::Result<void> RegisterSystems() override { return core::MakeOk(); }
    void OnUpdate(const core::FrameTime& frameTime) override { (void)frameTime; }
    void OnShutdown() override {}
};

FailComponentsModule g_failComponentsModule;
IGameModule* MakeFailComponentsModule() noexcept { return &g_failComponentsModule; }

class FailSystemsModule final : public IGameModule {
public:
    core::Result<void> RegisterComponents() override { return core::MakeOk(); }
    core::Result<void> RegisterSystems() override {
        if (g_injectSystemsFail) {
            // R-AP-3 口径：读写集声明层校验失败 = kErrorEcsWriterSetIncomplete
            //（ECS 段 0x0004'0003，ecs_public_types.h 唯一定义点）
            return core::Result<void>{engine::ecs::kErrorEcsWriterSetIncomplete};
        }
        return core::MakeOk();
    }
    void OnUpdate(const core::FrameTime& frameTime) override { (void)frameTime; }
    void OnShutdown() override {}
};

FailSystemsModule g_failSystemsModule;
IGameModule* MakeFailSystemsModule() noexcept { return &g_failSystemsModule; }

// Core 平台路径面补建（GUID 注册表扫描根 = core::Paths::AssetsRoot()——
// persistence.cpp:490 单一来源，与 cfg.assetRoots 清单根异源；exe 相对路径幂等
// 补建，tests/asset/test_facade.cpp EnsureAssetsRoot 先例同族）
void EnsureCoreAssetsRoot() {
    std::error_code ec;
    const auto p =
        std::filesystem::path(std::string(core::Paths::AssetsRoot()));
    if (!p.empty() && !std::filesystem::exists(p, ec)) {
        std::filesystem::create_directories(p, ec);
    }
}

// ---- 用例自持登记守卫（幂等；整进程声明序 + --per-case 隔离进程双模式兼容）----
// per-case 模式下每用例独立进程需各自登记；整进程模式经 TU 级布尔去重一次登记，
// t03 空注册表面不受影响（t03 不调用守卫）。
bool g_pluginsRegistered = false;        // 常驻插件 A/B 登记去重位
bool g_failurePluginsRegistered = false; // 故障注入插件登记去重位

void EnsurePluginsRegistered() {
    EnsureCoreAssetsRoot();
    core::platform_detail::MarkCurrentThreadAsIO();  // DEBUG IO 线程断言登记（主测试线程，thread_local 幂等——tests/asset/test_facade.cpp 主会话直修先例同族）
    if (g_pluginsRegistered) {
        return;
    }
    RegisterGameModule(&MakeModuleA);
    RegisterGameModule(&MakeModuleB);
    g_pluginsRegistered = true;
}

void EnsureFailurePluginsRegistered() {
    EnsurePluginsRegistered();
    if (g_failurePluginsRegistered) {
        return;
    }
    RegisterGameModule(&MakeFailComponentsModule);
    RegisterGameModule(&MakeFailSystemsModule);
    g_failurePluginsRegistered = true;
}

// 子进程卡死插件（仅 [.child] 用例注册；宿主进程零登记零注册表污染）
class HangModule final : public IGameModule {
public:
    core::Result<void> RegisterComponents() override { return core::MakeOk(); }
    core::Result<void> RegisterSystems() override { return core::MakeOk(); }
    void OnUpdate(const core::FrameTime& frameTime) override { (void)frameTime; }
    void OnShutdown() override {
        const char* mode = std::getenv("TW_CHILD_MODE");
        if (mode != nullptr && std::string(mode) == "late") {
            // 迟到确认场景：截止（0.6s）之后 0.9s 才返回——§4.5 到期迟到确认不得
            // 推进下一步（watchdog 复核单调时钟，截止时刻及之后按超时处理）
            const double wakeAt = core::NowSeconds() + 1.5;
            while (core::NowSeconds() < wakeAt) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            return;
        }
        // 同步卡死场景：watchdog 到期认领 → ProcessTerminate(3) 兜底（不返回）。
        // 卡死本身即被测场景——有界性由 watchdog（0.6s）+ 宿主侧 20s 监督 + SIGKILL
        // 兜底 + run_test.sh 限时四层承载，非无限阻塞等待缺陷形态。
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
};

HangModule g_hangModule;
IGameModule* MakeHangModule() noexcept { return &g_hangModule; }

// ================================ 测试基建 ======================================

// 会话守卫：清理动作逆序执行（关停逆序同构——裁定锚④语义镜像）。
class SessionGuard {
public:
    void Add(std::function<void()> fn) { actions_.push_back(std::move(fn)); }
    void RunNow() {
        for (auto it = actions_.rbegin(); it != actions_.rend(); ++it) {
            (*it)();
        }
        actions_.clear();
    }
    ~SessionGuard() { RunNow(); }

private:
    std::vector<std::function<void()>> actions_;
};

// 项目根定位（合规扫描承载）：CWD 可直达或上行命中 include/app/assembler.hpp 锚；
// 未命中返回空（调用方显式失败，不静默跳过）。
std::filesystem::path FindProjectRoot() {
    std::error_code ec;
    auto dir = std::filesystem::current_path(ec);
    if (ec) {
        return {};
    }
    for (int depth = 0; depth < 8; ++depth) {
        if (std::filesystem::exists(dir / "include" / "app" / "assembler.hpp", ec)) {
            return dir;
        }
        const auto parent = dir.parent_path();
        if (parent == dir) {
            break;
        }
        dir = parent;
    }
    return {};
}

// 测试资产根（D-F2 Dev 清单合成落点隔离——不污染项目 assets 面）
std::filesystem::path MakeTempRoot(const std::string& tag) {
    std::error_code ec;
    const auto base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        return {};
    }
    auto dir = base / ("tw_assembler_" + tag + "_" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir, ec);
    return dir;
}

void WriteTextFile(const std::filesystem::path& path, std::string_view content) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
}

EngineConfig MakeConfig(const std::filesystem::path& assetRoot) {
    EngineConfig cfg{};
    cfg.logLevel = core::LogLevel::Error;  // 压缩日志噪声；Error 级断言面保留
    if (!assetRoot.empty()) {
        // Dev 在席清单预置（D-F2 直开路径——合成清单面经 IoSubmitPoll 有界确认依赖
        // IO 池线程，ioThreadQuota=0 缺省下永不确认；内容与
        // tests/asset/test_facade.cpp harness 同源。t08 损坏清单用例于此后覆写）
        WriteTextFile(assetRoot / "manifest.txt",
                      "kasset-manifest v1\nformat 0x00020100\nversion 1\n");
        cfg.assetRoots.push_back(assetRoot.string());
    }
    return cfg;
}

// 镜像回滚上下文（裁定锚④）：按观测就绪面构造 phaseAssembled——回滚仅步进已装配
// 段；rows = 详设 §4.1 v1-frozen 装配序位次（裁定锚②）。GamePlugins 行（rowIndex
// ==3）在列时同步置 pluginRegistered/pluginCount（ExecuteShutdownSequence 例外①
// 插件 OnShutdown 前置段读此二位——缺失会静默跳过插件关停段，t08 实证）。
AssemblyContext CraftRollbackContext(std::initializer_list<core::u32> assembledRows) {
    AssemblyContext ctx{};
    bool pluginsInRows = false;
    for (const core::u32 row : assembledRows) {
        ctx.phaseAssembled[row] = true;
        if (row == 3) {
            pluginsInRows = true;
        }
    }
    if (pluginsInRows) {
        ctx.pluginRegistered = true;
        ctx.pluginCount = 2;  // 常驻插件替身 A/B（与登记守卫一致）
        ctx.plugins[0] = &g_moduleA;  // 镜像实例（静态期承载零 delete——裁定锚⑤；
        ctx.plugins[1] = &g_moduleB;  // 缺实例 = 例外①段虚调用空指针，t08 实证）
    }
    return ctx;
}

// ============================== 子进程注入基建 ==================================

struct ChildOutcome {
    bool spawned = false;
    bool timedOut = false;
    bool signaled = false;
    int exitCode = -1;
    std::string markerPath;
    std::string childRoot;
};

// 子进程派生（fork+execv；exec 前仅 setenv + /dev/null 重定向——fork+exec 模式
// 安全）+ 宿主侧有界监督（WNOHANG 5ms 轮询 + steady_clock 截止 + SIGKILL 兜底）。
ChildOutcome RunChild(const std::string& mode, const std::string& testCaseName) {
    ChildOutcome out;
    char exeBuf[PATH_MAX] = {};
    core::u32 bufSize = sizeof(exeBuf);
    if (_NSGetExecutablePath(exeBuf, &bufSize) != 0) {
        return out;
    }
    std::error_code ec;
    const auto tmp = std::filesystem::temp_directory_path(ec);
    if (ec) {
        return out;
    }
    out.childRoot =
        (tmp / ("tw_assembler_child_" + mode + "_" + std::to_string(::getpid()))).string();
    out.markerPath =
        (tmp / ("tw_assembler_dtor_" + mode + "_" + std::to_string(::getpid()) + ".txt")).string();
    std::filesystem::remove_all(out.childRoot, ec);
    std::filesystem::remove(out.markerPath, ec);

    ::fflush(nullptr);
    const pid_t pid = ::fork();
    if (pid < 0) {
        return out;
    }
    if (pid == 0) {
        ::setenv("TW_CHILD_MODE", mode.c_str(), 1);
        ::setenv("TW_DTOR_MARKER", out.markerPath.c_str(), 1);
        ::setenv("TW_CHILD_ROOT", out.childRoot.c_str(), 1);
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
        }
        std::string exe(exeBuf);
        std::array<char*, 5> argv = {
            exe.data(), const_cast<char*>("--order"), const_cast<char*>("decl"),
            const_cast<char*>(testCaseName.c_str()), nullptr};
        ::execv(exe.c_str(), argv.data());
        ::_exit(127);  // exec 失败信号（不进入 Catch2）
    }

    out.spawned = true;
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(kChildWaitSeconds));
    for (;;) {
        int status = 0;
        const pid_t done = ::waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            if (WIFEXITED(status)) {
                out.exitCode = WEXITSTATUS(status);
            }
            if (WIFSIGNALED(status)) {
                out.signaled = true;
            }
            break;
        }
        if (std::chrono::steady_clock::now() > deadline) {
            ::kill(pid, SIGKILL);
            int status2 = 0;
            ::waitpid(pid, &status2, 0);
            out.timedOut = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return out;
}

// 零后续析构标记：atexit 处理器（正常退出路径必写；ProcessTerminate(3) = _exit
// 绕过 atexit/静态析构——platform.cpp:1068 实现语义）→ 标记缺席 = 零后续析构。
void WriteDtorMarker() {
    const char* path = std::getenv("TW_DTOR_MARKER");
    if (path != nullptr) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "dtor-ran";
    }
}

// ============================ 合规扫描基建 ======================================

// 注释剥离（// 行注释 + /* */ 块注释；字符串字面量保护——合规符号扫描以代码面
// 为准，注释提及不算引用——assembler.cpp:260 头注提及 RAHI CreateDevice 先例）。
std::string StripComments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    bool inString = false;
    bool inLineComment = false;
    bool inBlockComment = false;
    for (std::size_t i = 0; i < src.size(); ++i) {
        const char c = src[i];
        const char next = (i + 1 < src.size()) ? src[i + 1] : '\0';
        if (inLineComment) {
            if (c == '\n') {
                inLineComment = false;
                out.push_back(c);
            }
            continue;
        }
        if (inBlockComment) {
            if (c == '*' && next == '/') {
                inBlockComment = false;
                ++i;
            }
            continue;
        }
        if (inString) {
            out.push_back(c);
            if (c == '\\' && next != '\0') {
                out.push_back(next);
                ++i;
                continue;
            }
            if (c == '"') {
                inString = false;
            }
            continue;
        }
        if (c == '"') {
            inString = true;
            out.push_back(c);
            continue;
        }
        if (c == '/' && next == '/') {
            inLineComment = true;
            ++i;
            continue;
        }
        if (c == '/' && next == '*') {
            inBlockComment = true;
            ++i;
            continue;
        }
        out.push_back(c);
    }
    return out;
}

std::size_t CountPattern(const std::string& text, std::string_view needle,
                         bool upperNext) {
    std::size_t count = 0;
    for (std::size_t pos = text.find(needle); pos != std::string::npos;
         pos = text.find(needle, pos + 1)) {
        if (upperNext) {
            const char after =
                (pos + needle.size() < text.size()) ? text[pos + needle.size()] : '\0';
            if (after >= 'A' && after <= 'Z') {
                ++count;
            }
        } else {
            ++count;
        }
    }
    return count;
}

std::vector<std::filesystem::path> CollectSources(
    const std::filesystem::path& root,
    std::initializer_list<std::string_view> relDirs) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const std::string_view rel : relDirs) {
        const auto dir = root / std::filesystem::path(rel);
        if (!std::filesystem::exists(dir, ec)) {
            continue;
        }
        for (auto it = std::filesystem::recursive_directory_iterator(dir, ec);
             it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) {
                break;
            }
            if (!it->is_regular_file(ec)) {
                continue;
            }
            const auto ext = it->path().extension().string();
            if (ext == ".h" || ext == ".hpp" || ext == ".cpp") {
                files.push_back(it->path());
            }
        }
    }
    return files;
}

std::string ReadAllText(const std::filesystem::path& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0) {
        return {};
    }
    std::ifstream file(path, std::ios::binary);
    std::string content;
    content.resize(static_cast<std::size_t>(size));
    file.read(content.data(), static_cast<std::streamsize>(content.size()));
    content.resize(static_cast<std::size_t>(file.gcount()));
    return content;
}

struct PatternHit {
    std::filesystem::path file;
    std::string pattern;
    std::size_t count = 0;
};

// 模式组扫描（注释剥离面；返回全部命中——断言零命中并报告首个命中位置）
std::vector<PatternHit> ScanBannedPatterns(
    const std::vector<std::filesystem::path>& files,
    std::initializer_list<std::pair<std::string_view, bool>> patterns) {
    std::vector<PatternHit> hits;
    for (const auto& file : files) {
        const std::string text = StripComments(ReadAllText(file));
        for (const auto& spec : patterns) {
            const std::size_t count = CountPattern(text, spec.first, spec.second);
            if (count > 0) {
                hits.push_back({file, std::string(spec.first), count});
            }
        }
    }
    return hits;
}

std::string FormatHits(const std::vector<PatternHit>& hits) {
    if (hits.empty()) {
        return {};
    }
    const auto& first = hits.front();
    return first.file.filename().string() + " 命中 [" + first.pattern + "] x" +
           std::to_string(first.count) + "（共 " + std::to_string(hits.size()) +
           " 处）";
}

// =========================== 子进程用例（[.child] 隐藏）=========================
// 宿主进程直跑：TW_CHILD_MODE 缺席/不匹配 → SKIP（不占超时预算——per-case 兼容）。
// 经 RunChild 派生 + 环境变量驱动时执行真实卡死场景。

TEST_CASE("child-shutdown-hang", "[.][child]") {
    const char* mode = std::getenv("TW_CHILD_MODE");
    if (mode == nullptr || std::string(mode) != "hang") {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G2 直修 2026-12-03，test_mainloop_driver 先例同族）
        #endif
    }
    // 子进程场景：冷启装配 → 插件 OnShutdown 同步卡死 → watchdog 到期认领 →
    // ProcessTerminate(3)（退出码 3，零后续析构——atexit 标记缺席）。
    ResetObservation();
    EnsureCoreAssetsRoot();  // GUID 扫描根补建（子进程装配触达 asset 读面）
    core::platform_detail::MarkCurrentThreadAsIO();  // DEBUG IO 线程断言登记（子进程装配触达 asset 读面）
    RegisterGameModule(&MakeHangModule);
    std::atexit(&WriteDtorMarker);

    EngineConfig cfg{};
    cfg.logLevel = core::LogLevel::Error;
    const char* childRoot = std::getenv("TW_CHILD_ROOT");
    if (childRoot != nullptr) {
        std::error_code ec;
        std::filesystem::create_directories(childRoot, ec);
        WriteTextFile(std::filesystem::path(childRoot) / "manifest.txt",
                      "kasset-manifest v1\nformat 0x00020100\nversion 1\n");  // Dev 在席清单预置（同 MakeConfig 口径）
        cfg.assetRoots.emplace_back(childRoot);
    }
    cfg.watchdogTimeouts.shutdownStepSeconds = kChildWatchdogStepSeconds;

    const auto assembly = RunAssemblyPhases(cfg);
    if (assembly.IsErr()) {
        std::exit(kChildExitAssembleFail);  // 装配失败 = 缺陷信号（非预期路径）
    }
    const ExitCode rc =
        ExecuteShutdownSequence(assembly.value, ShutdownSource::Normal, false);
    std::exit(rc == engine::app::kExitOk ? 0 : kChildExitNoHang);  // 走到这里 = 未卡死（缺陷）
}

TEST_CASE("child-shutdown-late-confirm", "[.][child]") {
    const char* mode = std::getenv("TW_CHILD_MODE");
    if (mode == nullptr || std::string(mode) != "late") {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G2 直修 2026-12-03，test_mainloop_driver 先例同族）
        #endif
    }
    // 子进程场景：迟到确认——OnShutdown 于截止时刻之后返回并确认，§4.5 到期迟到
    // 确认不得推进下一步（watchdog 认领 → ProcessTerminate(3)）。
    ResetObservation();
    EnsureCoreAssetsRoot();  // GUID 扫描根补建（子进程装配触达 asset 读面）
    core::platform_detail::MarkCurrentThreadAsIO();  // DEBUG IO 线程断言登记（子进程装配触达 asset 读面）
    RegisterGameModule(&MakeHangModule);
    std::atexit(&WriteDtorMarker);

    EngineConfig cfg{};
    cfg.logLevel = core::LogLevel::Error;
    const char* childRoot = std::getenv("TW_CHILD_ROOT");
    if (childRoot != nullptr) {
        std::error_code ec;
        std::filesystem::create_directories(childRoot, ec);
        WriteTextFile(std::filesystem::path(childRoot) / "manifest.txt",
                      "kasset-manifest v1\nformat 0x00020100\nversion 1\n");  // Dev 在席清单预置（同 MakeConfig 口径）
        cfg.assetRoots.emplace_back(childRoot);
    }
    cfg.watchdogTimeouts.shutdownStepSeconds = kChildWatchdogStepSeconds;

    const auto assembly = RunAssemblyPhases(cfg);
    if (assembly.IsErr()) {
        std::exit(kChildExitAssembleFail);
    }
    const ExitCode rc =
        ExecuteShutdownSequence(assembly.value, ShutdownSource::Normal, false);
    std::exit(rc == engine::app::kExitOk ? 0 : kChildExitNoHang);
}

// ================================ §8 用例 ========================================

// ---- t01 退出码：映射表全路径（0/1/3 四来源 + fatal 覆盖）-----------------------
// §8 退出码行：ExitCode 映射表全路径（详设 §4.2：{requested=false 或 Normal → 0}；
// {EditorRequestExit/WindowCloseRequested/PluginRequestExit → 1}；{fatal → 3}）。
// 承载面 = ExecuteShutdownSequence 直驱（空 ctx——零已装配步，映射纯函数面）。
TEST_CASE("退出码映射表全路径与fatal覆盖", "[app][assembler]") {
    const AssemblyContext emptyCtx{};
    SECTION("Normal") {
        CHECK(ExecuteShutdownSequence(emptyCtx, ShutdownSource::Normal, false) ==
              engine::app::kExitOk);
    }
    SECTION("EditorRequestExit") {
        CHECK(ExecuteShutdownSequence(emptyCtx, ShutdownSource::EditorRequestExit,
                                      false) == engine::app::kExitUserExit);
    }
    SECTION("WindowCloseRequested") {
        CHECK(ExecuteShutdownSequence(emptyCtx, ShutdownSource::WindowCloseRequested,
                                      false) == engine::app::kExitUserExit);
    }
    SECTION("PluginRequestExit") {
        CHECK(ExecuteShutdownSequence(emptyCtx, ShutdownSource::PluginRequestExit,
                                      false) == engine::app::kExitUserExit);
    }
    SECTION("fatal 覆盖 source") {
        CHECK(ExecuteShutdownSequence(emptyCtx, ShutdownSource::Normal, true) ==
              engine::app::kExitInitFailed);
        CHECK(ExecuteShutdownSequence(emptyCtx, ShutdownSource::PluginRequestExit,
                                      true) == engine::app::kExitInitFailed);
    }
    // 正常停用及 join（§8 关停行尾段）：末步成功后 Disable + 有界 join——返回即
    // 完成（watchdog 面幂等，跨 Core 生命周期独立存活——core/platform §2.1）。
    CHECK(ExecuteShutdownSequence(emptyCtx, ShutdownSource::Normal, false) ==
          engine::app::kExitOk);
}

// ---- t02 插件：IGameModule ABI 面编译期校验（§8 插件行）-------------------------
// 负向 compile-fail 面 = SKIP 清单 S3（闸门无 compile-fail 通道）；本用例以正向
// static_assert 全组代理：多态性/虚析构/抽象性（四方法纯虚）/工厂签名 noexcept
// 双向可转换性（非 noexcept 工厂不可转换 = 签名不符编译失败面正向证明）。
TEST_CASE("IGameModule ABI 编译期校验面", "[app][assembler]") {
    static_assert(std::is_polymorphic_v<IGameModule>,
                  "IGameModule 须多态（插件 ABI 面，虚分派承载）");
    static_assert(std::has_virtual_destructor_v<IGameModule>,
                  "IGameModule 须虚析构（工厂交付实例安全承载）");
    static_assert(std::is_abstract_v<IGameModule>,
                  "IGameModule 四方法纯虚（详设 §2 ABI 面）");
    static_assert(std::is_convertible_v<IGameModule* (*)() noexcept,
                                        engine::app::GameModuleFactory>,
                  "noexcept 工厂签名可转换（GameModuleFactory 契约面）");
    static_assert(!std::is_convertible_v<IGameModule* (*)(),
                                         engine::app::GameModuleFactory>,
                  "非 noexcept 工厂签名不可转换（签名不符 = 编译失败面正向证明）");
    CHECK(engine::app::kMaxGameModules == 16u);
}

// ---- t03 插件：静态注册表空项 → 开发档位装配中止（§8 插件行 + 装配行）----------
// 时序前提：本用例必须先于任何 RegisterGameModule 调用（声明序首装配用例）。
// 开发档位行为 = 阶段 2 中止（kErrorAppNotFound，详设 §5 行 4）；发布档位 = SKIP
// 清单 S2（未排产）。附：装配失败 → ExitCode=3（EngineMain 回滚路径）。
TEST_CASE("静态注册表空项开发档位中止与装配失败退出码", "[app][assembler]") {
    EnsureCoreAssetsRoot();  // GUID 扫描根补建（EngineMain 回滚路径触达 asset 读面）
    core::platform_detail::MarkCurrentThreadAsIO();  // DEBUG IO 线程断言登记（EngineMain 回滚路径触达 asset 读面）
    CHECK(engine::app::detail::RegisteredModuleFactories().empty());
    SessionGuard guard;

    const auto root = MakeTempRoot("t03");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });

    // 直驱面：RunAssemblyPhases → 阶段 2 中止（kErrorAppNotFound）
    const EngineConfig cfg = MakeConfig(root);
    const auto assembly = RunAssemblyPhases(cfg);
    CHECK(assembly.IsErr());
    CHECK(assembly.error == engine::app::kErrorAppNotFound);
    CHECK(engine::ecs::ECS::IsInitialized());  // 阶段 1（Ecs 行）已装配——中止于阶段 2

    // 回滚仅步进已装配段（裁定锚④）：镜像 ctx = rows {0,1,2}（GamePlugins 行
    // 失败中 = 旗标未置）→ 回滚后全模块归零
    const ExitCode rollback =
        ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2}), ShutdownSource::Normal, false);
    CHECK(rollback == engine::app::kExitOk);
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());

    // EngineMain 面：装配失败 → 回滚关停（内部 g_assembly）+ ExitCode=3（详设
    // §5 行 1~3 收窄口径）
    const ExitCode rc = engine::app::EngineMain(MakeConfig(root));
    CHECK(rc == engine::app::kExitInitFailed);
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());
}

// ---- t04 插件：RegisterGameModule 静态注册表登记面（§8 插件行前置）-------------
TEST_CASE("静态注册表登记面", "[app][assembler]") {
    // t03 已消费空表面；本用例登记常驻插件替身（进程静态期承载零 delete——裁定
    // 锚⑤；后续用例依赖该注册表态，故障注入插件经开关位默认关防污染）
    EnsurePluginsRegistered();  // 用例自持登记（per-case 隔离进程兼容）
    CHECK(engine::app::detail::RegisteredModuleFactories().size() == 2);
}

// ---- t05 装配：阶段顺序矩阵（0~5 全序）+ Editor 裁剪态全链通过（§8 装配行）------
// 断言面：①装配成功 = 全部 present 行就绪（窗口票据/插件/ECS/Asset/Scene）；
// ②phaseAssembled 位次矩阵 = v1-frozen 装配序（裁定锚②③——缺席行恒 false，
// Finalize 行无装配动作步恒 false）；③阶段 2 插件回调编排序。
TEST_CASE("装配阶段顺序矩阵与Editor裁剪态全链", "[app][assembler]") {
    ResetObservation();
    SessionGuard guard;
    const auto root = MakeTempRoot("t05");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });

    EnsurePluginsRegistered();  // 用例自持登记（per-case 隔离进程兼容）

    EngineConfig cfg = MakeConfig(root);
    cfg.editorEnabled = false;  // Editor 裁剪态（§8：editorEnabled=false 全链通过）

    const auto assembly = RunAssemblyPhases(cfg);
    CHECK(assembly.IsOk());
    if (assembly.IsErr()) {
        guard.Add([]() {
            // 兜底回清（幂等关停面；常规路径不触达）——仅 present 行置旗标（缺席
            // 行旗标 = preSegment 越位执行 → §4.5 终止兜底，位次语义反证正确）
            (void)ExecuteShutdownSequence(
                CraftRollbackContext({0, 1, 2, 3, 4, 7}), ShutdownSource::Normal, false);
        });
        return;
    }
    const AssemblyContext ctx = assembly.value;
    guard.Add([ctx]() {
        CHECK(ExecuteShutdownSequence(ctx, ShutdownSource::Normal, false) ==
              engine::app::kExitOk);
    });

    // 阶段 0：平台壳窗口装配（Result 票据回读 + windowReady）
    CHECK(ctx.windowReady);
    CHECK(ctx.window.IsValid());

    // 阶段 2：插件注册（pluginRegistered + 工厂交付计数）
    CHECK(ctx.pluginRegistered);
    CHECK(ctx.pluginCount == 2u);

    // 阶段 1/3：模块就绪观测（ECS 就绪位 + Asset/Scene 双 Init 拒绝 = AlreadyInitialized
    // 语义证明——重复 Init 拒绝面本身即为「该行已装配」的公共观测载体）
    CHECK(engine::ecs::ECS::IsInitialized());
    CHECK(asset::AssetInit(asset::AssetConfig{}).IsErr());
    CHECK(scene::SceneInit(scene::SceneConfig{}).IsErr());
    //（上一行两处拒绝面 = engine::asset/engine::scene 门面 AlreadyInitialized 语义）

    // phaseAssembled 位次矩阵（裁定锚②③：v1-frozen 装配序；缺席行/无动作行恒 false）
    CHECK(ctx.phaseAssembled[0]);   // Core
    CHECK(ctx.phaseAssembled[1]);   // Profiler
    CHECK(ctx.phaseAssembled[2]);   // Ecs
    CHECK(ctx.phaseAssembled[3]);   // GamePlugins
    CHECK(ctx.phaseAssembled[4]);   // Asset
    CHECK_FALSE(ctx.phaseAssembled[5]);   // Renderer（缺席档位——位次不变步骤跳过）
    CHECK_FALSE(ctx.phaseAssembled[6]);   // Physics（缺席档位）
    CHECK(ctx.phaseAssembled[7]);   // Scene
    CHECK_FALSE(ctx.phaseAssembled[8]);   // Services（缺席档位）
    CHECK_FALSE(ctx.phaseAssembled[9]);   // Editor（GE_WITH_EDITOR 双门缺席 = 软降级）
    CHECK_FALSE(ctx.phaseAssembled[10]);  // Finalize（无装配动作特排行）

    // 阶段 2 编排序：逐工厂 RegisterComponents → RegisterSystems（声明登记序）
    REQUIRE(g_assemblyLog.size() == 4u);
    CHECK(g_assemblyLog[0] == "GoodA.RegisterComponents");
    CHECK(g_assemblyLog[1] == "GoodA.RegisterSystems");
    CHECK(g_assemblyLog[2] == "GoodB.RegisterComponents");
    CHECK(g_assemblyLog[3] == "GoodB.RegisterSystems");

    // 关停（guard 析构承载）：严格逆序 + 插件 OnShutdown 前置位（§4.3 例外①——
    // 先于模块段，插件间逆序于注册序）
}

TEST_CASE("关停逆序与插件OnShutdown前置位", "[app][assembler]") {
    ResetObservation();
    SessionGuard guard;
    const auto root = MakeTempRoot("t05b");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });
    EnsurePluginsRegistered();  // 用例自持登记（per-case 隔离进程兼容）

    const auto assembly = RunAssemblyPhases(MakeConfig(root));
    if (assembly.IsOk()) {
        // 插件 OnShutdown 前置位执行（关停序例外①）：逆注册序 GoodB → GoodA
        const ExitCode rc =
            ExecuteShutdownSequence(assembly.value, ShutdownSource::Normal, false);
        CHECK(rc == engine::app::kExitOk);
        REQUIRE(g_shutdownLog.size() == 2u);
        CHECK(g_shutdownLog[0] == "GoodB.OnShutdown");
        CHECK(g_shutdownLog[1] == "GoodA.OnShutdown");
        CHECK_FALSE(engine::ecs::ECS::IsInitialized());  // Ecs 行逆序回滚完成
    } else {
        // 单会话终态降档（裁定 B：整进程 decl 序下会话面被前置用例终结——语义
        // 正确面）：终态具名锚 + 立即回清（失败周期已重装配段）
        CHECK(assembly.error == 0x0001'0002u);
        INFO("会话面已被先置用例终结（整进程 decl 序）——关停逆序面归 per-case 主跑口径");
        (void)ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2, 3, 4, 7}),
                                      ShutdownSource::Normal, false);
        CHECK_FALSE(engine::ecs::ECS::IsInitialized());
    }
    ResetObservation();
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}

// ---- t06 装配：阶段 0 失败注入（窗口非法 = 无降级段，详设 §5 行 1）--------------
// 注入缝：CreatePlatformWindow 尺寸非法拒绝（core/platform §5 失败表）→ InitCore
// 步内逆序回滚（Core::Shutdown）→ 装配中止上抛。观测面：全模块归零 + 冷启可复。
TEST_CASE("阶段0失败注入窗口非法无降级", "[app][assembler]") {
    SessionGuard guard;
    const auto root = MakeTempRoot("t06");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });

    EngineConfig cfg = MakeConfig(root);
    cfg.windowDesc.width = 0;   // 平台窗口装配参数非法（core/platform §5）
    cfg.windowDesc.height = 0;
    EnsurePluginsRegistered();  // 用例自持登记（冷启复用轮需插件就绪）

    const auto assembly = RunAssemblyPhases(cfg);
    CHECK(assembly.IsErr());
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());  // 阶段 1 未触达 + 阶段 0 步内回滚

    // 冷启复用（进程级唯一引擎假设——失败装配不破坏会话面；整进程 decl 序降档 =
    // 终态具名锚，裁定 B 语义正确面）
    const auto retry = RunAssemblyPhases(MakeConfig(root));
    if (retry.IsOk()) {
        CHECK(retry.value.window.IsValid());
        CHECK(ExecuteShutdownSequence(retry.value, ShutdownSource::Normal, false) ==
              engine::app::kExitOk);
    } else {
        CHECK(retry.error == 0x0001'0002u);
        INFO("会话面已被先置用例终结（整进程 decl 序）——冷启复用降档为终态锚验证");
        (void)ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2, 3, 4, 7}),
                                      ShutdownSource::Normal, false);
    }
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());  // 回清/关停后归零（双模式）
}

// ---- t07 装配：阶段 2 失败注入（RegisterComponents 失败 = 无降级，详设 §5 行 5）--
TEST_CASE("阶段2失败注入RegisterComponents无降级", "[app][assembler]") {
    ResetObservation();
    SessionGuard guard;
    const auto root = MakeTempRoot("t07");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });
    EnsureFailurePluginsRegistered();  // 用例自持登记+开关位默认关（注册表防污染）
    g_injectComponentsFail = true;

    const auto assembly = RunAssemblyPhases(MakeConfig(root));
    CHECK(assembly.IsErr());
    CHECK(assembly.error == kTestComponentsFailCode);  // 插件失败码透传（详设 §5 行 5）
    CHECK(engine::ecs::ECS::IsInitialized());          // 阶段 1 已装配——中止于阶段 2

    // 回滚仅步进已装配段（裁定锚④）：rows {0,1,2}
    CHECK(ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2}),
                                  ShutdownSource::Normal,
                                  false) == engine::app::kExitOk);
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());
    g_injectComponentsFail = false;
}

// ---- t07b 退出码：读写集校验失败 → ExitCode=3（§8 退出码行）---------------------
// R-AP-3：读写集声明层校验归 RegisterSystem 注册链（kErrorEcsWriterSetIncomplete）
// ——阶段 2 中止同路 → EngineMain 回滚路径 → ExitCode=3（详设 §5 行 1~3 收窄）。
TEST_CASE("读写集校验失败退出码3", "[app][assembler]") {
    ResetObservation();
    SessionGuard guard;
    const auto root = MakeTempRoot("t07b");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });
    EnsureFailurePluginsRegistered();  // 用例自持登记+开关位默认关（注册表防污染）

    // 直驱面：错误码 = ECS 段 0x0004'0003 透传
    g_injectSystemsFail = true;
    const auto assembly = RunAssemblyPhases(MakeConfig(root));
    CHECK(assembly.IsErr());
    CHECK(assembly.error == engine::ecs::kErrorEcsWriterSetIncomplete);
    CHECK(ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2}),
                                  ShutdownSource::Normal,
                                  false) == engine::app::kExitOk);
    g_injectSystemsFail = false;

    // EngineMain 面：装配失败 → 回滚 + ExitCode=3
    g_injectSystemsFail = true;
    const ExitCode rc = engine::app::EngineMain(MakeConfig(root));
    CHECK(rc == engine::app::kExitInitFailed);
    g_injectSystemsFail = false;
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());
}

// ---- t08 装配：阶段 3 失败注入（C7 上抛 = 无内部降级，详设 §5 行 3）-------------
// 注入缝：Dev 档清单损坏上抛不覆盖（D-F2 口径：OpenManifest 非「缺失类」失败 →
// AttachDevManifest 上抛 → AssetInit 失败）→ 阶段 3 Asset 行失败。观测面：插件段
// 已装配（回滚含 OnShutdown 前置位）+ Scene 行未触达。
TEST_CASE("阶段3失败注入损坏清单上抛", "[app][assembler]") {
    ResetObservation();
    SessionGuard guard;
    const auto root = MakeTempRoot("t08");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });
    EnsurePluginsRegistered();  // 用例自持登记（per-case 隔离进程兼容）
    EngineConfig cfg = MakeConfig(root);
    WriteTextFile(root / "manifest.txt", "this is not a manifest\n");  // 覆写为损坏清单（非缺失——损坏/版本不支持上抛不合成，详设 §5 行 3）

    const auto assembly = RunAssemblyPhases(cfg);
    CHECK(assembly.IsErr());
    CHECK(engine::ecs::ECS::IsInitialized());  // 阶段 1/2 已装配——中止于阶段 3 Asset 行

    // 回滚仅步进已装配段（裁定锚④）：rows {0,1,2,3}——含插件 OnShutdown 前置位
    CHECK(ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2, 3}),
                                  ShutdownSource::Normal,
                                  false) == engine::app::kExitOk);
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());
    REQUIRE(g_shutdownLog.size() == 2u);  // 插件段已装配 → OnShutdown 前置位逆序执行
    CHECK(g_shutdownLog[0] == "GoodB.OnShutdown");
    CHECK(g_shutdownLog[1] == "GoodA.OnShutdown");
    ResetObservation();
}

// ---- t09 运行态移交：填充 → 移交 → 快照完整性（§8 运行态移交行）----------------
// 替身摘除后消费面重编排（头注锚③）：面① RunAssemblyPhases → APP-3 移交面镜像
// 构造 AppRuntimeState → 真实 RunMainLoop 单周期（APP-4 消费面 + shutdownRequest
// 唯一写面 + const 快照面不可变断言——S7 承载面）→ ExecuteShutdownSequence 关停
// 闭环；面② EngineMain 全链在该会话终结后收敛为 AlreadyInitialized 降档锚（回滚
// 路径零残留）。EngineMain 成功链移交面由 t10/t11/t12/t13 子进程与 t11 真实
// watchdog 通道继续承载。
TEST_CASE("运行态移交快照完整性", "[app][assembler]") {
    ResetObservation();
    SessionGuard guard;
    const auto root = MakeTempRoot("t09");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });

    EngineConfig cfg = MakeConfig(root);
    cfg.workerCount = 3;
    cfg.ioThreadQuota = 2;
    cfg.watchdogTimeouts.shutdownStepSeconds = 1.5;
    cfg.editorEnabled = true;  // 装配态：Editor 行缺席（软降级）→ editorActive=false
    EnsurePluginsRegistered();  // 用例自持登记（per-case 隔离进程兼容）

    // 面①：移交面镜像构造 → 真实 RunMainLoop 单周期（第 1 帧经接缝注入退出）
    AsmLoopProbe probe;
    probe.exitAfterFrames = 1;
    probe.exitSource = ShutdownSource::Normal;
    AsmProbeBind bind(probe);

    const auto assembly = RunAssemblyPhases(cfg);
    if (assembly.IsOk()) {
        const AssemblyContext ctx = assembly.value;

        engine::app::AppRuntimeState state{};
        state.workerCount = cfg.workerCount;                    // 配置面快照
        state.ioThreadQuota = cfg.ioThreadQuota;                // 配置面快照（C-ARB-6）
        state.watchdogTimeouts = cfg.watchdogTimeouts;          // APP-4 消费面快照
        state.editorEnabled = cfg.editorEnabled;                // EngineConfig 冻结值
        state.editorActive = false;                             // 阶段 4 软降级
        state.window = ctx.window;                              // 平台壳窗口票据移交
        state.coreReady = ctx.phaseAssembled[0];
        state.profilerReady = ctx.phaseAssembled[1];
        state.ecsReady = ctx.phaseAssembled[2];
        state.assetReady = ctx.phaseAssembled[4];
        state.sceneReady = ctx.phaseAssembled[7];

        CHECK(state.workerCount == 3u);
        CHECK(state.ioThreadQuota == 2u);
        CHECK(state.watchdogTimeouts.shutdownStepSeconds == 1.5);
        CHECK(state.editorEnabled);
        CHECK_FALSE(state.editorActive);
        CHECK(state.window.IsValid());
        CHECK(state.coreReady);
        CHECK(state.profilerReady);
        CHECK(state.ecsReady);
        CHECK(state.assetReady);
        CHECK(state.sceneReady);
        CHECK_FALSE(state.shutdownRequest.requested);   // 初始未请求（APP-4 唯一写者）

        engine::app::RunMainLoop(state);  // 单周期（DEF-3）；第 1 帧接缝注入退出
        CHECK(probe.frameCount == 1u);

        // shutdownRequest 单元 = APP-4 运行期唯一写面（APP3-T1 方案 A）：
        // 返回后 APP-3 acquire 读（release/acquire 返回序承接——详设 §4.3）
        CHECK(state.shutdownRequest.requested);
        CHECK(state.shutdownRequest.source == ShutdownSource::Normal);
        CHECK_FALSE(state.shutdownRequest.fatal);

        // 移交后装配态冻结只读（S7）：const 引用承载 + 快照面逐项不可变复核
        CHECK(state.window.IsValid());
        CHECK(state.coreReady);
        CHECK(state.ecsReady);
        CHECK(state.sceneReady);
        CHECK(state.watchdogTimeouts.shutdownStepSeconds == 1.5);

        // APP-3 关停闭环（来源经 shutdownRequest 单元读出 → ExitCode 映射）
        CHECK(ExecuteShutdownSequence(ctx, state.shutdownRequest.source,
                                      state.shutdownRequest.fatal) ==
              engine::app::kExitOk);
    } else {
        // 整进程 decl 序降档（裁定 B 语义正确面）：会话面被前置用例终结——降档锚
        // = EngineMain 回滚路径零残留（t03 per-case 断言面独立覆盖该路径）。
        // 直驱失败装配无内建回滚（EngineMain 才承载回滚）→ 失败尝试遗留的重初始
        // 化 Core 态须先显式收口，否则后续 EngineMain InitCore 触发双 Init KASSERT
        CHECK(assembly.error == 0x0001'0002u);
        core::Core::Shutdown();
        CHECK_FALSE(core::Core::IsInitialized());
        const ExitCode rc = engine::app::EngineMain(cfg);
        CHECK(rc == engine::app::kExitInitFailed);
        CHECK_FALSE(engine::ecs::ECS::IsInitialized());
        return;
    }

    // 面②：EngineMain 全链（会话已被面①终结 → 装配失败回滚 → ExitCode=3 降档锚）
    const ExitCode rc = engine::app::EngineMain(cfg);
    CHECK(rc == engine::app::kExitInitFailed);
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());
}

// ---- t10 退出码：EngineMain 用户退出三来源 → 1（§8 退出码行）--------------------
// 子进程用例（[.child]）：单来源用户退出验证（每来源独立进程——进程级会话面
// 单冷启口径，见 t13/DEF-3 注记）
TEST_CASE("child-user-exit", "[.][child]") {
    const char* mode = std::getenv("TW_CHILD_MODE");
    if (mode == nullptr || std::string(mode).rfind("userexit", 0) != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G2 直修 2026-12-03，test_mainloop_driver 先例同族）
        #endif
    }
    const int sourceIdx = std::atoi(mode + std::strlen("userexit"));  // 0/1/2
    const ShutdownSource sources[3] = {ShutdownSource::EditorRequestExit,
                                       ShutdownSource::WindowCloseRequested,
                                       ShutdownSource::PluginRequestExit};
    ResetObservation();
    EnsureCoreAssetsRoot();
    core::platform_detail::MarkCurrentThreadAsIO();
    EnsurePluginsRegistered();

    EngineConfig cfg{};
    cfg.logLevel = core::LogLevel::Error;
    const char* childRoot = std::getenv("TW_CHILD_ROOT");
    if (childRoot != nullptr) {
        std::error_code ec;
        std::filesystem::create_directories(childRoot, ec);
        WriteTextFile(std::filesystem::path(childRoot) / "manifest.txt",
                      "kasset-manifest v1\nformat 0x00020100\nversion 1\n");
        cfg.assetRoots.emplace_back(childRoot);
    }
    // 退出注入 = 真实通道（帧步缝第 1 帧注入 CollectExitRequest——APP-4 交付报告
    // 登记接缝；RunMainLoop 入口 ResetSessionState 后生效）
    AsmLoopProbe probe;
    probe.exitAfterFrames = 1;
    probe.exitSource = sources[sourceIdx];
    AsmProbeBind bind(probe);
    const ExitCode rc = engine::app::EngineMain(cfg);  // 冷启→移交→主循环→关停全程
    std::exit(rc == engine::app::kExitUserExit ? 0 : kChildExitNoHang);
}

// 子进程用例（[.child]）：完整冷启→真实 RunMainLoop 单周期→关停（t13 面② 泄漏验证抽样轮——
// 每轮独立进程 = 裁定 B 进程语义会话面承载；全程值域 ExitCode 断言）
TEST_CASE("child-full-cycle", "[.][child]") {
    const char* mode = std::getenv("TW_CHILD_MODE");
    if (mode == nullptr || std::string(mode) != "fullcycle") {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（int-audit-r1 G2 直修 2026-12-03，test_mainloop_driver 先例同族）
        #endif
    }
    ResetObservation();
    EnsureCoreAssetsRoot();
    core::platform_detail::MarkCurrentThreadAsIO();
    EnsurePluginsRegistered();

    EngineConfig cfg{};
    cfg.logLevel = core::LogLevel::Error;
    const char* childRoot = std::getenv("TW_CHILD_ROOT");
    if (childRoot != nullptr) {
        std::error_code ec;
        std::filesystem::create_directories(childRoot, ec);
        WriteTextFile(std::filesystem::path(childRoot) / "manifest.txt",
                      "kasset-manifest v1\nformat 0x00020100\nversion 1\n");
        cfg.assetRoots.emplace_back(childRoot);
    }
    // 退出注入 = 真实通道（帧步缝第 1 帧注入 Normal 来源 → rc==kExitOk 完整周期）
    AsmLoopProbe probe;
    probe.exitAfterFrames = 1;
    probe.exitSource = ShutdownSource::Normal;
    AsmProbeBind bind(probe);
    const ExitCode rc = engine::app::EngineMain(cfg);  // 完整周期（装配→移交→关停）
    std::exit(rc == engine::app::kExitOk ? 0 : kChildExitNoHang);
}

// ---- t10 退出码：EngineMain 用户退出三来源 → 1（§8 退出码行）--------------------
// 三来源各经独立子进程承载（冷启→移交→关停全程 + 进程级会话面单冷启口径——
// asset/scene 门面 Shutdown 终态契约下多冷启不可进程内编排，见 t13 注记）。
TEST_CASE("EngineMain用户退出三来源映射", "[app][assembler]") {
    for (int i = 0; i < 3; ++i) {
        const ChildOutcome child =
            RunChild("userexit" + std::to_string(i), "child-user-exit");
        REQUIRE(child.spawned);
        CHECK_FALSE(child.timedOut);
        CHECK_FALSE(child.signaled);
        CHECK(child.exitCode == 0);  // 子进程 rc==kExitUserExit → exit(0)
        std::error_code ec;
        std::filesystem::remove_all(child.childRoot, ec);
    }
}

// ---- t11 退出码：fatal（watchdog 超时置位）→ 3（§8 退出码行，详设 §4.2 第三位）--
TEST_CASE("EngineMainFatal映射退出码3", "[app][assembler]") {
    SessionGuard guard;
    const auto root = MakeTempRoot("t11");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });

    const EngineConfig cfg = MakeConfig(root);
    EnsurePluginsRegistered();  // 用例自持登记（per-case 隔离进程兼容）
    // fatal 注入 = watchdog 真实触发侧（APP-4 口径登记① + THR-R08 产帧超窗承接）：
    // 预算保持正常值（1.5s——同源预算亦为 APP-3 关停步骤看门狗消费面，趋零会令
    // 关停步骤被误判超时 ProcessTerminate 杀进程），经帧步缝第 1 帧主动超窗挂起
    //（2.0s > 1.5s 预算）→ 帧窗口监督超时 → FATAL Error 日志 + fatal 请求 →
    // APP-3 映射 ExitCode=3（关停步骤耗时 << 预算 → 优雅关停可观测）
    EngineConfig fatalCfg = cfg;
    fatalCfg.watchdogTimeouts.shutdownStepSeconds = 1.5;
    AsmLoopProbe probe;
    probe.exitSource = ShutdownSource::Normal;
    probe.onFrame = [](core::u64 frameNo) {
        if (frameNo == 1u) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2000));  // 超窗挂起
        }
    };
    AsmProbeBind bind(probe);
    const ExitCode rc = engine::app::EngineMain(fatalCfg);
    CHECK(rc == engine::app::kExitInitFailed);
    CHECK_FALSE(engine::ecs::ECS::IsInitialized());
}

// ---- t12 插件：缺失回调默认行为（OnUpdate 空实现）+ 装配器零消费点（P2-6）------
TEST_CASE("OnUpdate空实现与装配器零消费点", "[app][assembler]") {
    ResetObservation();
    SessionGuard guard;
    const auto root = MakeTempRoot("t12");
    CHECK_FALSE(root.empty());
    guard.Add([root]() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    });

    // 装配 → 真实 RunMainLoop 单周期 → 关停全程：OnUpdate 零调用（P2-6：OnUpdate
    // 归 APP-4 经帧步接缝调用，本构建档位无绑定者 → 槽空 = 帧步跳过；装配器零
    // 重复驱动）。退出经接缝第 1 帧注入（真实通道）
    EnsurePluginsRegistered();  // 用例自持登记（per-case 隔离进程兼容）
    AsmLoopProbe probe;
    probe.exitAfterFrames = 1;
    probe.exitSource = ShutdownSource::Normal;
    AsmProbeBind bind(probe);
    const ExitCode rc = engine::app::EngineMain(MakeConfig(root));
    if (rc == engine::app::kExitInitFailed) {
        // 单会话终态降档（裁定 B：整进程 decl 序下会话面被前置用例终结——语义
        // 正确面）：OnUpdate 零消费面归 per-case 主跑口径
        INFO("会话面已被先置用例终结（整进程 decl 序）——OnUpdate 面归 per-case 主跑口径");
        CHECK_FALSE(engine::ecs::ECS::IsInitialized());
        ResetObservation();
        return;
    }
    CHECK(rc == engine::app::kExitOk);
    CHECK_FALSE(g_onUpdateCalled);

    // 空实现默认行为：直驱调用无副作用可安全完成（ABI 面可调用性）
    g_moduleA.OnUpdate(core::FrameTime{});
    CHECK(g_onUpdateCalled);
    ResetObservation();
}

// ---- t13 关停：冷启关停泄漏验证 + 单会话终态拒绝锚（§8 关停行；[stress] v1.10）--
// DEF-3 仲裁裁定 B（主会话 2026-12-02）：asset/scene 门面生命周期 = 进程级单次
//（kShutdown 终态无重入——两簇 tested 冻结契约基线，FailInit 回卷可重试除外）；
// §8「1000 次冷启关停无泄漏」意图 = 关停路径泄漏/悬挂验证，引擎进程模型天然 =
// 每 run 一周期，进程语义下「千次冷启」= 千进程/千会话循环（详设勘误随跨簇对账
// 批登记，主会话承接）。双面等价承载：
// ① 单会话多装配尝试：第二周期 AssetInit AlreadyInitialized 具名拒绝锚（0x0001'0002
//    镜像）+ 失败路径回清零残留（RunAssemblyPhases 簿记重置面已验——DEF-2 收口）；
// ② 泄漏验证面：复用 [.child] 基建（fork+exec + TW_CHILD_MODE 守卫），子进程完整
//    冷启→真实 RunMainLoop 单周期→关停 ×N 抽样（裁定 B 预算内降档锚），父侧零孤儿零信号
//    ——「关停无泄漏」意图等价承载（子进程全程经值域 ExitCode 断言）。
TEST_CASE("冷启关停泄漏验证与单会话终态拒绝锚", "[stress][app][assembler]") {
    EnsureCoreAssetsRoot();
    core::platform_detail::MarkCurrentThreadAsIO();
    EnsurePluginsRegistered();

    // ---- 面 ① 单会话多装配尝试（终态契约具名拒绝锚）----------------------------
    {
        SessionGuard guard;
        const auto root = MakeTempRoot("t13a");
        CHECK_FALSE(root.empty());
        guard.Add([root]() {
            std::error_code ec;
            std::filesystem::remove_all(root, ec);
        });

        const auto first = RunAssemblyPhases(MakeConfig(root));
        if (first.IsOk()) {  // per-case 新进程会话面（主跑口径）
            CHECK(ExecuteShutdownSequence(first.value, ShutdownSource::Normal, false) ==
                  engine::app::kExitOk);
            const auto second = RunAssemblyPhases(MakeConfig(root));
            CHECK(second.IsErr());
            CHECK(second.error == 0x0001'0002u);  // AssetInit AlreadyInitialized 具名锚
            // 失败路径回清（已重装配段逆序关停；Asset 终态段具名日志 = 预期观测面）
            (void)ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2, 3, 4, 7}),
                                          ShutdownSource::Normal, false);
        } else {
            // 整进程声明序前置用例已终结会话（非主跑口径）——同一终态锚仍可验；
            // 失败周期已重装配段（Core/Profiler/ECS/插件）仍须回清（会话面守卫）
            CHECK(first.error == 0x0001'0002u);
            INFO("会话面已被先置用例终结（整进程声明序）——面①降级为终态锚验证");
            (void)ExecuteShutdownSequence(CraftRollbackContext({0, 1, 2, 3, 4, 7}),
                                          ShutdownSource::Normal, false);
        }
        CHECK_FALSE(engine::ecs::ECS::IsInitialized());  // 回清零残留
    }

    // ---- 面 ② 泄漏验证面（子进程完整周期 ×N 抽样，父侧记账）--------------------
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                              std::chrono::duration<double>(kChildCycleDeadlineSeconds));
    core::u32 completed = 0;
    for (core::u32 i = 0; i < kChildCycleSamples; ++i) {
        if (std::chrono::steady_clock::now() > deadline) {
            INFO("子进程抽样截止超限（完成 " + std::to_string(completed) + "/" +
                 std::to_string(kChildCycleSamples) + "）");
            CHECK(completed == kChildCycleSamples);  // 截止超限 = 显式失败（不静默降档）
            break;
        }
        const ChildOutcome child = RunChild("fullcycle", "child-full-cycle");
        REQUIRE(child.spawned);
        CHECK_FALSE(child.timedOut);
        CHECK_FALSE(child.signaled);   // 零孤儿零信号（waitpid 记账面）
        CHECK(child.exitCode == 0);    // 子进程完整周期 rc==kExitOk（值域断言）
        std::error_code ec;
        std::filesystem::remove_all(child.childRoot, ec);
        ++completed;
    }
    CHECK(completed == kChildCycleSamples);
}

// ---- t14 关停：子进程注入同步关停卡死 → 退出码 3 + 零后续析构（§8 关停行）------
// 子进程（[.child] child-shutdown-hang）内冷启装配 → 插件 OnShutdown 同步卡死 →
// watchdog 到期认领 → ProcessTerminate(3)（_exit 绕过 atexit/静态析构）→ 宿主
// 断言：退出码 3 + atexit 析构标记缺席（零后续析构——不跳过继续析构口径的进程级
// 兜底语义）。
TEST_CASE("子进程关停卡死退出码3与零后续析构", "[app][assembler]") {
    const ChildOutcome child = RunChild("hang", "child-shutdown-hang");
    REQUIRE(child.spawned);
    CHECK_FALSE(child.timedOut);
    CHECK_FALSE(child.signaled);        // ProcessTerminate = _exit(3)（非信号终止）
    CHECK(child.exitCode == 3);         // §4.5 进程级终止兜底退出码
    CHECK_FALSE(std::filesystem::exists(child.markerPath));  // 零后续析构（atexit 绕过）
    std::error_code ec;
    std::filesystem::remove_all(child.childRoot, ec);
    std::filesystem::remove(child.markerPath, ec);
}

// ---- t15 关停：迟到确认 → 到期认领 → 退出码 3（§8 关停行：到期与完成的并发面）--
// 子进程内 OnShutdown 于截止时刻（0.6s）之后 0.9s 返回并确认——§4.5：到期迟到确认
// 不得推进下一步（watchdog 复核单调时钟，截止时刻及之后按超时处理）→ 认领终止。
TEST_CASE("子进程迟到确认到期认领退出码3", "[app][assembler]") {
    const ChildOutcome child = RunChild("late", "child-shutdown-late-confirm");
    REQUIRE(child.spawned);
    CHECK_FALSE(child.timedOut);
    CHECK_FALSE(child.signaled);
    CHECK(child.exitCode == 3);
    CHECK_FALSE(std::filesystem::exists(child.markerPath));
    std::error_code ec;
    std::filesystem::remove_all(child.childRoot, ec);
    std::filesystem::remove(child.markerPath, ec);
}

// ---- t16 合规：App 编译单元无 RAHI 细节符号（§8 合规行）------------------------
// DEP-R04/R06/R07/R08 交集：src/app + include/app 全域（注释剥离后）零
// CreateDevice/DestroyDevice/Vulkan/Jolt/ImGui 原生符号。
TEST_CASE("合规App编译单元无RAHI细节符号", "[app][assembler]") {
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const auto files = CollectSources(root, {"include/app", "src/app"});
    CHECK_FALSE(files.empty());

    const auto hits = ScanBannedPatterns(files, {
        {"CreateDevice", false},
        {"DestroyDevice", false},
        {"vk", true},
        {"Vk", true},
        {"JPH::", false},
        {"ImGui::", false},
        {"ImVec", false},
        {"#include <vulkan", false},
        {"#include <Jolt", false},
        {"#include <imgui", false},
    });
    INFO("RAHI/物理/UI 细节符号泄漏：" + FormatHits(hits));
    CHECK(hits.empty());
}

// ---- t17 合规：GetNativeHandle 授权名单核对（§8 合规行）------------------------
// 授权名单 = [RAHI]（core/platform.hpp authorization_lists）——App 编译单元零引用。
TEST_CASE("合规GetNativeHandle授权名单核对", "[app][assembler]") {
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const auto files = CollectSources(root, {"include/app", "src/app"});
    CHECK_FALSE(files.empty());

    const auto hits = ScanBannedPatterns(files, {{"GetNativeHandle", false}});
    INFO("GetNativeHandle 越权引用（授权名单=[RAHI]）：" + FormatHits(hits));
    CHECK(hits.empty());
}

// ---- t18 合规：模块间私传指针扫描（internal 符号引用应为零，§8 合规行）----------
// 服务注入约束（只注入不编排——API-R05 通道③）：App 编译单元零跨模块 internal
// 命名空间引用（本模块自有 detail::RegisteredModuleFactories = 登记面合法例外，
// 不带模块限定前缀，不在扫描模式内）。
TEST_CASE("合规模块间Internal符号零引用", "[app][assembler]") {
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const auto files = CollectSources(root, {"include/app", "src/app"});
    CHECK_FALSE(files.empty());

    const auto hits = ScanBannedPatterns(files, {
        {"core::detail::", false},
        {"core::platform::detail::", false},
        {"ecs::detail::", false},
        {"asset::detail::", false},
        {"scene::detail::", false},
        {"rahi::detail::", false},
        {"profiler::detail::", false},
    });
    INFO("跨模块 internal 符号引用（私传指针面）：" + FormatHits(hits));
    CHECK(hits.empty());
}

// ---- t19 合规：平台条件编译宏零命中（§8 合规行扩展：DEP-R03 App 域）------------
// DEP-R03：平台条件编译仅限白名单目录（src/core/platform/、src/rahi/backends/）；
// src/app/ 编译单元（含 platform_entry 分平台编译单元）源码内零平台宏。
TEST_CASE("合规平台条件编译宏零命中", "[app][assembler]") {
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const auto files = CollectSources(root, {"src/app"});
    CHECK_FALSE(files.empty());

    const auto hits = ScanBannedPatterns(files, {
        {"#ifdef _WIN32", false},
        {"#ifdef __APPLE__", false},
        {"#ifdef __ANDROID__", false},
        {"#if defined(__linux__)", false},
    });
    INFO("平台条件编译宏越域（DEP-R03）：" + FormatHits(hits));
    CHECK(hits.empty());
}

// ---- t20 合规：engine_main.h / game_module_abi.h 唯一定义点扫描（§8 合规行）----
// 契约面全文唯一定义点（split_L1 v1.1 补正记录）：下列锚定文本在 include/ + src/
// 全域仅出现于指定文件（注释剥离面）。
TEST_CASE("合规契约头唯一全文定义点", "[app][assembler]") {
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const auto files = CollectSources(root, {"include", "src"});
    CHECK_FALSE(files.empty());

    struct AnchorSpec {
        std::string_view needle;
        std::vector<std::string> expected;
    };
    const std::vector<AnchorSpec> anchors = {
        {"class IGameModule {", {"include/app/game_module_abi.h"}},
        {"using ExitCode = int;", {"include/app/engine_main.h"}},
        // EngineConfig 锚带字段签名（core/runtime.hpp 另有同名 core::EngineConfig
        // 结构——模块级唯一定义点扫描限定 App 侧类型全文）
        {"struct EngineConfig {\n    WindowConfig windowDesc;",
         {"include/app/engine_config.h"}},
        {"struct WatchdogTimeouts {", {"include/app/engine_config.h"}},
        {"struct AppRuntimeState {", {"include/app/app_runtime_state.h"}},
        {"struct ShutdownRequest {", {"include/app/app_runtime_state.h"}},
        {"enum class ShutdownSource", {"include/app/app_runtime_state.h"}},
        {"void RunMainLoop(const AppRuntimeState& state);",
         {"include/app/app_runtime_state.h"}},
        {"ExitCode EngineMain(const EngineConfig& config) {", {"src/app/assembler.cpp"}},
    };

    for (const AnchorSpec& anchor : anchors) {
        std::vector<std::string> found;
        for (const auto& file : files) {
            std::string text = ReadAllText(file);
            // 换行归一化（CRLF/LF 兼容——跨行锚匹配前提）
            text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
            if (text.find(anchor.needle) != std::string::npos) {
                const auto rel = std::filesystem::relative(file, root).string();
                found.push_back(rel);
            }
        }
        std::sort(found.begin(), found.end());
        std::vector<std::string> expected = anchor.expected;
        std::sort(expected.begin(), expected.end());
        INFO("锚 [" + std::string(anchor.needle) + "]");
        CHECK(found == expected);
    }
}

}  // namespace
