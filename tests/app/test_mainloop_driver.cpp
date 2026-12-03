// =============================================================================
// App APP-4 主循环驱动器（mainloop_driver）· 单元测试（test_mainloop_driver.cpp）
// 依据：docs/app/mainloop_driver_detailed_design.md §8 单元测试清单（派发内联副本，
//       sha256 前 16 位 8e0031a5bfdbaf23）+ §2 对外公开 API 契约（bb97f440e45bc850）
// 被测面：契约头 include/app/app_runtime_state.h（RunMainLoop 声明唯一真值——
//       APP3-T4 方案 A）+ include/app/mainloop_driver.hpp（§2 消费面 + detail
//       ::BindPluginFrameStep 接缝）+ src/app/mainloop_driver.cpp（RunMainLoop
//       单周期实现）。磁盘现行头为唯一真值。
// harness 风格：同构 tests/app/test_assembler.cpp（4 空格缩进 / steady_clock 截止
//       纪律 / 每用例自持状态自建自毁 / CHECK 非中止形态）。
//
// ========================= 主会话注入裁定锚（测试设计依据） =====================
// ① DEF-3 单周期判例：RunMainLoop 单周期执行、禁重入；测试多周期经入口
//    ResetSessionState 会话自持（每用例自建自毁），非多周期语义假设。
// ② 每帧 14 步位次 §4.2 v1-frozen 锚定：缺席档位编译期跳过、位次不变（本构建
//    档位仅 [6][8][9] RunSystems / [10] OnUpdate 接缝 / [13] 场景轮询在链）。
// ③ shutdownRequest 唯一写面：const_cast 限定写 + release/acquire 返回序
//    （单写者单读者）——经后台线程置位 → 主循环 acquire 观测 → 返回后 APP-3 读
//    的全链断言承载。
// ④ AP-ARB-2 全挂起：focus_lost/gained 订阅 → 固定序列挂起/逆序恢复、挂起帧
//    空转不产帧、挂起中退出只入队恢复后处置。
// ⑤ 帧窗口监督 THR-R08 承接：产帧 > shutdownStepSeconds → FATAL 前缀 Error 日志
//    + fatal 请求（ExitCode=3 由 APP-3 映射）；挂起帧不监督。
// ⑥ detail::BindPluginFrameStep 叶内接缝（槽空 = 帧步跳过）——本 TU 全部帧级
//    注入（计数/退出/事件对）经该缝承载（替身先例同构）。
// 事件注入锚（⑤裁定：eventbus 无按名 accessor）：平台窗口事件注册序 id 1..4 与
//    typeTag 常量同序（kWindowEventSizeChanged=1 / FocusLost=2 / FocusGained=3 /
//    CloseRequested=4）——本 TU 焦点事件注入/订阅按该序锚定。
//
// ============================== 运行说明（强制） ==============================
// 1. 顺序约束 / 双口径（主跑口径 = per-case，已确立）：
//    ①逐用例（tools/run_test.sh <bin> --per-case，主闸门口径）：每用例独立进程，
//      §8 全量承载（进程级一次性静态不构成约束）；
//    ②整进程（默认声明序，参考口径）：RunMainLoop 依赖进程级一次性静态面——
//      平台窗口事件注册（platform g_windowEventsRegistered）、主循环生命周期订阅
//      （SubscribePlatformLifecycle static subscribed）均为进程一次，而 Core::Init
//      逐周期清空 eventbus 注册表——单进程仅首个主循环用例可安全驱动 RunMainLoop
//      （缺陷候选 C 同源，真实使用面 = 单进程单 Core 周期单 RunMainLoop，不触发）。
//      故本 TU 全部主循环用例带进程级门位（g_mainloopCycles）：整进程 decl 序下
//      仅首个用例执行，后续用例 SKIP（面覆盖归口径①——config_source BuiltFlag
//      进程一次语义整进程 SKIP 先例同构）。
//    每用例自持状态：用例内自建自毁（CoreSession/WindowGuard/ProbeBind RAII），
//    禁跨用例隐式依赖；断言一律 CHECK 非中止形态保证清理链路执行。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；主循环注入探针内置
//    steady_clock 截止时间（超时置失败标志后强制注入退出）；无无限阻塞等待；
//    任何 TIMEOUT 视为失败：
//      tools/run_test.sh ./test_mainloop_driver                # 整进程 60s
//      tools/run_test.sh ./test_mainloop_driver --per-case     # 逐用例 30s
// 3. 压力分档（v1.10）：[stress] 用例规模 = STRESS_SCALE（调试档千级），
//    -DSTRESS_FULL 切全量档；快闸门跑调试档，终局全闸门跑全量。
// 4. trap 段申报：本文件 trap/断言中止面承载 = 0（EXPECT_GUARDS = 0——不触碰
//    RunMainLoop 装配违约 KASSERT 中止路径，就绪前提全部由 RAII 会话保证）。
// 5. 合规扫描用例为文件文本扫描（注释剥离后匹配符号面）；要求工作目录或可上行
//    定位到项目根（include/app/mainloop_driver.hpp 锚）；定位失败 = 显式失败。
// 6. 二进制落位约束：EngineRoot = exe.parent_path().parent_path()（platform.cpp
//    InitPathsOnce）→ 二进制须置于两级目录（<repo>/bin/）。
//
// ============================ 编译命令（主会话执行） ===========================
// 派发契约命令（主会话闸门按此形态 + 补链 TU）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp \
//     tests/app/test_mainloop_driver.cpp -o test_mainloop_driver
// 补链实现 TU（被测叶 + assembler/config_source + 全 asset/core/scene/ecs/rahi
// 依赖闭包 + profiler；find 补链含 rahi backends null+vulkan——主会话代行）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/app/test_mainloop_driver.cpp \
//     src/app/mainloop_driver.cpp src/app/assembler.cpp src/app/config_source.cpp \
//     src/core/*.cpp src/core/*/*.cpp src/asset/*.cpp src/asset/*/*.cpp \
//     src/scene/*.cpp src/ecs/*.cpp src/rahi/*.cpp \
//     src/rahi/backends/null/*.cpp src/rahi/backends/vulkan/*.cpp \
//     src/profiler/*.cpp -o bin/test_mainloop_driver
//
// 主会话闸门（主会话代行）：
//   python3 tools/gate.py fast app/mainloop_driver   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full app/mainloop_driver   # 全闸门：DEBUG+RELEASE+trap 三态
//
// ================================ SKIP 清单 ===================================
// （§8 覆盖映射的不可承载项，逐条登记回传主会话）
// S1 挂起态帧空转（仅事件泵+退出判定）/ 挂起中 CloseRequested 恢复后处置：
//    本构建档位（macOS 虚拟后端）PumpWindowEvents 为空操作（无 OS 事件源），
//    跨线程 Publish 仅产帧 BeginFrame S0 派发（DispatchPending 唯一调用点 =
//    runtime BeginFrame）——挂起空转帧内不存在任何事件派发缝（产帧已停、无 S0、
//    泵无操作），恢复事件不可注入 → 挂起态主循环在本档位不可终止，进程内承载
//    必然 TIMEOUT。挂起→复产固定序列改经主线程同步事件对降档承载（用例
//    「挂起复产固定序列生效」）；空转/恢复后处置整链 SKIP。真实后端（Windows
//    WndProc 泵内同步 Publish）语义成立——归属 Core/platform 承载缺口观测项
//    （缺陷候选 B），非本叶实现缺陷。
// S2 PlayModeChanged 消费在 Scene SnapshotWorld 之后（快照先行口径）：
//    Editor 簇缺席档位无 PlayModeChanged 订阅/消费面（mainloop.cpp 口径登记③
//    同族）——快照先行时序无消费方可断言，SKIP；切换时序稳定面经焦点挂起/复产
//    对 ×N 降档承载（用例「PlayMode切换百次时序稳定降档承载」）。
// S3 回调 ≤16ms 违约打点（§8 合规行）：实现无 16ms 回调预算检测/打点承载面
//    （仅 shutdownStepSeconds 帧窗口监督——口径登记①），机制缺席 = 缺陷候选 A，
//    用例 SKIP 待返修（见 SKIP 用例「回调16ms违约打点」）。
//
// ============================== §8 覆盖映射 ===================================
// 正常：FrameTime 传播逐段断言 → tA（frameIndex/delta/timeScale/elapsedTime 逐段）
//       每帧序列顺序断言（与父详设 §2 主循环段全等）→ tA（RunSystems 三阶段 +
//       OnUpdate 接缝 + 场景轮询 + EndFrame + 帧尾泵 + ShouldClose + watchdog +
//       退出判定的运行时序 + 源码全序锚扫描双承载）
//       挂起→复产固定序列生效 → tH（主线程同步事件对 + ApplySuspension 幂等 +
//       AppSuspended/AppResumed 日志锚序 + 焦点订阅回调序）
// 边界：editorEnabled=false 裁剪态帧循环 → tG；挂起态帧空转 → S1 SKIP；
//       事件泵余量结转 → tF（方案 A 全排空：跨线程批量入队零丢失零残留 +
//       PumpWindowEvents 全排空调用点源码锚）；PlayMode 切换 100 次时序稳定 → tI
// 异常：三来源退出统一收集正确 → tB（EditorRequestExit 帧步缝 / PluginRequestExit
//       后台线程 / WindowCloseRequested 窗口票据 RequestClose 三生产面）；重复退出
//       请求幂等（首个来源生效）→ tC；watchdog 超时 → fatal 请求 → APP-3
//       ExitCode=3 → tD（真实触发侧 + ExecuteShutdownSequence 映射闭环）；挂起中
//       CloseRequested 恢复后处置 → S1 SKIP
// 时序：PlayModeChanged 在 Scene SnapshotWorld 之后 → S2 SKIP；shutdownRequest
//       置位后 APP-3 才观察（release/acquire 时序断言）→ tB（跨线程 release →
//       主循环 acquire 观测退出 → 返回后同线程读 shutdownRequest 全链）
// 并发：平台回调线程入队 vs 主线程消费无竞态 → tF（[Any] Publish 入队 → S0 主线程
//       派发：零丢失/严格保序/全排空）；退出请求多来源同时到达（并发置位互斥）
//       → tE [stress]（8 生产者 × STRESS_SCALE 轮 CAS 互斥）；单线程主循环断言
//       （帧内全部 [Game]）→ tA（帧步/ECS 系统/订阅回调 thread::id 全等断言）
// 合规：RAHI 符号零引用（挂起/复产经 Renderer 公共接口扫描）→ tK；任何模块
//       Shutdown 方法零直调 → tK；engine_config.h 零 include（无 APP-4→APP-2 边）
//       → tK；稳态 0 堆分配打点（MEM-R05）→ tJ（MemQueryStats 全 Tag 存活计数
//       双快照零增量）；回调 ≤16ms 违约打点 → S3 SKIP（缺陷候选 A）
//
// =============================== 缺陷候选 =====================================
// A. 回调 ≤16ms 违约打点无实现承载：详设 §8 合规行「回调 ≤16ms 违约打点」在
//    mainloop_driver.cpp 全文无对应检测/打点机制（仅 watchdogTimeouts.
//    shutdownStepSeconds 帧窗口监督——口径登记①）；契约条款与实现不一致，提请
//    module-implementer 返修或主会话裁定契约口径收窄。
// B.（观测项，归属对账批裁定）挂起恢复事件派发缝缺失：挂起空转帧仅「事件泵 +
//    退出判定」，而虚拟后端 PumpWindowEvents 为空操作、跨线程 Publish 仅产帧
//    BeginFrame S0 派发 → 挂起态在本档位不可恢复/不可终止；真实平台后端经泵内
//    同步 Publish 语义成立。提请 Core/platform 评估虚拟后端事件源或泵内派发缝。
// C.（观测项，归属对账批裁定）进程级一次性静态与 Core 生命周期不同步：
//    SubscribePlatformLifecycle 的 static subscribed 与 platform 的窗口事件注册
//    一次性静态在 Core::Init 逐周期清空 eventbus 注册表后不重同步——跨 Core
//    生命周期重启的第二次 RunMainLoop 周期订阅 id 失效（订阅被跳过）。真实使用
//    面（单进程单周期）不触发；测试整进程口径受此约束（见运行说明 1②）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include "app/app_runtime_state.h"
#include "app/assembler.hpp"
#include "app/mainloop_driver.hpp"

#include "core/base_types.hpp"
#include "core/eventbus.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"
#include "core/runtime.hpp"
#include "ecs/ecs.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <poll.h>
#include <unistd.h>

namespace {

// 模块命名空间别名（测试 TU 私域；禁 using namespace 注入——限定扩展陷阱先例）
namespace core = engine::core;
namespace ecs = engine::ecs;
namespace app = engine::app;

using app::AppRuntimeState;
using app::AssemblyContext;
using app::ExecuteShutdownSequence;
using app::ShutdownSource;

// ---- 压力分档常量（v1.10：调试档千级；-DSTRESS_FULL 切全量档）------------------
#ifdef STRESS_FULL
inline constexpr core::u32 STRESS_SCALE = 2000;
inline constexpr core::u64 kPlayModeToggles = 1000;
#else
inline constexpr core::u32 STRESS_SCALE = 1000;
inline constexpr core::u64 kPlayModeToggles = 100;
#endif

// ---- 进程级主循环门位（运行说明 1②：整进程 decl 序仅首个主循环用例执行）--------
core::u64 g_mainloopCycles = 0;

// ============================ 测试基建（RAII 自持）==============================

// Core 会话守卫：构造期按需 Init（幂等防双 Init DEBUG 断言），析构期一律 Shutdown
//（幂等安全；jobs worker joinable std::thread 静态析构 terminate 面 → 每用例显式
// 收口为强制口径，进程退出永不停留于活 Core 态）。
class CoreSession {
public:
    explicit CoreSession(core::LogLevel level = core::LogLevel::Error) {
        core::EngineConfig cfg{};
        cfg.logLevel = level;
        if (!core::Core::IsInitialized()) {
            const core::Result<void> r = core::Core::Init(cfg);
            CHECK(r.IsOk());
        }
        ready_ = core::Core::IsInitialized();
    }
    ~CoreSession() { core::Core::Shutdown(); }

    [[nodiscard]] bool ready() const { return ready_; }

private:
    bool ready_ = false;
};

// 平台窗口票据守卫（用例自建自毁；每用例独立票据——RunMainLoop 就绪前提）。
class WindowGuard {
public:
    WindowGuard() {
        core::WindowDesc desc{};
        const core::Result<core::PlatformWindow> r = core::CreatePlatformWindow(desc);
        if (r.IsOk()) {
            window_ = r.value;
            ok_ = true;
        }
    }
    ~WindowGuard() {
        if (ok_) {
            (void)core::DestroyPlatformWindow(window_);
        }
    }
    WindowGuard(const WindowGuard&) = delete;
    WindowGuard& operator=(const WindowGuard&) = delete;

    [[nodiscard]] bool ok() const { return ok_; }
    [[nodiscard]] core::PlatformWindow get() const { return window_; }

private:
    core::PlatformWindow window_{};
    bool ok_ = false;
};

// ---- 帧步注入探针（detail::BindPluginFrameStep 接缝承载——裁定锚⑥）-------------
// PluginFrameStepFn = 裸函数指针（零捕获）→ 活跃探针经文件级指针分发。
// 内置 steady_clock 截止时间（超时置失败标志后强制注入退出——时间限制纪律）。
struct MlFrameProbe {
    static constexpr std::size_t kMaxRecordedFrames = 4096;

    std::vector<core::FrameTime> frames;   // 仅前 kMaxRecordedFrames 帧记录（[Game]）
    core::u64 frameCount = 0;              // 全量帧计数（含超限帧）
    core::u64 exitAfterFrames = 0;         // 0 = 不经帧数注入退出
    ShutdownSource exitSource = ShutdownSource::Normal;
    std::function<void(core::u64)> onFrame;  // 每帧注入动作（可空）
    double deadlineSeconds = 0.0;          // 0 = 未武装；>0 = 绝对截止（NowSeconds 基）
    bool deadlineBreached = false;

    MlFrameProbe() { frames.reserve(512); }  // MEM-R05 测量面：闭环内零 vector 增长

    void ArmDeadline(double seconds) { deadlineSeconds = core::NowSeconds() + seconds; }

    void Step(const core::FrameTime& ft) {
        ++frameCount;
        if (frames.size() < kMaxRecordedFrames) {
            frames.push_back(ft);
        }
        if (onFrame) {
            onFrame(frameCount);
        }
        if (deadlineSeconds > 0.0 && core::NowSeconds() > deadlineSeconds) {
            deadlineBreached = true;
            app::CollectExitRequest(exitSource);
            return;
        }
        if (exitAfterFrames != 0 && frameCount >= exitAfterFrames) {
            app::CollectExitRequest(exitSource);
        }
    }
};

MlFrameProbe* g_activeProbe = nullptr;

void MlFrameStepTrampoline(const core::FrameTime& ft) {
    if (g_activeProbe != nullptr) {
        g_activeProbe->Step(ft);
    }
}

// 接缝绑定守卫：构造绑定、析构复位为空槽（槽空 = 帧步跳过——APP-4 契约形态）。
class ProbeBind {
public:
    explicit ProbeBind(MlFrameProbe& probe) : probe_(&probe) {
        g_activeProbe = probe_;
        app::detail::BindPluginFrameStep(&MlFrameStepTrampoline);
    }
    ~ProbeBind() {
        app::detail::BindPluginFrameStep(nullptr);
        g_activeProbe = nullptr;
    }
    ProbeBind(const ProbeBind&) = delete;
    ProbeBind& operator=(const ProbeBind&) = delete;

private:
    MlFrameProbe* probe_;
};

// 主循环单周期驱动（DEF-3 判例：单周期执行；门位记账——运行说明 1②）。
void RunMainloopCycle(const AppRuntimeState& state) {
    ++g_mainloopCycles;
    app::RunMainLoop(state);
}

// ---- 运行态构造（APP-3 移交面镜像——app_runtime_state.h §3 字段组）--------------
AppRuntimeState MakeLoopState(const core::PlatformWindow& window,
                              double shutdownStepSeconds = 5.0) {
    AppRuntimeState state{};
    state.window = window;
    state.coreReady = true;
    state.watchdogTimeouts.shutdownStepSeconds = shutdownStepSeconds;
    // editorEnabled/editorActive/ecsReady/sceneReady/profilerReady 按用例覆写
    return state;
}

// ---- 焦点事件注入与订阅序锚（⑤裁定：typeTag 常量序 id 1..4）--------------------
void PublishFocusEvent(core::u16 typeTag) {
    core::Event ev{};
    ev.id = static_cast<core::EventId>(typeTag);
    ev.typeTag = typeTag;
    core::Publish(ev);  // 主线程 Publish = 同步广播立即派发（eventbus §2.3）
}

std::vector<core::u16> g_focusTags;            // 焦点事件到达序（typeTag）
std::vector<std::thread::id> g_focusThreads;   // 焦点回调执行线程（[Game] 断言面）

void SubscribeFocusRecorders() {
    g_focusTags.clear();
    g_focusThreads.clear();
    const core::EventId lostId = static_cast<core::EventId>(core::kWindowEventFocusLost);
    const core::EventId gainedId = static_cast<core::EventId>(core::kWindowEventFocusGained);
    (void)core::Subscribe(lostId, [](const core::Event& ev) {
        g_focusTags.push_back(ev.typeTag);
        g_focusThreads.push_back(std::this_thread::get_id());
    });
    (void)core::Subscribe(gainedId, [](const core::Event& ev) {
        g_focusTags.push_back(ev.typeTag);
        g_focusThreads.push_back(std::this_thread::get_id());
    });
}

// ---- stdout 日志捕获（ApplySuspension Info 锚 = 挂起序列唯一外部可观测面；-----
// ---- base_types EmitLine：Info 走 stdout 逐条 flush——fd 级重定向 + 限时读端）--
class StdoutCapture {
public:
    StdoutCapture() {
        std::fflush(nullptr);
        if (::pipe(fds_) != 0) {
            failed_ = true;
            return;
        }
        saved_ = ::dup(STDOUT_FILENO);
        if (saved_ < 0) {
            failed_ = true;
            return;
        }
        ::dup2(fds_[1], STDOUT_FILENO);
        ::close(fds_[1]);  // 写端经 fd1 承活；Stop 恢复 dup2 时闭合 → 读端 EOF
        fds_[1] = -1;
        reader_ = std::thread([this] {
            const auto deadline = std::chrono::steady_clock::now() +
                                  std::chrono::seconds(15);
            char buf[4096];
            for (;;) {
                if (std::chrono::steady_clock::now() > deadline) {
                    timedOut_ = true;
                    break;
                }
                ::pollfd p{fds_[0], POLLIN, 0};
                const int pr = ::poll(&p, 1, 200);
                if (pr < 0) {
                    break;
                }
                if (pr == 0) {
                    continue;
                }
                const ssize_t n = ::read(fds_[0], buf, sizeof(buf));
                if (n <= 0) {
                    break;  // EOF（写端闭合）
                }
                text_.append(buf, static_cast<std::size_t>(n));
            }
        });
    }
    ~StdoutCapture() { Stop(); }
    StdoutCapture(const StdoutCapture&) = delete;
    StdoutCapture& operator=(const StdoutCapture&) = delete;

    void Stop() {
        if (stopped_) {
            return;
        }
        stopped_ = true;
        std::fflush(nullptr);
        if (saved_ >= 0) {
            ::dup2(saved_, STDOUT_FILENO);  // 恢复 + 闭合管道写端
            ::close(saved_);
            saved_ = -1;
        }
        if (reader_.joinable()) {
            reader_.join();
        }
        if (fds_[0] >= 0) {
            ::close(fds_[0]);
            fds_[0] = -1;
        }
    }

    [[nodiscard]] bool failed() const { return failed_; }
    [[nodiscard]] bool timedOut() const { return timedOut_; }
    [[nodiscard]] const std::string& text() const { return text_; }

private:
    int fds_[2] = {-1, -1};
    int saved_ = -1;
    std::thread reader_;
    std::string text_;
    bool failed_ = false;
    bool timedOut_ = false;
    bool stopped_ = false;
};

std::size_t CountOccurrences(const std::string& text, std::string_view needle) {
    std::size_t count = 0;
    for (std::size_t pos = text.find(needle); pos != std::string::npos;
         pos = text.find(needle, pos + 1)) {
        ++count;
    }
    return count;
}

// 交替序对计数（a 先于 b 逐对交替出现次数——挂起/复产序列稳定性断言面）。
std::size_t CountOrderedPairs(const std::string& text, std::string_view a,
                              std::string_view b) {
    std::size_t pairs = 0;
    std::size_t pos = 0;
    for (;;) {
        const std::size_t pa = text.find(a, pos);
        if (pa == std::string::npos) {
            break;
        }
        const std::size_t pb = text.find(b, pa + a.size());
        if (pb == std::string::npos) {
            break;
        }
        ++pairs;
        pos = pb + b.size();
    }
    return pairs;
}

// ============================ 合规扫描基建 ======================================

// 注释剥离（// 行注释 + /* */ 块注释；字符串字面量保护——合规符号扫描以代码面
// 为准，注释提及不算引用——assembler.cpp 头注提及 RAHI 先例同构）。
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

std::filesystem::path FindProjectRoot() {
    std::error_code ec;
    auto dir = std::filesystem::current_path(ec);
    if (ec) {
        return {};
    }
    for (int depth = 0; depth < 8; ++depth) {
        if (std::filesystem::exists(dir / "include" / "app" / "mainloop_driver.hpp", ec)) {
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

// ============================ 序列观测（tA 用例承载）============================

// ECS 序列记录（[Game] 单线程写——RunSystems 与帧步均主线程）。
std::vector<std::string> g_seqLog;
std::vector<std::thread::id> g_seqThreads;

// ComponentTraits 显式特化（须落于 enclosing ecs 的命名空间——匿名命名空间内
// 直接展开宏/重开会落假命名空间致特化非法，故经全局域临时闭/开承载）
}  // namespace

struct MlSeqTag {
    core::u32 value = 0;
};

namespace engine::ecs {
template <>
struct ComponentTraits<MlSeqTag> {
    static constexpr ComponentId kId = detail::Fnv1a16("MlSeqTag");
};
}  // namespace engine::ecs

namespace {

void MlSeqPreUpdate(ecs::WorldView, ecs::QueryView, const core::FrameTime& ft) {
    g_seqLog.push_back("Pre:" + std::to_string(ft.frameIndex));
    g_seqThreads.push_back(std::this_thread::get_id());
}
void MlSeqPostUpdate(ecs::WorldView, ecs::QueryView, const core::FrameTime& ft) {
    g_seqLog.push_back("Post:" + std::to_string(ft.frameIndex));
    g_seqThreads.push_back(std::this_thread::get_id());
}
void MlSeqPreRenderUpdate(ecs::WorldView, ecs::QueryView, const core::FrameTime& ft) {
    g_seqLog.push_back("PreRender:" + std::to_string(ft.frameIndex));
    g_seqThreads.push_back(std::this_thread::get_id());
}

// ================================ §8 用例 ========================================

// ---- tA 正常：FrameTime 传播逐段断言 + 每帧序列顺序断言 + 单线程主循环断言 ------
// §8 正常行（FrameTime 传播 / 每帧序列全等）+ 并发行（单线程主循环）。
TEST_CASE("主循环FrameTime传播与每帧序列顺序全等", "[app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP(); // 运行说明 1②：整进程 decl 序仅首个主循环用例执行（进程级一次性静态）
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());

    // ECS 会话（仅本用例：组件/查询/系统注册初始化窗口；用例末显式收口）
    REQUIRE(ecs::ECS::Init().IsOk());
    ecs::World& world = ecs::ECS::GetWorld();

    const core::Result<ecs::ComponentId> comp = ecs::RegisterComponent<MlSeqTag>("MlSeqTag");
    REQUIRE(comp.IsOk());
    static const ecs::ComponentId kRead[1] = {comp.value};

    ecs::QueryDesc qdesc{};
    qdesc.read = ecs::Span<const ecs::ComponentId>{kRead, 1};
    const core::Result<ecs::QueryId> query = world.RegisterQuery(qdesc);
    REQUIRE(query.IsOk());

    ecs::SystemDecl decl{};
    decl.read = ecs::Span<const ecs::ComponentId>{kRead, 1};

    ecs::SystemDesc preDesc{};
    preDesc.name = "ml.pre";
    preDesc.query = query.value;
    preDesc.decl = decl;
    preDesc.stage = ecs::SystemStage::PrePhysics;
    preDesc.update = &MlSeqPreUpdate;
    REQUIRE(world.RegisterSystem(preDesc).IsOk());

    ecs::SystemDesc postDesc{};
    postDesc.name = "ml.post";
    postDesc.query = query.value;
    postDesc.decl = decl;
    postDesc.stage = ecs::SystemStage::PostPhysics;
    postDesc.update = &MlSeqPostUpdate;
    REQUIRE(world.RegisterSystem(postDesc).IsOk());

    ecs::SystemDesc prerenderDesc{};
    prerenderDesc.name = "ml.prerender";
    prerenderDesc.query = query.value;
    prerenderDesc.decl = decl;
    prerenderDesc.stage = ecs::SystemStage::PreRender;
    prerenderDesc.update = &MlSeqPreRenderUpdate;
    REQUIRE(world.RegisterSystem(prerenderDesc).IsOk());

    const ecs::Entity entity = world.Create();
    REQUIRE(world.IsAlive(entity));
    REQUIRE(world.Add(entity, MlSeqTag{}) == core::kErrorOk);

    // 帧尾泵 → 下帧 S0 消费位次锚：跨线程 Publish 一条自定义事件（join 先行 =
    // release/acquire 确定性），帧 1 BeginFrame S0 派发先于全部帧步。
    const core::EventId seqEvtId = core::RegisterEvent("appmainloop.seq.evt");
    (void)core::Subscribe(seqEvtId, [](const core::Event&) {
        g_seqLog.push_back("S0Event");
        g_seqThreads.push_back(std::this_thread::get_id());
    });
    {
        const core::EventId publishedId = seqEvtId;
        std::thread publisher([publishedId] {
            core::Event ev{};
            ev.id = publishedId;
            core::Publish(ev);  // 非主线程 → MPSC 入队（THR-R02）
        });
        publisher.join();
    }

    g_seqLog.clear();
    g_seqThreads.clear();
    SubscribeFocusRecorders();

    MlFrameProbe probe;
    probe.exitAfterFrames = 3;
    probe.exitSource = ShutdownSource::Normal;
    probe.onFrame = [](core::u64 frameNo) {
        g_seqLog.push_back("OnUpdate:" + std::to_string(frameNo));
        g_seqThreads.push_back(std::this_thread::get_id());
    };
    probe.ArmDeadline(20.0);
    ProbeBind bind(probe);

    AppRuntimeState state = MakeLoopState(win.get());
    state.ecsReady = true;  // [6][8][9] RunSystems 三阶段在链
    RunMainloopCycle(state);

    CHECK_FALSE(probe.deadlineBreached);
    REQUIRE(probe.frameCount == 3u);
    REQUIRE(probe.frames.size() == 3u);

    // ---- FrameTime 传播逐段断言（v1-frozen 布局；frameIndex 自 1 起逐帧递增）----
    for (std::size_t i = 0; i < probe.frames.size(); ++i) {
        const core::FrameTime& ft = probe.frames[i];
        CHECK(ft.frameIndex == i + 1u);
        CHECK(ft.deltaSeconds > 0.0);
        CHECK(ft.deltaSeconds < 1.0);
        CHECK(ft.unscaledDelta == ft.deltaSeconds);  // timeScale = 1 → 缩放同源
        CHECK(ft.timeScale == 1.0f);
    }
    CHECK(probe.frames[0].elapsedTime > 0.0);
    CHECK(probe.frames[1].elapsedTime >= probe.frames[0].elapsedTime);  // 单调不减
    CHECK(probe.frames[2].elapsedTime >= probe.frames[1].elapsedTime);

    // ---- 每帧序列顺序断言（§4.2 位次：S0 → [6]Pre → [8]Post → [9]PreRender →
    //      [10]OnUpdate；帧尾泵（虚拟后端无事件源）→ 下帧 S0）--------------------
    REQUIRE(g_seqLog.size() == 13u);  // 1 S0Event + 3 帧 × 4 步
    CHECK(g_seqLog[0] == "S0Event");
    const char* expected[] = {
        "Pre:1", "Post:1", "PreRender:1", "OnUpdate:1",
        "Pre:2", "Post:2", "PreRender:2", "OnUpdate:2",
        "Pre:3", "Post:3", "PreRender:3", "OnUpdate:3",
    };
    for (std::size_t i = 0; i < 12u; ++i) {
        CHECK(g_seqLog[1 + i] == expected[i]);
    }

    // ---- 单线程主循环断言（帧内全部 [Game]：帧步/三阶段系统/S0 订阅回调同线程）--
    REQUIRE(g_seqThreads.size() == g_seqLog.size());
    const auto mainThread = std::this_thread::get_id();
    for (const auto tid : g_seqThreads) {
        CHECK(tid == mainThread);
    }
    CHECK(g_focusTags.empty());  // 无焦点注入 → 零生命周期派发

    // ---- 每帧序列源码全序锚（§4.2 v1-frozen 位次文档化面——运行时不可注入段的
    //      扫描承载：EndFrame → PumpPlatformEvents → ShouldClose → watchdog →
    //      退出判定；场景轮询 [13] 于 OnUpdate 之后、EndFrame 之前）--------------
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const std::string stripped = StripComments(ReadAllText(root / "src" / "app" /
                                                           "mainloop_driver.cpp"));
    REQUIRE_FALSE(stripped.empty());
    const std::string_view orderAnchors[] = {
        "RunSystems(ecs::SystemStage::PrePhysics",
        "RunSystems(ecs::SystemStage::PostPhysics",
        "RunSystems(ecs::SystemStage::PreRender",
        "g_pluginFrameStep(",
        "scene::GetTransitionState()",
        "core::Core::EndFrame();",
        "PumpPlatformEvents();",
        "state.window.ShouldClose()",
        "CheckFrameWatchdog(state)",
        "TakePendingExit(",
    };
    std::size_t prevPos = 0;
    for (const auto anchor : orderAnchors) {
        const std::size_t pos = stripped.find(anchor, prevPos);
        INFO("序列锚 [" + std::string(anchor) + "] 位次校验");
        CHECK(pos != std::string::npos);
        if (pos == std::string::npos) {
            break;
        }
        CHECK(pos >= prevPos);
        prevPos = pos + 1;
    }

    ecs::ECS::Shutdown();
}

// ---- tB 异常/时序：三来源退出统一收集正确 + release/acquire 时序断言 -------------
// 三生产面：EditorRequestExit = 帧步缝 CollectExitRequest；PluginRequestExit =
// 后台线程 [Any] CollectExitRequest（release → 主循环 acquire 观测）；窗口关闭 =
// 窗口票据 RequestClose（帧尾泵后 ShouldClose 读面）。收集结果经 shutdownRequest
// 单元 + APP-3 映射闭环断言（用户来源 → ExitCode 1）。
TEST_CASE("三来源退出统一收集与release-acquire时序", "[app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());
    const AssemblyContext emptyCtx{};

    // ① EditorRequestExit：帧步缝注入（帧数注入面）
    {
        MlFrameProbe probe;
        probe.exitAfterFrames = 1;
        probe.exitSource = ShutdownSource::EditorRequestExit;
        probe.ArmDeadline(10.0);
        ProbeBind bind(probe);
        AppRuntimeState state = MakeLoopState(win.get());
        RunMainloopCycle(state);
        CHECK_FALSE(probe.deadlineBreached);
        CHECK(probe.frameCount == 1u);
        CHECK(state.shutdownRequest.requested);
        CHECK(state.shutdownRequest.source == ShutdownSource::EditorRequestExit);
        CHECK_FALSE(state.shutdownRequest.fatal);
        CHECK(ExecuteShutdownSequence(emptyCtx, state.shutdownRequest.source,
                                      state.shutdownRequest.fatal) ==
              app::kExitUserExit);
    }

    // ② PluginRequestExit：后台线程置位（[Any]）→ release/acquire 跨线程可见性；
    //    置位后 APP-3 才观察（RunMainLoop 返回后同线程读 shutdownRequest——
    //    返回序承接 = 详设 §4.3 单写者单读者口径）。
    {
        MlFrameProbe probe;
        probe.exitSource = ShutdownSource::Normal;
        probe.ArmDeadline(10.0);
        ProbeBind bind(probe);
        // 先入循环再置位（RunMainLoop 入口 ResetSessionState 清零退出标志——置位
        // 须发生在循环运行期）：producer 延时 2ms，主循环空转帧等待跨线程标志
        std::thread producer([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            app::CollectExitRequest(ShutdownSource::PluginRequestExit);
        });
        AppRuntimeState state = MakeLoopState(win.get());
        RunMainloopCycle(state);
        producer.join();
        CHECK_FALSE(probe.deadlineBreached);
        CHECK(probe.frameCount >= 1u);
        CHECK(state.shutdownRequest.requested);
        CHECK(state.shutdownRequest.source == ShutdownSource::PluginRequestExit);
        CHECK_FALSE(state.shutdownRequest.fatal);
        CHECK(ExecuteShutdownSequence(emptyCtx, state.shutdownRequest.source,
                                      state.shutdownRequest.fatal) ==
              app::kExitUserExit);
    }

    // ③ WindowCloseRequested：窗口票据 RequestClose 生产面（须置于末位——
    //    closeRequested 票据态持久，会污染后续周期的 ShouldClose 读面）。
    {
        MlFrameProbe probe;
        probe.exitSource = ShutdownSource::Normal;
        probe.ArmDeadline(10.0);
        probe.onFrame = [&win](core::u64 frameNo) {
            if (frameNo == 2u) {
                win.get().RequestClose();  // [Game] 主线程帧步内同步置位 + 发布
            }
        };
        ProbeBind bind(probe);
        AppRuntimeState state = MakeLoopState(win.get());
        RunMainloopCycle(state);
        CHECK_FALSE(probe.deadlineBreached);
        CHECK(probe.frameCount == 2u);
        CHECK(state.shutdownRequest.requested);
        CHECK(state.shutdownRequest.source == ShutdownSource::WindowCloseRequested);
        CHECK_FALSE(state.shutdownRequest.fatal);
        CHECK(ExecuteShutdownSequence(emptyCtx, state.shutdownRequest.source,
                                      state.shutdownRequest.fatal) ==
              app::kExitUserExit);
    }
}

// ---- tC 异常：重复退出请求幂等（首个来源生效，无重入副作用）----------------------
TEST_CASE("重复退出请求幂等首个来源生效", "[app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());

    // 同帧三来源依次收集：首个（EditorRequestExit）生效，其余幂等忽略 →
    // 帧边界一次性处置退出，shutdownRequest 单元仅承载首来源。
    MlFrameProbe probe;
    probe.exitSource = ShutdownSource::Normal;
    probe.ArmDeadline(10.0);
    probe.onFrame = [](core::u64 frameNo) {
        if (frameNo == 1u) {
            app::CollectExitRequest(ShutdownSource::EditorRequestExit);
            app::CollectExitRequest(ShutdownSource::PluginRequestExit);
            app::CollectExitRequest(ShutdownSource::WindowCloseRequested);
        }
    };
    ProbeBind bind(probe);

    AppRuntimeState state = MakeLoopState(win.get());
    RunMainloopCycle(state);

    CHECK_FALSE(probe.deadlineBreached);
    CHECK(probe.frameCount == 1u);  // 帧边界处置：首帧退出（幂等无重入副作用）
    CHECK(state.shutdownRequest.requested);
    CHECK(state.shutdownRequest.source == ShutdownSource::EditorRequestExit);
    CHECK_FALSE(state.shutdownRequest.fatal);
}

// ---- tD 异常：watchdog 超时 → fatal 请求 → APP-3 ExitCode=3（⑤裁定锚）----------
// 真实触发侧：shutdownStepSeconds 趋零快照预算 → 首产帧窗口监督超时 → FATAL 前缀
// Error 日志 + fatal 置位（source 位保持初值 = Normal）→ APP-3 映射 ExitCode=3。
TEST_CASE("watchdog超时fatal请求与ExitCode3", "[app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());

    MlFrameProbe probe;
    probe.ArmDeadline(10.0);
    ProbeBind bind(probe);

    AppRuntimeState state = MakeLoopState(win.get(), /*shutdownStepSeconds=*/1e-9);
    RunMainloopCycle(state);

    CHECK_FALSE(probe.deadlineBreached);
    CHECK(probe.frameCount == 1u);  // 首产帧即超时 → 帧边界处置退出（无第二帧）
    CHECK(state.shutdownRequest.requested);
    CHECK(state.shutdownRequest.fatal);
    CHECK(state.shutdownRequest.source == ShutdownSource::Normal);  // fatal 位独立
    // APP-3 映射闭环：fatal → ExitCode=3（kExitInitFailed）
    CHECK(ExecuteShutdownSequence(AssemblyContext{}, state.shutdownRequest.source,
                                  state.shutdownRequest.fatal) == app::kExitInitFailed);
}

// ---- tE 并发：退出请求多来源同时到达（并发置位互斥）[stress] ---------------------
// [Any] CollectExitRequest 打包原子字 CAS 互斥：8 生产者携不同来源并发置位 →
// 恰一来源生效 → 主循环帧边界处置退出 → shutdownRequest 单元恒一致
//（requested / 非法来源零承载 / fatal 零误置）。
TEST_CASE("退出请求多来源并发置位互斥", "[stress][app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());

    const ShutdownSource kProducerSources[3] = {ShutdownSource::EditorRequestExit,
                                                ShutdownSource::WindowCloseRequested,
                                                ShutdownSource::PluginRequestExit};
    for (core::u32 round = 0; round < STRESS_SCALE; ++round) {
        // 先入循环再并发置位（RunMainLoop 入口 ResetSessionState 清零退出标志）：
        // 8 生产者延时后并发携不同来源置位（[Any] CAS 互斥）→ 恰一来源生效 →
        // 主循环帧边界处置退出
        std::vector<std::thread> producers;
        producers.reserve(8);
        for (int t = 0; t < 8; ++t) {
            const ShutdownSource src = kProducerSources[t % 3];
            producers.emplace_back([src] {
                std::this_thread::sleep_for(std::chrono::microseconds(500));
                app::CollectExitRequest(src);
            });
        }

        MlFrameProbe probe;
        probe.exitSource = ShutdownSource::Normal;
        probe.ArmDeadline(10.0);
        ProbeBind bind(probe);
        AppRuntimeState state = MakeLoopState(win.get());
        RunMainloopCycle(state);  // 循环运行期消费并发置位 → 帧边界退出
        for (auto& th : producers) {
            th.join();
        }

        CHECK(state.shutdownRequest.requested);
        const bool sourceInSet =
            state.shutdownRequest.source == ShutdownSource::EditorRequestExit ||
            state.shutdownRequest.source == ShutdownSource::WindowCloseRequested ||
            state.shutdownRequest.source == ShutdownSource::PluginRequestExit;
        CHECK(sourceInSet);
        CHECK_FALSE(state.shutdownRequest.fatal);
        CHECK(probe.frameCount >= 1u);  // 循环运行至并发置位生效的帧边界退出
        CHECK_FALSE(probe.deadlineBreached);
    }
}

// ---- tF 并发/边界：平台回调线程入队 vs 主线程消费无竞态 + 事件泵余量结转 [stress]
// [Any] Publish → MPSC 入队 → 主线程 S0（产帧 BeginFrame）统一派发：零丢失/严格
// 保序/全排空（方案 A 余量结转口径：单帧全排空、主循环退出后零残留）。
TEST_CASE("平台回调线程入队与主线程消费无竞态", "[stress][app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());

    const core::EventId evtId = core::RegisterEvent("appmainloop.stress.evt");
    static std::vector<core::u32> g_evtPayload;  // 测试自有存储（派发帧末有效承诺）
    g_evtPayload.resize(STRESS_SCALE);
    std::vector<core::u32> received;
    received.reserve(STRESS_SCALE);
    (void)core::Subscribe(evtId, [&](const core::Event& ev) {
        core::u32 seq = 0;
        if (ev.payload.size() == sizeof(core::u32)) {
            std::memcpy(&seq, ev.payload.data(), sizeof(seq));
        }
        received.push_back(seq);
    });

    {
        std::thread publisher([evtId] {
            for (core::u32 i = 0; i < STRESS_SCALE; ++i) {
                g_evtPayload[i] = i;
                core::Event ev{};
                ev.id = evtId;
                ev.payload = std::span<const core::u8>(
                    reinterpret_cast<const core::u8*>(&g_evtPayload[i]),
                    sizeof(core::u32));
                core::Publish(ev);  // 非主线程 → 入队
            }
        });
        publisher.join();  // 全量入队先行 → 派发序 = 发布序（单生产者 FIFO）
    }

    MlFrameProbe probe;
    probe.exitAfterFrames = 2;  // 帧 1 S0 全排空 → 帧 2 退出注入
    probe.exitSource = ShutdownSource::Normal;
    probe.ArmDeadline(20.0);
    ProbeBind bind(probe);

    AppRuntimeState state = MakeLoopState(win.get());
    RunMainloopCycle(state);

    CHECK_FALSE(probe.deadlineBreached);
    // 余量结转（方案 A 全排空）：主循环退出后零残留——全部事件已派发
    REQUIRE(received.size() == static_cast<std::size_t>(STRESS_SCALE));
    for (core::u32 i = 0; i < STRESS_SCALE; ++i) {
        if (received[i] != i) {
            CHECK(received[i] == i);  // 严格保序（失败时定位首个乱序点）
            break;
        }
    }
    CHECK(state.shutdownRequest.requested);
    CHECK(state.shutdownRequest.source == ShutdownSource::Normal);

    // 泵全排空调用点源码锚（§9 口径登记②：方案 A 每帧全排空——无有界参数位）
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const std::string stripped = StripComments(ReadAllText(root / "src" / "app" /
                                                           "mainloop_driver.cpp"));
    CHECK(CountPattern(stripped, "core::PumpWindowEvents();", false) == 1u);
}

// ---- tG 边界：editorEnabled=false 裁剪态帧循环（EditorTick 跳过路径）------------
TEST_CASE("editorEnabled=false裁剪态帧循环", "[app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());

    MlFrameProbe probe;
    probe.exitAfterFrames = 3;
    probe.exitSource = ShutdownSource::Normal;
    probe.ArmDeadline(10.0);
    ProbeBind bind(probe);

    AppRuntimeState state = MakeLoopState(win.get());
    state.editorEnabled = false;  // EngineConfig 冻结值快照（裁剪态）
    state.editorActive = false;   // 阶段 4 软降级：编辑器禁用/缺席 = false
    RunMainloopCycle(state);

    CHECK_FALSE(probe.deadlineBreached);
    CHECK(probe.frameCount == 3u);
    CHECK(state.shutdownRequest.requested);
    CHECK(state.shutdownRequest.source == ShutdownSource::Normal);

    // 裁剪态扫描：EditorTick/EditorSetVisible 代码面零引用（构建门 GE_WITH_EDITOR
    // 在位 + editorActive 运行门在位——位次注释锚文档化）
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const std::string stripped = StripComments(ReadAllText(root / "src" / "app" /
                                                           "mainloop_driver.cpp"));
    CHECK(CountPattern(stripped, "EditorTick", false) == 0u);
    CHECK(CountPattern(stripped, "EditorSetVisible", false) == 0u);
    CHECK(CountPattern(stripped, "kEditorLinked", false) >= 1u);
    CHECK(CountPattern(stripped, "state.editorActive", false) >= 1u);
}

// ---- tH 正常：挂起→复产固定序列生效（AP-ARB-2；主线程同步事件对降档承载——S1）---
TEST_CASE("挂起复产固定序列生效", "[app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session(core::LogLevel::Info);  // 挂起序列锚 = Info 日志
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());
    SubscribeFocusRecorders();

    // 直驱面：ApplySuspension 幂等（重复 focus 事件无副作用——固定序列日志锚单次）
    {
        StdoutCapture cap;
        REQUIRE_FALSE(cap.failed());
        app::ApplySuspension(true);
        app::ApplySuspension(true);   // 幂等：重复挂起无重复副作用
        app::ApplySuspension(false);
        cap.Stop();
        CHECK_FALSE(cap.timedOut());
        CHECK(CountOccurrences(cap.text(), "AppSuspended") == 1u);
        CHECK(CountOccurrences(cap.text(), "AppResumed") == 1u);
    }
    CHECK(g_focusTags.empty());  // 直驱不经事件总线

    // 回路面：帧 1 帧步内同步挂起→复产事件对（主线程 Publish = 同步广播 →
    // 订阅回调于发布点同步消费 → ApplySuspension 序列生效；产帧不中断）。
    MlFrameProbe probe;
    probe.exitAfterFrames = 3;
    probe.exitSource = ShutdownSource::Normal;
    probe.onFrame = [](core::u64 frameNo) {
        if (frameNo == 1u) {
            PublishFocusEvent(core::kWindowEventFocusLost);
            PublishFocusEvent(core::kWindowEventFocusGained);
        }
    };
    probe.ArmDeadline(10.0);
    ProbeBind bind(probe);

    AppRuntimeState state = MakeLoopState(win.get());
    StdoutCapture cap;
    REQUIRE_FALSE(cap.failed());
    RunMainloopCycle(state);
    cap.Stop();

    CHECK_FALSE(cap.timedOut());
    CHECK_FALSE(probe.deadlineBreached);
    CHECK(probe.frameCount == 3u);  // 复产后产帧不中断（3 帧全产出）
    REQUIRE(probe.frames.size() == 3u);
    CHECK(probe.frames[0].frameIndex + 2u == probe.frames[2].frameIndex);  // 位次连续

    // 焦点订阅到达序（同 id 锚——⑤裁定 typeTag 序）与 [Game] 线程全等
    REQUIRE(g_focusTags.size() == 2u);
    CHECK(g_focusTags[0] == core::kWindowEventFocusLost);
    CHECK(g_focusTags[1] == core::kWindowEventFocusGained);
    const auto mainThread = std::this_thread::get_id();
    for (const auto tid : g_focusThreads) {
        CHECK(tid == mainThread);  // 同步广播派发 = 消费侧 [Game]
    }

    // 固定序列日志锚：恰一对挂起/复产且严格交替（AppSuspended → AppResumed）
    CHECK(CountOccurrences(cap.text(), "AppSuspended") == 1u);
    CHECK(CountOccurrences(cap.text(), "AppResumed") == 1u);
    CHECK(CountOrderedPairs(cap.text(), "AppSuspended", "AppResumed") == 1u);
    CHECK(state.shutdownRequest.requested);
    CHECK(state.shutdownRequest.source == ShutdownSource::Normal);
}

// ---- tI 边界：PlayMode 切换 100 次时序稳定（Editor 缺席档位降档承载——S2）--------
// 焦点挂起/复产对 ×N 承载切换时序稳定性：每帧一对同步事件 → 固定序列日志锚严格
// 交替 N 对 + 帧位次连续 + 墙钟预算内完成（STRESS_FULL 档扩至千级）。
TEST_CASE("PlayMode切换百次时序稳定降档承载", "[stress][app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session(core::LogLevel::Info);
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());
    SubscribeFocusRecorders();

    const core::u64 kToggles = kPlayModeToggles;
    MlFrameProbe probe;
    probe.exitAfterFrames = kToggles;
    probe.exitSource = ShutdownSource::Normal;
    probe.onFrame = [](core::u64) {
        PublishFocusEvent(core::kWindowEventFocusLost);
        PublishFocusEvent(core::kWindowEventFocusGained);
    };
    probe.ArmDeadline(20.0);
    ProbeBind bind(probe);

    AppRuntimeState state = MakeLoopState(win.get());
    const double wallStart = core::NowSeconds();
    StdoutCapture cap;
    REQUIRE_FALSE(cap.failed());
    RunMainloopCycle(state);
    cap.Stop();
    const double wallElapsed = core::NowSeconds() - wallStart;

    CHECK_FALSE(cap.timedOut());
    CHECK_FALSE(probe.deadlineBreached);
    CHECK(probe.frameCount == kToggles);
    REQUIRE(probe.frames.size() == static_cast<std::size_t>(kToggles));
    CHECK(probe.frames.back().frameIndex == probe.frames.front().frameIndex +
                                               kToggles - 1u);  // 位次连续无跳变

    // 焦点事件序：严格交替 lost/gained ×N（主线程同步派发）
    REQUIRE(g_focusTags.size() == static_cast<std::size_t>(kToggles) * 2u);
    for (core::u64 i = 0; i < kToggles; ++i) {
        if (g_focusTags[2 * i] != core::kWindowEventFocusLost ||
            g_focusTags[2 * i + 1] != core::kWindowEventFocusGained) {
            CHECK(g_focusTags[2 * i] == core::kWindowEventFocusLost);
            break;
        }
    }

    // 固定序列日志锚：N 对严格交替（切换时序稳定）
    CHECK(CountOccurrences(cap.text(), "AppSuspended") == static_cast<std::size_t>(kToggles));
    CHECK(CountOccurrences(cap.text(), "AppResumed") == static_cast<std::size_t>(kToggles));
    CHECK(CountOrderedPairs(cap.text(), "AppSuspended", "AppResumed") ==
          static_cast<std::size_t>(kToggles));
    CHECK(wallElapsed < 20.0);
    CHECK(state.shutdownRequest.requested);
}

// ---- tJ 合规：稳态 0 堆分配打点（MEM-R05）---------------------------------------
// 双周期承载：周期 1（预热，一次性面消化）→ 全 Tag 存活计数快照 → 周期 2（测量
// 闭环）→ 快照零增量断言（探测面 = MemQueryStats 全 Tag liveCount/liveBytes）。
TEST_CASE("稳态零堆分配打点MEM-R05", "[app][mainloop]") {
    if (g_mainloopCycles != 0) {
        #if defined(__cpp_exceptions)
            SKIP();
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    CoreSession session;
    REQUIRE(session.ready());
    WindowGuard win;
    REQUIRE(win.ok());

    struct TagSnapshot {
        core::u64 liveCount = 0;
        core::u64 liveBytes = 0;
    };
    auto snapshot = []() {
        TagSnapshot s{};
        for (std::size_t t = 0; t < core::kMemTagCount; ++t) {
            const core::MemStats st = core::MemQueryStats(static_cast<core::MemTag>(t));
            s.liveCount += st.liveCount;
            s.liveBytes += st.liveBytes;
        }
        return s;
    };

    MlFrameProbe probe;

    // 周期 1：预热 10 帧（缺席 Info 日志/生命周期订阅/探针 vector 增长等一次性面）
    {
        probe.exitAfterFrames = 10;
        probe.exitSource = ShutdownSource::Normal;
        ProbeBind bindWarm(probe);
        RunMainloopCycle(MakeLoopState(win.get()));
        CHECK(probe.frameCount == 10u);
    }

    const TagSnapshot before = snapshot();

    // 周期 2：测量闭环 100 帧（探针 frames 预留 → 闭环内零容器增长）
    {
        probe.frameCount = 0;
        probe.frames.clear();
        probe.exitAfterFrames = 100;
        ProbeBind bindMeasure(probe);
        RunMainloopCycle(MakeLoopState(win.get()));
        CHECK(probe.frameCount == 100u);
    }

    const TagSnapshot after = snapshot();
    CHECK(after.liveCount == before.liveCount);
    CHECK(after.liveBytes == before.liveBytes);
    CHECK(after.liveCount > 0u);  // 预热段一次性面承载健全性（快照非全零退化）
}

// ---- tK 合规：RAHI 符号零引用 / 模块 Shutdown 零直调 / engine_config.h 零 include
// §8 合规行（注释剥离后代码面扫描；本叶 TU = include/app/mainloop_driver.hpp +
// src/app/mainloop_driver.cpp）。非主循环用例（零 Core 依赖）→ 整进程口径全量承载。
TEST_CASE("合规扫描RAHI零符号与Shutdown零直调与engine_config零include", "[app][mainloop]") {
    const auto root = FindProjectRoot();
    REQUIRE_FALSE(root.empty());
    const std::string hpp = StripComments(ReadAllText(root / "include" / "app" /
                                                      "mainloop_driver.hpp"));
    const std::string cpp = StripComments(ReadAllText(root / "src" / "app" /
                                                      "mainloop_driver.cpp"));
    REQUIRE_FALSE(hpp.empty());
    REQUIRE_FALSE(cpp.empty());
    const std::string tu = hpp + "\n" + cpp;

    // RAHI 细节符号零引用（DEP-R04/R06/R07 交集 + GetNativeHandle 授权名单 = [RAHI]）
    const std::size_t rahiHits =
        CountPattern(tu, "CreateDevice", false) + CountPattern(tu, "DestroyDevice", false) +
        CountPattern(tu, "vk", true) + CountPattern(tu, "Vk", true) +
        CountPattern(tu, "JPH::", false) + CountPattern(tu, "ImGui::", false) +
        CountPattern(tu, "ImVec", false) + CountPattern(tu, "GetNativeHandle", false) +
        CountPattern(tu, "#include <vulkan", false) + CountPattern(tu, "#include <Jolt", false) +
        CountPattern(tu, "#include <imgui", false);
    INFO("RAHI 细节符号泄漏（含 GetNativeHandle 越权）x" + std::to_string(rahiHits));
    CHECK(rahiHits == 0u);

    // 任何模块 Shutdown 方法零直调（关停执行权归 APP-3——§1.2 边界裁剪）
    const std::size_t shutdownHits = CountPattern(tu, ".Shutdown(", false) +
                                     CountPattern(tu, "::Shutdown(", false);
    INFO("模块 Shutdown 直调 x" + std::to_string(shutdownHits));
    CHECK(shutdownHits == 0u);

    // engine_config.h 零 include（无 APP-4→APP-2 边——契约头经 app_runtime_state.h
    // 间接消费，本 TU 不得直引）
    CHECK(CountPattern(tu, "#include \"app/engine_config.h\"", false) == 0u);
    CHECK(CountPattern(tu, "engine_config.h", false) == 0u);

    // RAHI 符号零引用「挂起/复产经 Renderer 公共接口」锚：挂起序列位（缺席档位以
    // 注释锚定，故扫原始文本面——①Renderer 停产帧/②Physics 暂停步进锚存在）
    const std::string cppRaw = ReadAllText(root / "src" / "app" / "mainloop_driver.cpp");
    CHECK(CountPattern(cppRaw, "Renderer 停产帧", false) >= 1u);
    CHECK(CountPattern(cppRaw, "Physics 暂停", false) >= 1u);
}

// ============================ SKIP 登记（S1/S2/S3）==============================

// S1：挂起态帧空转 / 挂起中 CloseRequested 恢复后处置（承载缺口见头注 SKIP 清单
// S1 + 缺陷候选 B——虚拟后端无事件源、挂起空转帧无派发缝，进程内承载必然 TIMEOUT）。
TEST_CASE("挂起空转不产帧与挂起中CloseRequested恢复后处置", "[.registered-skip][app][mainloop]") {
    INFO("S1：本构建档位挂起态不可恢复/不可终止（缺陷候选 B）——整链承载归真实后端档位");
    #if defined(__cpp_exceptions)
        SKIP();
    #else
        return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
    #endif
}

// S2：PlayModeChanged 消费在 Scene SnapshotWorld 之后（Editor 缺席档位无消费面；
// 切换时序稳定面经 tI 降档承载）。
TEST_CASE("PlayModeChanged消费在SceneSnapshotWorld之后", "[.registered-skip][app][mainloop]") {
    INFO("S2：Editor 缺席档位无 PlayModeChanged 订阅/消费面——快照先行时序不可断言");
    #if defined(__cpp_exceptions)
        SKIP();
    #else
        return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
    #endif
}

// S3：回调 ≤16ms 违约打点（机制缺席 = 缺陷候选 A——详设 §8 合规行与实现不一致）。
TEST_CASE("回调16ms违约打点", "[.registered-skip][app][mainloop]") {
    INFO("S3：实现无 16ms 回调预算检测/打点承载（缺陷候选 A）——待返修后转正用例");
    #if defined(__cpp_exceptions)
        SKIP();
    #else
        return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
    #endif
}

}  // namespace
