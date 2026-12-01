// =============================================================================
// Core/platform 叶子单元测试：时钟基元 / Paths / OwnedBuffer / FileSystem 阻塞
// 原语族 / LoadDynamicLibrary / 窗口（虚拟降级后端）/ Watch 轮询后端 /
// 关停 watchdog（详设 docs/core/platform_detailed_design.md v1 §8 单元测试清单，
// 簇批 core-D，叶 core/platform）
// 契约锚点：详设 §2 对外 API 契约（§2.1 窗口+关停监督 / §2.2 文件系统 /
//           §2.3 动态库与路径 / §2.4 时钟基元）/ §3 所有权模型 / §4 时序 /
//           §5 失败表 / §8 清单；rules/engine_rules.yaml（THR-R01/THR-R02/
//           THR-R04/THR-R06/THR-R08/DEP-R03）
// 被测头（只读，本文件禁止改动）：include/core/platform.hpp（include 根 =
//           项目根，一律 "core/platform.hpp" 形式）；
// 实现：src/core/platform/platform.cpp。
//
// 编译预期（主会话，clang++ 口径；非 header-only，需链接实现与上游叶）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_platform.cpp \
//     src/core/platform/platform.cpp src/core/eventbus.cpp \
//     src/core/chan/chan.cpp src/core/containers/containers.cpp \
//     src/core/memory/memory.cpp src/core/base_types.cpp -o test_platform
//   （Catch2 v3 amalgamated 自带 main；默认 DEBUG 构建不触发任何 trap 断言——
//     FileSystem 用例已先经 platform_detail::MarkCurrentThreadAsIO 登记，
//     可安全一次全量运行。）
//   运行（强制时间限制口径）：
//     tools/run_test.sh ./test_platform --order decl   # 整进程限时 60s
//     tools/run_test.sh ./test_platform --per-case     # 逐用例隔离限时 30s/用例
//   【顺序约束（强制）】必须 --order decl（声明序）：Catch2 v3.11 默认执行序为
//     随机序（2026-11-30 实测），窗口事件 probe 用例依赖「首个建窗用例」前提、
//     ShutdownWatchdog 用例依赖步骤登记全局状态时序——随机序下两者均被破坏
//     （probe 序差漂移 / 过期步骤被后续 Start 认领误终止进程）。
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(PLATFORM_TEST_ASSERT_TRAP)
// 独立编译段（[IO 线程专用] 违规断言、无效票据断言等会 std::abort()，不能用
// Catch2 移除机制表达）。验证方式：单独 TU + 本叶专属宏、不定义 NDEBUG 编译，
// 逐 case 以名称过滤器单独运行（abort 终止进程，与 EVENTBUS/CONTAINERS 叶同惯例）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DPLATFORM_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_platform.cpp \
//     src/core/platform/platform.cpp src/core/eventbus.cpp \
//     src/core/chan/chan.cpp src/core/containers/containers.cpp \
//     src/core/memory/memory.cpp src/core/base_types.cpp \
//     -o test_platform_asserts
//   tools/run_test.sh ./test_platform_asserts "trap: <case 名>"
//
// 结构约束（同 test_eventbus EB-DEF-2 惯例）：
//   ① 全文件共享单次 EventBusInit（EnsureBusReady 幂等 helper），按 Catch2 默认
//     声明序执行（禁止 --order rand）；本文件不调用 EventBusShutdown。
//   ② 「窗口事件 4 类经 eventbus 注册」用例（probe EventId 序差探测法）须为
//     本文件首个创建窗口的用例——EnsureWindowEventsRegistered 仅注册一次，
//     声明序保证 probe 前后序差恰为 4（逐用例隔离运行亦成立）。
//   ③ fork 隔离用例（watchdog ProcessTerminate(3)）置于 Watch 用例之前：fork
//     时刻主进程无存活自建线程（watchdog 已 Disable 有界 join、Watch 未启动）。
//
// 时间限制（强制口径）：所有轮询/等待循环一律带 steady_clock 截止时间（超时
// 置失败标志后退出），无任何无限阻塞等待；watchdog 用例全部使用秒级以内短
// deadline 显式登记（NowSeconds()+0.5 或已过期绝对时刻），禁等真实 5s 阈值；
// 到期终止路径经 fork 子进程隔离验证（子进程自带 2s 兜底退出，父进程 5s 有界
// waitpid）。
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   DEF-1（中）watchdog 到期终止路径依赖引擎日志锁与动态分配，违约详设 §2.1
//          硬条款「watchdog 终止路径不依赖 [Game]、Job 池、引擎日志锁、事件
//          总线或动态分配。Fatal 诊断尽力记录，随后调用 OS 立即终止原语」：
//          实现 platform.cpp:441-443 到期认领后先 std::format（堆分配）再
//          LogWrite(LogLevel::Error)（取 base_types 日志互斥）；且以 Error 替
//          代 Fatal（实现注释 platform.cpp:437-440 自述：base_types Fatal=
//          std::abort→SIGABRT 会破坏 ProcessTerminate(3) 退出码语义——该矛盾
//          属 base_types/详设层未收口事项，但「不依赖日志锁/动态分配」为冻结
//          契约条款，当前实现违约）。风险：日志锁被长期持有时到期终止被阻塞。
//          本文件 fork 用例仅验证退出码 3（THR-R08），锁竞争路径不可安全构造，
//          回传返修。
//   DEF-2（高）Watch 投递订阅回调无锁读取共享 deque → 数据竞争：eventbus 订
//          阅回调（platform.cpp:276-287）在 g_watchMutex 之外调用
//          g_watchDeliveries.empty()/front() 并解引用 blob 数据；监视线程
//          PublishWatchDelivery（platform.cpp:259，持 g_watchMutex）并发
//          push_back——std::deque 并发读写 UB。契约锚点：详设 §4「Watch 内部
//          监视线程仅监视文件系统事件并入队」（入队/出队线程安全为隐含前提）+
//          §3 跨线程投递边界 + THR-R02。功能性用例（用例「Watch 轮询后端…」）
//          通过不代表无竞态：竞态窗口非确定性，须 TSan 或实现侧加锁修复，回传。
//   DEF-3（低）Watch 待投递满载丢弃可使已入队 Event 的 payload span 悬挂：
//          PublishWatchDelivery（platform.cpp:246-251）在 g_watchDeliveries
//          .size() ≥ 256 时 pop_front 最旧 blob，而更早 Publish 入 MPSC 队列的
//          Event.payload span 仍指向被 pop 的 blob 存储（详设 §3「发布者保证
//          payload 至本帧末有效」违约）。压力面（>256 待投递）本文件未构造
//          （悬挂与丢弃路径耦合，构造会掩盖而非暴露），回传返修。
//   GAP-1  焦点/尺寸事件不可达：虚拟降级窗口后端（PLT-3 未收口）无 OS 消息源，
//          WindowSizeChanged/FocusLost/FocusGained 无法在 v1 触发；本文件仅
//          覆盖 CloseRequested 同步广播面 + 4 类事件注册计数（probe 序差=4）。
//          原生后端落地后补全（详设 §8 并发行）。
//   GAP-2  「Watch 回调仅出现在 Game 线程」线程身份取证：已覆盖回调线程 id ==
//          S0 派发主线程（用例内断言）；监视线程侧 Publish 入队线程身份无观测
//          接口（platform_detail 未暴露），完整断言面回传。
//   GAP-3  合规扫描类（详设 §8 合规行）：GetNativeHandle 授权静态扫描（仅 RAHI
//          符号引用）与 DEP-R03 平台宏零泄漏扫描为仓库/CI 级静态检查，非单测
//          文件可承载；本文件仅覆盖 GetNativeHandle 行为面（trivially copyable
//          OpaqueHandle 值返回、无效票据断言）。须由 lint/CI 用例承接，回传。
//   GAP-4  确认与到期认领的原子互斥竞态窗口（详设 §2.1）：到期认领会终止进程，
//          无法在单测进程内安全构造竞争；fork 用例仅覆盖到期单边语义，回传。
//   注记-1 单次 DispatchPending 仅消费一条 Watch 投递 blob（platform.cpp:276-304
//          每次派发 pop front）——同帧多条变更需多帧派发；非契约违约（v1 轮询
//          后端延迟口径 PLT-2 候选 B），性能注记回传。
//   注记-2 WriteFileBlocking 打开失败映射 kErrNotFound=0x0001'0005（platform.cpp:
//          582）：头注「权限/磁盘满 → InternalFatal 段承载，具名 IO 码登记待
//          guardian 闸门」（platform.hpp:173-174）未收口；本文件按当前值行为
//          覆盖，登记待裁决。
//   注记-3 OwnedBuffer 深拷贝分配失败降级为 size=0 + Warn（platform.cpp:497-510）：
//          详设 §3 值语义契约未定义 OOM 拷贝路径语义（静默降级为空缓冲、无错误
//          码外显），登记待裁决（低）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "core/platform.hpp"
#include "core/eventbus.hpp"

using namespace engine::core;

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// ---- 错误码预期值（platform.cpp:58-62 当前 Core 段值；登记待 guardian 闸门，
//      注记-2 口径——行为面按现值覆盖）------------------------------------------
constexpr ErrorCode kExpectNotFound     = 0x0001'0005u;
constexpr ErrorCode kExpectInvalidParam = 0x0001'0002u;
constexpr ErrorCode kExpectNotSupported = 0x0001'0007u;
// memory.cpp:257 重复 GeneralHeapInit 占位段（test_memory.cpp 同口径）。
constexpr ErrorCode kExpectMemoryInfra  = 0x0014u;

// ---- 就绪 helper（幂等；全文件/逐用例隔离两种运行模式均成立）------------------
bool EnsureHeapReady() {
  static bool s_ready = false;
  if (s_ready) {
    return true;
  }
  const AllocProfile profile{u64{1} << 20, u64{1} << 18}; // 1MB / 256KB（emergency < general）
  const Result<void> r = GeneralHeapInit(profile);
  s_ready = r.IsOk() || r.TryUnwrap() == kExpectMemoryInfra;
  return s_ready;
}

void EnsureBusReady() {
  static bool s_ready = false;
  if (!s_ready) {
    EventBusInit(1024); // 2 的幂容量（THR-R03 / EB-DEF-1）
    s_ready = true;
  }
}

void EnsureIOMarked() {
  // THR-R04 登记入口：本文件主线程承担 FileSystem 阻塞原语调用面。
  platform_detail::MarkCurrentThreadAsIO();
}

// ---- 时间限制原语：有界睡眠 + 带截止时间轮询（禁无限等待）---------------------
void SleepFor(double seconds) {
  std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
}

template <typename Pred>
bool WaitUntil(Pred&& pred, double timeoutSec, double pollSec = 0.01) {
  const auto deadline = Clock::now() + std::chrono::duration<double>(timeoutSec);
  while (!pred()) {
    if (Clock::now() >= deadline) {
      return false; // 超时置失败标志（返回值），调用方 CHECK 后退出
    }
    SleepFor(pollSec);
  }
  return true;
}

// ---- 临时目录 RAII（fixture；析构全量清理）------------------------------------
struct TempDir {
  fs::path path;
  explicit TempDir(const char* label) {
    static std::atomic<u32> seq{0};
    path = fs::temp_directory_path() /
           ("plat_ut_" + std::string(label) + "_" +
            std::to_string(static_cast<long>(::getpid())) + "_" +
            std::to_string(seq.fetch_add(1)));
    std::error_code ec;
    fs::create_directories(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  fs::path File(const char* name) const { return path / name; }
};

// fixture 写文件（std 直写，非被测面）
void WriteFixture(const fs::path& p, const std::string& content) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::span<const u8> ToSpan(const std::string& s) {
  return std::span<const u8>(reinterpret_cast<const u8*>(s.data()), s.size());
}

// ---- Watch 回调记录器（跨线程投递边界取证）------------------------------------
struct WatchRecorder {
  std::atomic<u32> modified{0};
  std::atomic<u32> removed{0};
  std::mutex mx;
  std::string lastPath;
  WatchEventKind lastKind = WatchEventKind::Modified;
  WatchToken lastToken{};
  std::thread::id lastThreadId{};

  WatchCallback Callback() {
    return [this](WatchEvent ev) { // 值参数（详设 §3 跨线程投递边界）
      std::lock_guard lk(mx);
      if (ev.kind == WatchEventKind::Modified) {
        modified.fetch_add(1, std::memory_order_relaxed);
      } else {
        removed.fetch_add(1, std::memory_order_relaxed);
      }
      lastPath = ev.path;
      lastKind = ev.kind;
      lastToken = ev.token;
      lastThreadId = std::this_thread::get_id();
    };
  }
  u32 Total() const { return modified.load(std::memory_order_relaxed) + removed.load(std::memory_order_relaxed); }
};

} // namespace

// =============================================================================
// §8 正常：时钟基元（详设 §2.4 v1-frozen；PLT-5 候选 A：steady 纳秒口径）
// =============================================================================

TEST_CASE("时钟基元：NowSeconds 单调非回退且与 CpuTick 换算一致（详设 §2.4/§8 正常）") {
  const double s1 = NowSeconds();
  const u64 t1 = CpuTick();
  SleepFor(0.005); // 有界间隔（5ms），无忙等死循环
  const double s2 = NowSeconds();
  const u64 t2 = CpuTick();

  CHECK(s2 >= s1); // [Any] 单调时钟（steady 口径）
  CHECK(t2 >= t1); // 打点用 tick 单调
  CHECK(CpuTickToSeconds(t2) >= CpuTickToSeconds(t1));

  // 同一 5ms 间隔双时钟互证：换算率恒定（PLT-5 候选 A：tick = steady 纳秒）
  const double ds = s2 - s1;
  const double dt = CpuTickToSeconds(t2) - CpuTickToSeconds(t1);
  CHECK(ds >= 0.004);
  CHECK(dt >= 0.004);
  CHECK(ds < 1.0);
  CHECK(dt < 1.0);
  CHECK(std::fabs(ds - dt) < 0.05);
}

TEST_CASE("CpuTickToSeconds 恒定换算率：1e9 tick == 1.0s（PLT-5 候选 A 纳秒口径）") {
  CHECK(CpuTickToSeconds(1000000000ULL) == Catch::Approx(1.0).margin(1e-12));
  CHECK(CpuTickToSeconds(0) == 0.0);
  CHECK(CpuTickToSeconds(1500000000ULL) == Catch::Approx(1.5).margin(1e-12));
}

// =============================================================================
// §8 正常/冒烟：Paths 四根（详设 §2.3 [Any]；§4 惰性求值）
// =============================================================================

TEST_CASE("Paths 四根非空且派生关系稳定（详设 §2.3/§4 惰性求值，§8 冒烟）") {
  const std::string_view engine = Paths::EngineRoot();
  const std::string_view assets = Paths::AssetsRoot();
  const std::string_view userdata = Paths::UserdataRoot();
  const std::string_view cache = Paths::CacheRoot();

  CHECK_FALSE(engine.empty());
  CHECK(assets == std::string_view(std::string(engine) + "/assets"));
  CHECK(userdata == std::string_view(std::string(engine) + "/userdata"));
  CHECK(cache == std::string_view(std::string(engine) + "/cache"));

  // 惰性求值后稳定：重复调用返回同一存储（string_view 数据指针一致）
  CHECK(Paths::EngineRoot().data() == engine.data());
  CHECK(Paths::CacheRoot().data() == cache.data());
}

// =============================================================================
// §3/§8：OwnedBuffer 所有权值语义（深拷贝 / 移动 / Free 幂等；MemTag 记账 delta）
// =============================================================================

TEST_CASE("OwnedBuffer 值语义：深拷贝独立、移动转移所有权、Free 幂等（详设 §3）") {
  REQUIRE(EnsureHeapReady());
  constexpr MemTag tag = MemTag::Asset;
  const MemStats before = MemQueryStats(tag);

  {
    OwnedBuffer a;
    a.data = static_cast<u8*>(MemAlloc(64, 16, tag));
    REQUIRE(a.data != nullptr);
    a.size = 64;
    a.tag = tag;
    for (int i = 0; i < 64; ++i) {
      a.data[i] = static_cast<u8>(i);
    }
    MemStats mid = MemQueryStats(tag);
    CHECK(mid.liveBytes == before.liveBytes + 64); // tag 记账无旁路

    // 拷贝 = 深拷贝（值语义，Result<OwnedBuffer> 拷贝路径安全）
    OwnedBuffer b = a;
    CHECK(b.data != nullptr);
    CHECK(b.data != a.data);
    CHECK(b.size == 64);
    CHECK(b.tag == tag);
    CHECK(std::memcmp(b.data, a.data, 64) == 0);
    mid = MemQueryStats(tag);
    CHECK(mid.liveBytes == before.liveBytes + 128);

    // 拷贝独立：改副本不影响原件
    b.data[0] = static_cast<u8>(0xFF);
    CHECK(a.data[0] == 0);

    // 移动 = 所有权转移，源置空
    u8* const bPtr = b.data;
    OwnedBuffer c = std::move(b);
    CHECK(c.data == bPtr);
    CHECK(c.size == 64);
    CHECK(b.data == nullptr);
    CHECK(b.size == 0);

    // Free 幂等（platform.hpp:104 契约）
    c.Free();
    CHECK(c.data == nullptr);
    CHECK(c.size == 0);
    MemStats afterFree = MemQueryStats(tag);
    CHECK(afterFree.liveBytes == before.liveBytes + 64);
    c.Free(); // 二次 Free：no-op 不崩溃

    // 拷贝赋值替换既有缓冲：旧块先释放、新块深拷贝（delta = -64 + 64 → 不变）
    OwnedBuffer d;
    d.data = static_cast<u8*>(MemAlloc(32, 16, tag));
    REQUIRE(d.data != nullptr);
    d.size = 32;
    d.tag = tag;
    d = a; // copy-assign：tmp 深拷贝 +64、旧块（32B）先释放 -32 → 净 +32
    CHECK(d.data != a.data);
    CHECK(d.size == 64);
    MemStats afterAssign = MemQueryStats(tag);
    CHECK(afterAssign.liveBytes == before.liveBytes + 128);

    d.Free();
    a.Free();
    MemStats endStats = MemQueryStats(tag);
    CHECK(endStats.liveBytes == before.liveBytes); // 终值 = 基线（零残留）
  }
  CHECK(MemQueryStats(tag).liveBytes == before.liveBytes);
}

TEST_CASE("OwnedBuffer 边界：默认空缓冲 Free no-op、自拷贝赋值安全（详设 §3）") {
  REQUIRE(EnsureHeapReady());
  constexpr MemTag tag = MemTag::Temp;
  const MemStats before = MemQueryStats(tag);

  OwnedBuffer empty;
  CHECK(empty.data == nullptr);
  CHECK(empty.size == 0);
  empty.Free(); // 空 Free：no-op
  CHECK(empty.data == nullptr);
  CHECK(MemQueryStats(tag).liveBytes == before.liveBytes);

  OwnedBuffer a;
  a.data = static_cast<u8*>(MemAlloc(16, 16, tag));
  REQUIRE(a.data != nullptr);
  a.size = 16;
  a.tag = tag;
  u8* const ptr = a.data;
  OwnedBuffer& self = a;
  a = self; // 自拷贝赋值：no-op（platform.cpp:514 this != &other 防御）
  CHECK(a.data == ptr);
  CHECK(a.size == 16);
  a = std::move(self); // 自移动赋值：no-op（platform.cpp:528 防御）
  CHECK(a.data == ptr);
  CHECK(a.size == 16);
  a.Free();
  CHECK(MemQueryStats(tag).liveBytes == before.liveBytes);
}

// =============================================================================
// §2.2/§8：FileSystem 阻塞原语族（[IO 线程专用]，THR-R04）
// =============================================================================

TEST_CASE("WriteFileBlocking/ReadFileBlocking 往返、全量覆盖写与 tag 传播（详设 §2.2）") {
  REQUIRE(EnsureHeapReady());
  EnsureIOMarked();
  TempDir dir("fsrw");

  // 写 → 读往返
  const std::string content = "KestrelPlatformUT-0123456789";
  const ErrorCode we = FileSystem::WriteFileBlocking(dir.File("a.bin").string(), ToSpan(content));
  CHECK(we == kErrorOk);

  const Result<OwnedBuffer> r = FileSystem::ReadFileBlocking(dir.File("a.bin").string(), MemTag::Serialization);
  REQUIRE(r.IsOk());
  CHECK(r.value.size == content.size());
  REQUIRE(r.value.data != nullptr);
  CHECK(std::memcmp(r.value.data, content.data(), content.size()) == 0);
  CHECK(r.value.tag == MemTag::Serialization); // tag 传播

  // 全量覆盖写（trunc）：更短内容覆盖后旧字节不残留
  const std::string shorter = "XYZ";
  CHECK(FileSystem::WriteFileBlocking(dir.File("a.bin").string(), ToSpan(shorter)) == kErrorOk);
  const Result<OwnedBuffer> r2 = FileSystem::ReadFileBlocking(dir.File("a.bin").string(), MemTag::Temp);
  REQUIRE(r2.IsOk());
  CHECK(r2.value.size == 3);
  CHECK(std::memcmp(r2.value.data, "XYZ", 3) == 0);

  // 零字节写：建空文件合法
  CHECK(FileSystem::WriteFileBlocking(dir.File("empty.bin").string(), ToSpan(std::string())) == kErrorOk);
}

TEST_CASE("ReadFileBlocking 异常路径：不存在路径 → NotFound；空文件 → 空缓冲（详设 §5）") {
  REQUIRE(EnsureHeapReady());
  EnsureIOMarked();
  TempDir dir("fserr");

  // 不存在路径：路径不可达 → NotFound（不重试，§5.1 文件类失败交 Asset）
  const Result<OwnedBuffer> missing = FileSystem::ReadFileBlocking(dir.File("missing.bin").string(), MemTag::Temp);
  CHECK(missing.IsErr());
  CHECK(missing.error == kExpectNotFound);

  // 空文件：file_size == 0 → 空缓冲（data nullptr、size 0）合法 Ok
  WriteFixture(dir.File("empty.bin"), "");
  const Result<OwnedBuffer> empty = FileSystem::ReadFileBlocking(dir.File("empty.bin").string(), MemTag::Temp);
  CHECK(empty.IsOk());
  CHECK(empty.value.size == 0);
  CHECK(empty.value.data == nullptr);
}

TEST_CASE("文件读写权限失败路径（详设 §8 边界；euid==0 环境跳过）") {
  REQUIRE(EnsureHeapReady());
  EnsureIOMarked();
  if (::geteuid() == 0) {
    WARN("root 环境无法构造权限失败路径，跳过");
    return;
  }
  TempDir dir("fsperm");
  const fs::path p = dir.File("locked.bin");
  WriteFixture(p, "secret");
  REQUIRE(::chmod(p.c_str(), 0000) == 0);

  // 写打开失败（权限）→ kErrNotFound 当前值（注记-2：具名 IO 码登记待闸门）
  const ErrorCode we = FileSystem::WriteFileBlocking(p.string(), ToSpan(std::string("x")));
  CHECK(we == kExpectNotFound);

  // 读打开失败（权限）→ NotFound（file_size 可 stat 成功，ifstream 打开失败路径）
  const Result<OwnedBuffer> r = FileSystem::ReadFileBlocking(p.string(), MemTag::Temp);
  CHECK(r.IsErr());
  CHECK(r.error == kExpectNotFound);

  ::chmod(p.c_str(), 0644); // 恢复以便 TempDir 清理
}

TEST_CASE("QueryFileInfo：文件尺寸/mtime Unix 秒/isDir 与目录语义；不存在 → NotFound（详设 §2.2）") {
  REQUIRE(EnsureHeapReady());
  EnsureIOMarked();
  TempDir dir("fsinfo");

  const std::string content = "0123456789"; // 10 字节
  WriteFixture(dir.File("f.txt"), content);
  fs::create_directories(dir.File("sub"));

  const Result<FileInfo> rf = FileSystem::QueryFileInfo(dir.File("f.txt").string());
  REQUIRE(rf.IsOk());
  CHECK(rf.value.size == 10);
  CHECK_FALSE(rf.value.isDir);
  CHECK(rf.value.mtime > 0); // Unix 秒口径（system_clock 基准）
  {
    const u64 nowSec = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    CHECK(rf.value.mtime + 86400 > nowSec); // 宽界防时钟换算近似误差
    CHECK(rf.value.mtime < nowSec + 86400);
  }

  const Result<FileInfo> rd = FileSystem::QueryFileInfo(dir.File("sub").string());
  REQUIRE(rd.IsOk());
  CHECK(rd.value.isDir);
  CHECK(rd.value.size == 0); // 目录恒 0（platform.hpp:82）

  const Result<FileInfo> missing = FileSystem::QueryFileInfo(dir.File("missing").string());
  CHECK(missing.IsErr());
  CHECK(missing.error == kExpectNotFound);
}

TEST_CASE("ListDirectory：blob 布局 [u32 count][记录]、空目录、不存在/文件路径 → NotFound（详设 §2.2/§3）") {
  REQUIRE(EnsureHeapReady());
  EnsureIOMarked();
  TempDir dir("fslist");

  // 非空目录：2 文件 + 1 子目录
  WriteFixture(dir.File("a.txt"), "0123456789");   // 10 字节文件
  WriteFixture(dir.File("b.txt"), "");              // 0 字节文件
  fs::create_directories(dir.File("sub"));          // 子目录

  const Result<OwnedBuffer> r = FileSystem::ListDirectory(dir.path.string(), MemTag::Asset);
  REQUIRE(r.IsOk());
  REQUIRE(r.value.data != nullptr);
  CHECK(r.value.tag == MemTag::Asset);

  // 解析布局（platform.hpp:90-92：[u32 count][count × {u64 size; u64 mtime;
  // u8 isDir; u32 nameLen; name}]，字段连续无对齐填充）
  struct Rec {
    std::string name;
    u64 size = 0;
    bool isDir = false;
  };
  const u8* p = r.value.data;
  const u8* const end = r.value.data + r.value.size;
  u32 count = 0;
  std::memcpy(&count, p, 4);
  p += 4;
  std::vector<Rec> recs;
  for (u32 i = 0; i < count; ++i) {
    REQUIRE(p + 8 + 8 + 1 + 4 <= end);
    Rec rec;
    u64 size = 0;
    u64 mtime = 0;
    u8 isDir = 0;
    u32 nameLen = 0;
    std::memcpy(&size, p, 8); p += 8;
    std::memcpy(&mtime, p, 8); p += 8;
    std::memcpy(&isDir, p, 1); p += 1;
    std::memcpy(&nameLen, p, 4); p += 4;
    REQUIRE(p + nameLen <= end);
    rec.name.assign(reinterpret_cast<const char*>(p), nameLen);
    p += nameLen;
    rec.size = size;
    rec.isDir = isDir != 0;
    CHECK(mtime > 0);
    recs.push_back(std::move(rec));
  }
  CHECK(p == end); // 恰好消耗整块（无填充/无越界）

  CHECK(recs.size() == 3);
  std::sort(recs.begin(), recs.end(),
            [](const Rec& a, const Rec& b) { return a.name < b.name; });
  REQUIRE(recs.size() == 3);
  CHECK(recs[0].name == "a.txt");
  CHECK(recs[0].size == 10);
  CHECK_FALSE(recs[0].isDir);
  CHECK(recs[1].name == "b.txt");
  CHECK(recs[1].size == 0);
  CHECK_FALSE(recs[1].isDir);
  CHECK(recs[2].name == "sub");
  CHECK(recs[2].size == 0);
  CHECK(recs[2].isDir);

  // 空目录：count=0，仅 4 字节头
  fs::create_directories(dir.File("emptydir"));
  const Result<OwnedBuffer> empty = FileSystem::ListDirectory(dir.File("emptydir").string(), MemTag::Temp);
  REQUIRE(empty.IsOk());
  CHECK(empty.value.size == 4);
  u32 emptyCount = 0;
  std::memcpy(&emptyCount, empty.value.data, 4);
  CHECK(emptyCount == 0);

  // 不存在路径 → NotFound
  const Result<OwnedBuffer> missing =
      FileSystem::ListDirectory((dir.path / "missing_dir").string(), MemTag::Temp);
  CHECK(missing.IsErr());
  CHECK(missing.error == kExpectNotFound);

  // 文件而非目录 → NotFound（is_directory 判定失败）
  const Result<OwnedBuffer> notDir = FileSystem::ListDirectory(dir.File("a.txt").string(), MemTag::Temp);
  CHECK(notDir.IsErr());
  CHECK(notDir.error == kExpectNotFound);
}

// =============================================================================
// §2.3/§8：LoadDynamicLibrary / UnloadDynamicLibrary（[Game]；失败两态 §5）
// =============================================================================

TEST_CASE("LoadDynamicLibrary/UnloadDynamicLibrary 往返与失效票据幂等（详设 §2.3/§8 冒烟）") {
  // macOS（Unix 后端）：取系统 dylib 做装载往返
  const char* candidates[] = {"/usr/lib/libz.dylib", "/usr/lib/libSystem.dylib"};
  std::string libPath;
  for (const char* c : candidates) {
    std::error_code ec;
    if (fs::exists(c, ec)) {
      libPath = c;
      break;
    }
  }
  if (libPath.empty()) {
    WARN("未找到系统 dylib，跳过装载往返用例");
    return;
  }

  const Result<LibHandle> loaded = LoadDynamicLibrary(libPath);
  REQUIRE(loaded.IsOk());
  const LibHandle h = loaded.value;
  CHECK(h.IsValid());

  CHECK(UnloadDynamicLibrary(h) == kErrorOk);
  CHECK(UnloadDynamicLibrary(h) == kExpectInvalidParam); // 重复 Unload：失效票据幂等

  // Null 票据 / index 越界：InvalidParam（platform.cpp:784-789 防御面）
  CHECK(UnloadDynamicLibrary(LibHandle::Null()) == kExpectInvalidParam);
  CHECK(UnloadDynamicLibrary(LibHandle{0xFFFFFFFEu, 1u}) == kExpectInvalidParam);
}

TEST_CASE("LoadDynamicLibrary 失败两态：NotFound（路径）/ NotSupported（格式）（详设 §5）") {
  // 路径不存在 → NotFound
  const Result<LibHandle> missing = LoadDynamicLibrary("plat_ut_missing_lib.dylib");
  CHECK(missing.IsErr());
  CHECK(missing.error == kExpectNotFound);

  // 存在但非动态库（格式不受支持）→ NotSupported
  TempDir dir("libfmt");
  const fs::path text = dir.File("not-a-lib.txt");
  WriteFixture(text, "this is not a Mach-O file\n");
  const Result<LibHandle> bad = LoadDynamicLibrary(text.string());
  CHECK(bad.IsErr());
  CHECK(bad.error == kExpectNotSupported);
}

// =============================================================================
// §2.1 关停监督（APP3-T5 方案 2B）：短 deadline 显式登记口径，禁真实 5s 阈值
// =============================================================================

TEST_CASE("ShutdownWatchdog：短截止时间登记 + 截止前确认 + 重复确认幂等 + Disable 有界 join（详设 §2.1）") {
  const double t0 = NowSeconds();
  ShutdownWatchdogStart();
  ShutdownWatchdogStart(); // 重复 Start 幂等（CAS 拒绝，platform.cpp:996-1002）

  // 显式短截止（0.5s，NowSeconds 基绝对单调秒）；截止前确认 → 置确认态
  ShutdownWatchdogSetDeadline(0x5751u, t0 + 0.5);
  ShutdownWatchdogConfirmStep(0x5751u);
  ShutdownWatchdogConfirmStep(0x5751u); // 重复确认幂等（已确认不被迟到唤醒终止）

  // 有限窗口（> 监督唤醒周期 100ms）：进程仍存活 = 到期路径未误触发
  SleepFor(0.3);
  CHECK(true);

  // Disable 有界 join（唤醒周期 ≤100ms，详设 §2.1）；用 steady_clock 截止时间验证
  const auto tDisable = Clock::now();
  ShutdownWatchdogDisable();
  const double joinSec =
      std::chrono::duration<double>(Clock::now() - tDisable).count();
  CHECK(joinSec < 2.0);
  ShutdownWatchdogDisable(); // 幂等
}

TEST_CASE("ShutdownWatchdog：未启动登记过期截止时间 + 迟到确认按超时处理不终止（详设 §2.1）") {
  // 未 Start：无监督线程 → 无到期认领，可安全登记已过期短截止时间验证迟到确认语义
  ShutdownWatchdogSetDeadline(0x5752u, NowSeconds() - 0.01);
  // 复核单调时钟：截止时刻及之后确认 → 不置确认态、交由到期路径（此处无线程认领）
  ShutdownWatchdogConfirmStep(0x5752u);
  SleepFor(0.05);
  CHECK(true); // 存活 = 迟到确认未误触发终止路径

  ShutdownWatchdogDisable(); // 未启动 → 幂等 no-op（内部步骤清空）
  ShutdownWatchdogDisable(); // 二次幂等
}

TEST_CASE("ShutdownWatchdog 到期认领 → ProcessTerminate(3)：fork 子进程隔离验证（THR-R08，详设 §2.1）") {
  std::fflush(nullptr); // fork 前冲刷 stdio，避免输出复制
  const pid_t pid = ::fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    // 子进程：启动监督，登记已过期短截止时间（绝对单调秒，秒级以内）；
    // 到期认领（与确认原子互斥）→ Error 级日志 → ProcessTerminate(3) → _exit(3)。
    ShutdownWatchdogStart();
    ShutdownWatchdogSetDeadline(0x575Du, NowSeconds() - 0.01);
    const auto bail = Clock::now() + std::chrono::duration<double>(2.0);
    while (Clock::now() < bail) {
      SleepFor(0.01);
    }
    ::_exit(2); // 兜底：watchdog 未在 2s 内终止 → 失败标记退出码
  }

  // 父进程：有界等待（5s 截止，禁无限阻塞）
  int status = 0;
  bool exited = false;
  const auto deadline = Clock::now() + std::chrono::duration<double>(5.0);
  while (Clock::now() < deadline) {
    const pid_t r = ::waitpid(pid, &status, WNOHANG);
    if (r == pid) {
      exited = true;
      break;
    }
    SleepFor(0.01);
  }
  if (!exited) {
    ::kill(pid, SIGKILL);
    ::waitpid(pid, &status, 0);
    FAIL("watchdog 子进程 5s 截止内未退出（TIMEOUT 口径，超时置失败）");
    return;
  }
  REQUIRE(WIFEXITED(status));
  INFO("子进程退出码 = " << WEXITSTATUS(status));
  CHECK(WEXITSTATUS(status) == 3); // THR-R08：ProcessTerminate(3)，绕过退出钩子
}

// =============================================================================
// §2.1/§4/§8：窗口（虚拟降级后端；事件注册制 + CloseRequested 同步广播）
// =============================================================================

// 注意：本用例须为本文件首个创建窗口的用例（probe EventId 序差探测法依赖
// EnsureWindowEventsRegistered 首次注册；见文件头结构约束②）。
TEST_CASE("窗口事件 4 类经 eventbus 注册（首窗创建时）+ RequestClose → CloseRequested 同步广播（详设 §2.1/§4）") {
  EnsureBusReady();
  // probe 前后各注册一个事件：首窗创建恰注册 4 类事件 → 序差 = 5
  const EventId idBefore = RegisterEvent("plat.probe.before");
  const WindowDesc desc{320, 240, "plat-ut"};
  const Result<PlatformWindow> created = CreatePlatformWindow(desc);
  REQUIRE(created.IsOk());
  PlatformWindow win = created.value;
  const EventId idAfter = RegisterEvent("plat.probe.after");
  REQUIRE(idAfter == idBefore + 5); // 恰好插入 4 类窗口事件 id

  // 订阅 4 个窗口事件 id（注册序：size_changed / focus_lost / focus_gained /
  // close_requested，platform.cpp:151-153）
  std::atomic<int> sizeHits{0};
  std::atomic<int> focusLostHits{0};
  std::atomic<int> focusGainedHits{0};
  std::atomic<int> closeHits{0};
  std::atomic<u16> lastCloseTag{0};
  std::atomic<std::size_t> lastClosePayloadBytes{0};
  std::vector<SubToken> tokens;
  for (u32 i = 1; i <= 4; ++i) {
    const EventId id = idBefore + i;
    tokens.push_back(Subscribe(id, [&, id](const Event& ev) {
      if (id == idBefore + 1) {
        sizeHits.fetch_add(1);
      } else if (id == idBefore + 2) {
        focusLostHits.fetch_add(1);
      } else if (id == idBefore + 3) {
        focusGainedHits.fetch_add(1);
      } else {
        closeHits.fetch_add(1);
        lastCloseTag.store(ev.typeTag);
        lastClosePayloadBytes.store(ev.payload.size());
      }
    }));
  }

  // 主线程 Publish = 同步广播立即派发（THR-R02）：RequestClose 即刻可见
  win.RequestClose();
  CHECK(win.ShouldClose());
  CHECK(closeHits.load() == 1);
  CHECK(lastCloseTag.load() == kWindowEventCloseRequested);
  CHECK(lastClosePayloadBytes.load() == 0); // 关闭事件 payload 为空（platform.hpp:63）
  CHECK(sizeHits.load() == 0);
  CHECK(focusLostHits.load() == 0);
  CHECK(focusGainedHits.load() == 0);

  for (const SubToken& t : tokens) {
    Unsubscribe(t); // 防跨用例悬挂订阅（回调捕获栈局部）
  }
  CHECK(DestroyPlatformWindow(win) == kErrorOk);
}

TEST_CASE("窗口装配往返（虚拟降级后端）：创建/查询/SetTitle/销毁 + 失效票据防御（详设 §2.1/§5/§8 冒烟）") {
  EnsureBusReady();
  const WindowDesc desc{800, 600, "plat-ut-lifecycle"};
  const Result<PlatformWindow> created = CreatePlatformWindow(desc);
  REQUIRE(created.IsOk());
  PlatformWindow win = created.value;
  CHECK(win.IsValid());

  // 查询面：尺寸透传；虚拟降级后端无 OS 窗口 → 原生句柄 nullptr（Warn 创建，§5）
  const FramebufferSize fb = win.GetFramebufferSize();
  CHECK(fb.w == 800);
  CHECK(fb.h == 600);
  CHECK(win.GetNativeHandle().ptr == nullptr);

  // [Game] 面：标题置位、关停请求置位、每帧事件泵（虚拟后端 no-op）不崩溃
  win.SetTitle("renamed");
  CHECK_FALSE(win.ShouldClose());
  win.RequestClose();
  CHECK(win.ShouldClose());
  PumpWindowEvents();
  CHECK(win.ShouldClose()); // 泵后状态保持

  // 关闭中窗口 API 调用安全（详设 §8 异常行）：关闭态下查询/置题不崩溃
  win.SetTitle("closing");
  CHECK(win.GetFramebufferSize().w == 800);

  CHECK(DestroyPlatformWindow(win) == kErrorOk);
  CHECK(DestroyPlatformWindow(win) == kExpectInvalidParam); // 重复销毁：失效票据幂等

  // 销毁后查询面安全降级（零崩溃）；变更面 DEBUG 断言（trap 段覆盖）
  const FramebufferSize dead = win.GetFramebufferSize();
  CHECK(dead.w == 0);
  CHECK(dead.h == 0);
  CHECK_FALSE(win.ShouldClose());

  // Null 票据销毁：InvalidParam
  CHECK(DestroyPlatformWindow(PlatformWindow::Null()) == kExpectInvalidParam);
}

TEST_CASE("窗口创建失败路径：尺寸非法 → 错误码不创建（详设 §5 创建失败转 Result）") {
  EnsureBusReady();
  const WindowDesc zeroW{0, 720, "bad"};
  const Result<PlatformWindow> rw = CreatePlatformWindow(zeroW);
  CHECK(rw.IsErr());
  CHECK(rw.error == kExpectInvalidParam); // platform.cpp:809-810 当前值

  const WindowDesc zeroH{1280, 0, "bad"};
  const Result<PlatformWindow> rh = CreatePlatformWindow(zeroH);
  CHECK(rh.IsErr());
  CHECK(rh.error == kExpectInvalidParam);
}

// =============================================================================
// §2.2/§8：Watch 轮询后端（PLT-2 候选 B 降级口径；[Game]；S0 派发投递）
// =============================================================================

TEST_CASE("Watch 降级路径：不存在路径/文件而非目录/空回调 → Null 票据 + Warn（详设 §5 降级不致命）") {
  EnsureBusReady();
  TempDir dir("watchbad");
  WriteFixture(dir.File("file.txt"), "x");
  const WatchCallback noop = [](WatchEvent) {};

  // 不存在目录 → Null 票据
  const WatchToken t1 = FileSystem::Watch("plat_ut_missing_watch_dir_xyz", noop);
  CHECK_FALSE(t1.IsValid());
  CHECK(t1.index == WatchToken::Null().index); // Null 票据字段语义（无 operator==，字段比对）
  CHECK(t1.generation == WatchToken::Null().generation);

  // 文件而非目录（v1 非递归目录监视）→ Null 票据
  const WatchToken t2 = FileSystem::Watch(dir.File("file.txt").string(), noop);
  CHECK_FALSE(t2.IsValid());

  // 空回调 → Null 票据
  const WatchToken t3 = FileSystem::Watch(dir.path.string(), WatchCallback{});
  CHECK_FALSE(t3.IsValid());

  // Null 票据 Unwatch：幂等 no-op（platform.cpp:701-703）
  FileSystem::Unwatch(WatchToken::Null());
}

TEST_CASE("Watch 轮询后端：文件修改 → Modified 事件经 Game 线程 S0 派发（轮询 3s 截止，禁无限等待）") {
  EnsureBusReady();
  TempDir dir("watchmod");
  WriteFixture(dir.File("a.txt"), "v1");

  WatchRecorder rec;
  const WatchToken tok = FileSystem::Watch(dir.path.string(), rec.Callback());
  CHECK(tok.IsValid()); // 基线快照前既有文件 → 首轮轮询报 Modified

  // 基线事件（监视线程 100ms 轮询周期；3s 截止）
  CHECK(WaitUntil([&] {
    (void)DispatchPending(); // Game 线程 S0 统一派发
    return rec.modified.load() >= 1;
  }, 3.0));

  // 修改文件 → 二次 Modified
  WriteFixture(dir.File("a.txt"), "v2-changed");
  CHECK(WaitUntil([&] {
    (void)DispatchPending();
    return rec.modified.load() >= 2;
  }, 3.0));

  {
    std::lock_guard lk(rec.mx);
    CHECK(rec.lastPath == "a.txt"); // 监视根下相对名
    CHECK(rec.lastKind == WatchEventKind::Modified);
    CHECK(rec.lastToken.index == tok.index);       // 票据随事件回传（字段比对）
    CHECK(rec.lastToken.generation == tok.generation);
    // 「Watch 回调仅出现在 Game 线程」线程身份取证（详设 §8 并发行；GAP-2 主线程侧）
    CHECK(rec.lastThreadId == std::this_thread::get_id());
  }

  FileSystem::Unwatch(tok);
}

TEST_CASE("Watch Removed 事件 + Unwatch 后不再投递 + 重复/失效 Unwatch 幂等（详设 §3/§8）") {
  EnsureBusReady();
  TempDir dir("watchrm");
  WriteFixture(dir.File("b.txt"), "x");

  WatchRecorder rec;
  const WatchToken tok = FileSystem::Watch(dir.path.string(), rec.Callback());
  CHECK(tok.IsValid());

  SleepFor(0.35); // ≥1 轮询周期：确保基线快照已含 b.txt（禁等真实 5s，秒级以内）

  // 删除 → Removed
  std::error_code rmEc;
  fs::remove(dir.File("b.txt"), rmEc);
  REQUIRE_FALSE(rmEc);
  CHECK(WaitUntil([&] {
    (void)DispatchPending();
    return rec.removed.load() >= 1;
  }, 3.0));
  {
    std::lock_guard lk(rec.mx);
    CHECK(rec.lastKind == WatchEventKind::Removed);
    CHECK(rec.lastPath == "b.txt");
  }

  // Unwatch：回调清空 + 代际递增；此后投递终止（详设 §3）
  FileSystem::Unwatch(tok);
  WriteFixture(dir.File("c.txt"), "new"); // Unwatch 后目录变更不再产生回调
  const u32 totalBefore = rec.Total();
  {
    // 有界观察窗（0.6s > 轮询周期 100ms）：无新增投递
    const auto deadline = Clock::now() + std::chrono::duration<double>(0.6);
    while (Clock::now() < deadline) {
      (void)DispatchPending();
      SleepFor(0.05);
    }
  }
  CHECK(rec.Total() == totalBefore); // Unwatch 后不再投递

  // 幂等面：重复 Unwatch / 失效代际票据 / Null 票据 全部安全 no-op
  FileSystem::Unwatch(tok);              // 重复 Unwatch（代际已失效）
  FileSystem::Unwatch(WatchToken{tok.index, tok.generation + 1u}); // 代际失效票据
  FileSystem::Unwatch(WatchToken::Null());
  CHECK(rec.Total() == totalBefore);
}

// =============================================================================
// DEBUG 断言触发类用例（独立编译段，platform 叶惯例宏）：
//   编译：clang++ -std=c++20 -Iinclude -Itests/third_party -DPLATFORM_TEST_ASSERT_TRAP
//         <同上链接面> -o test_platform_asserts
//   运行：tools/run_test.sh ./test_platform_asserts "trap: <case 名>"（逐用例隔离限时）
//   语义：默认构建（不定义宏）下本段整段编译剔除，可安全一次全量运行。
// =============================================================================
#if defined(PLATFORM_TEST_ASSERT_TRAP)

TEST_CASE("trap: 非IO线程调用 ReadFileBlocking → KASSERT（THR-R04 [IO 线程专用]，platform.cpp:549/68-74）") {
  std::thread worker([] {
    (void)FileSystem::ReadFileBlocking("/tmp/plat_trap_missing.bin", MemTag::Temp);
  });
  worker.join();
}

TEST_CASE("trap: 非IO线程调用 WriteFileBlocking → KASSERT（THR-R04，platform.cpp:579）") {
  std::thread worker([] {
    (void)FileSystem::WriteFileBlocking("/tmp/plat_trap_missing.bin", std::span<const u8>{});
  });
  worker.join();
}

TEST_CASE("trap: 非IO线程调用 QueryFileInfo → KASSERT（THR-R04，platform.cpp:596）") {
  std::thread worker([] { (void)FileSystem::QueryFileInfo("/tmp/plat_trap_missing.bin"); });
  worker.join();
}

TEST_CASE("trap: 非IO线程调用 ListDirectory → KASSERT（THR-R04，platform.cpp:619）") {
  std::thread worker([] { (void)FileSystem::ListDirectory("/tmp/plat_trap_missing_dir", MemTag::Temp); });
  worker.join();
}

TEST_CASE("trap: 无效票据调用 GetNativeHandle → KASSERT（platform.cpp:912）") {
  (void)PlatformWindow::Null().GetNativeHandle();
}

TEST_CASE("trap: 无效票据调用 SetTitle → KASSERT（platform.cpp:935；关闭中窗口变更面断言口径）") {
  PlatformWindow::Null().SetTitle("trap");
}

TEST_CASE("trap: 无效票据调用 RequestClose → KASSERT（platform.cpp:954）") {
  PlatformWindow::Null().RequestClose();
}

TEST_CASE("trap: ShutdownWatchdogConfirmStep 未登记步骤 → KASSERT（platform.cpp:1021）") {
  ShutdownWatchdogConfirmStep(0x5753'0001u);
}

#endif // PLATFORM_TEST_ASSERT_TRAP
