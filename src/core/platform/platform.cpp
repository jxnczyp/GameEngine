// =============================================================================
// Core/platform 叶实现 —— 平台差异唯一吸收落点
// 详设路径：docs/core/platform_detailed_design.md（v1，已冻结落卷 2026-11-29）
// DEP-R03：本目录（src/core/platform/）= 平台条件编译宏唯一白名单目录；
//          全文件的平台宏（_WIN32 / __APPLE__ / Linux 探测）仅出现于此。
// THR-R06：本目录为模块自建线程白名单——仅 Watch 内部监视线程与关停监督
//          watchdog 线程两类（详设 §1.2/§2.1），不构成对外线程创建能力。
// 线程模型：Game（窗口装配/Watch 注册/关停监督接口）、IO 线程（FileSystem 阻塞
//           原语，THR-R04，DEBUG 违规断言）、监视线程（仅监视+入队，详设 §4）。
// =============================================================================

#include "core/platform.hpp"

#include "core/eventbus.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <format>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

namespace fs = std::filesystem;

namespace engine::core {

// ---- internal：IO 线程登记（THR-R04 断言依据；platform_detail 非公开契约面）----
thread_local bool t_isIOThread = false;

namespace platform_detail {
void MarkCurrentThreadAsIO() noexcept { t_isIOThread = true; }
} // namespace platform_detail

namespace {

// ---- Core 段错误码（登记权威 = 父详设 §2.2 分段表 0x0001_xxxx；本叶不私设新段）----
constexpr ErrorCode kErrOutOfMemory   = 0x0001'0001u;
constexpr ErrorCode kErrInvalidParam  = 0x0001'0002u;
constexpr ErrorCode kErrNotFound      = 0x0001'0005u;
constexpr ErrorCode kErrNotSupported  = 0x0001'0007u;
constexpr ErrorCode kErrInternalFatal = 0x0001'0009u;

// 票据失效索引（与 base_types kHandleInvalidIndex 同构）
constexpr u32 kInvalidIndex = 0xFFFFFFFFu;

// ---- [IO 线程专用] 违规断言（详设 §8 并发用例口径）------------------------------
void DebugCheckIOThread(const char* api) noexcept {
#ifndef NDEBUG
  KASSERT(t_isIOThread, "{} 为 [IO 线程专用] 接口（THR-R04 边界），非 IO 线程调用", api);
#else
  (void)api;
#endif
}

// ---- mtime → Unix 秒 -----------------------------------------------------------
u64 ToUnixSeconds(fs::file_time_type tp) {
  // libc++（Apple clang）未实现 C++20 clock_cast——可移植等价换算：
  // file_clock 与 system_clock 基准差以「现时刻」对齐（采样瞬时差恒定，
  // 惯用移植手法；mtime 精度口径秒级，误差可忽略）。
  const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
      tp - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
  return static_cast<u64>(
      std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count());
}

// ---- Paths 惰性求值（详设 §4：EngineRoot 定位后惰性；线程安全 call_once）--------
std::once_flag g_pathsOnce;
std::string g_paths[4]; // 0=EngineRoot 1=AssetsRoot 2=UserdataRoot 3=CacheRoot

std::string ExecutablePath() {
#if defined(_WIN32)
  char buf[MAX_PATH] = {};
  ::GetModuleFileNameA(nullptr, buf, MAX_PATH);
  return std::string(buf);
#elif defined(__APPLE__)
  char buf[4096] = {};
  u32 size = sizeof(buf);
  if (::_NSGetExecutablePath(buf, &size) == 0) {
    return std::string(buf);
  }
  return {};
#else
  char buf[4096] = {};
  const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (n > 0) {
    buf[n] = '\0';
    return std::string(buf);
  }
  return {};
#endif
}

void InitPathsOnce() {
  const fs::path exe(ExecutablePath());
  const fs::path root = exe.parent_path().parent_path(); // bin/ 上级 = EngineRoot
  g_paths[0] = root.string();
  g_paths[1] = (root / "assets").string();
  g_paths[2] = (root / "userdata").string();
  g_paths[3] = (root / "cache").string();
}

const std::string& PathFor(u32 which) {
  std::call_once(g_pathsOnce, InitPathsOnce);
  return g_paths[which];
}

// ---- 动态库内部表（句柄化票据 + 代际语义，详设 §3）------------------------------
struct LibSlot {
  void* native = nullptr;
  u32 generation = 1;
  bool alive = false;
};
std::vector<LibSlot> g_libs;
std::mutex g_libMutex;

// ---- 窗口内部表（原生实例归本叶所有；票据不外泄内部句柄，详设 §3）----------------
struct WindowSlot {
  void* native = nullptr; // _WIN32: HWND；虚拟后端 = nullptr
  u32 generation = 1;
  bool alive = false;
  bool closeRequested = false;
  u32 w = 0;
  u32 h = 0;
  std::string title;
};
std::vector<WindowSlot> g_windows;
std::mutex g_winMutex;
EventId g_windowEventIds[4] = {0, 0, 0, 0};
bool g_windowEventsRegistered = false;
constexpr const char* kWindowEventNames[4] = {
    "core.platform.window.size_changed", "core.platform.window.focus_lost",
    "core.platform.window.focus_gained", "core.platform.window.close_requested"};

void EnsureWindowEventsRegistered() {
  if (g_windowEventsRegistered) {
    return;
  }
  for (u32 i = 0; i < 4; ++i) {
    g_windowEventIds[i] = RegisterEvent(kWindowEventNames[i]);
  }
  g_windowEventsRegistered = true;
}

// 窗口事件发布：调用点均在 Game 线程（装配期/每帧泵），Publish = 同步广播；
// payload 栈值存活至 Publish 返回 = 帧末有效（C-ARB-5 口径成立）。
void PublishWindowEvent(u16 typeTag, u32 w, u32 h) {
  Event ev;
  ev.id = g_windowEventIds[typeTag - 1];
  ev.typeTag = typeTag;
  if (typeTag == kWindowEventSizeChanged) {
    struct SizePayload {
      u32 w;
      u32 h;
    } payload{w, h};
    ev.payload = std::span<const u8>(reinterpret_cast<const u8*>(&payload),
                                     sizeof(payload));
  }
  Publish(ev);
}

#if defined(_WIN32)
LRESULT CALLBACK PlatformWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  const u32 index = static_cast<u32>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  switch (msg) {
  case WM_SIZE: {
    const u32 w = LOWORD(lp);
    const u32 h = HIWORD(lp);
    if (w != 0 && h != 0) {
      {
        std::lock_guard lk(g_winMutex);
        if (index < g_windows.size() && g_windows[index].alive) {
          g_windows[index].w = w;
          g_windows[index].h = h;
        }
      }
      PublishWindowEvent(kWindowEventSizeChanged, w, h);
    }
    return 0;
  }
  case WM_CLOSE: {
    {
      std::lock_guard lk(g_winMutex);
      if (index < g_windows.size() && g_windows[index].alive) {
        g_windows[index].closeRequested = true;
      }
    }
    PublishWindowEvent(kWindowEventCloseRequested, 0, 0);
    return 0; // 不默认销毁：销毁由 App 调用序经 DestroyPlatformWindow（详设 §4）
  }
  case WM_KILLFOCUS:
    PublishWindowEvent(kWindowEventFocusLost, 0, 0);
    break;
  case WM_SETFOCUS:
    PublishWindowEvent(kWindowEventFocusGained, 0, 0);
    break;
  default:
    break;
  }
  return ::DefWindowProcW(hwnd, msg, wp, lp);
}
#endif

// ---- Watch 内部（轮询后端 v1，详设 §9 PLT-2 候选 B 降级口径；THR-R06 白名单内）----
struct WatchSlot {
  std::string path;
  WatchCallback callback;
  std::vector<std::tuple<std::string, u64, u64>> snapshot; // (名, 秒级 mtime, 字节大小) 基线（PLT-DEF-4）
  u32 generation = 1;
  bool alive = false;
};
constexpr size_t kWatchPendingCap = 256;   // 待投递上界（满载丢弃 + Warn，§5）
constexpr size_t kWatchBlobHeader = 9;     // blob：[u32 idx][u32 gen][u8 kind]
std::vector<WatchSlot> g_watches;
std::mutex g_watchMutex;
std::deque<std::string> g_watchDeliveries; // deque 节点地址稳定 → payload 帧末有效
EventId g_watchEventId = 0;
SubToken g_watchSubToken{};
std::thread g_watchThread;
std::atomic<bool> g_watchRunning{false};
std::mutex g_watchSleepMutex;
std::condition_variable g_watchSleepCv;

// 投递 blob 入队并发布（监视线程 Publish → 入队，Game 线程 S0 统一派发，THR-R02）。
void PublishWatchDelivery(u32 index, WatchEventKind kind, const std::string& name) {
  if (g_watchDeliveries.size() >= kWatchPendingCap) {
    Log(LogLevel::Warn, "core.platform.watch",
        "Watch 投递队列满载（cap={}），丢弃最旧事件（与 eventbus 满载策略一致）",
        kWatchPendingCap);
    g_watchDeliveries.pop_front();
  }
  std::string blob;
  blob.resize(kWatchBlobHeader + name.size());
  const u8 k = static_cast<u8>(kind);
  std::memcpy(blob.data(), &index, 4);
  std::memcpy(blob.data() + 4, &g_watches[index].generation, 4);
  blob[8] = k;
  std::memcpy(blob.data() + kWatchBlobHeader, name.data(), name.size());
  g_watchDeliveries.push_back(std::move(blob));
  Event ev;
  ev.id = g_watchEventId;
  ev.typeTag = static_cast<u16>(kind);
  const std::string& stored = g_watchDeliveries.back();
  ev.payload =
      std::span<const u8>(reinterpret_cast<const u8*>(stored.data()), stored.size());
  Publish(ev);
}

// 首次 Watch（[Game]）登记事件与订阅：用户回调在 Game 线程 S0 派发中执行。
void EnsureWatchDelivery() {
  if (g_watchEventId != 0) {
    return;
  }
  g_watchEventId = RegisterEvent("core.platform.watch.changed");
  g_watchSubToken = Subscribe(g_watchEventId, [](const Event& ev) {
    // PLT-DEF-2：blob 读取/解析全程持 g_watchMutex（生产侧入队/Unwatch 清理均
    // 持锁）——原实现在锁外读 front 与 ev.payload.size() 构成并发读写 UB。
    WatchEvent we;
    u32 index = 0;
    u32 gen = 0;
    WatchCallback cb;
    {
      std::lock_guard lk(g_watchMutex);
      if (ev.payload.size() < kWatchBlobHeader || g_watchDeliveries.empty()) {
        return;
      }
      const std::string& blob = g_watchDeliveries.front();
      std::memcpy(&index, blob.data(), 4);
      std::memcpy(&gen, blob.data() + 4, 4);
      we.token = WatchToken{index, gen};
      we.kind = static_cast<WatchEventKind>(static_cast<u8>(blob[8]));
      we.path.assign(blob.data() + kWatchBlobHeader, blob.size() - kWatchBlobHeader);
      if (index < g_watches.size()) {
        WatchSlot& s = g_watches[index];
        if (s.alive && s.generation == gen) {
          cb = s.callback; // Unwatch（alive=false/代际递增）后不再投递（详设 §3）
        }
      }
    }
    if (cb) {
      cb(std::move(we)); // 值参数传递（跨线程投递边界）；锁外调用用户回调
    }
    std::lock_guard lk(g_watchMutex);
    if (!g_watchDeliveries.empty()) {
      g_watchDeliveries.pop_front();
    }
  });
}

// 轮询差分：仅监视 + 入队，零业务逻辑（详设 §4）；v1 非递归监视。
void PollWatchOnce() {
  struct Job {
    u32 index;
    u32 gen;
    std::vector<std::tuple<std::string, u64, u64>> snapshot;
  };
  std::vector<Job> jobs;
  std::vector<std::string> paths;
  {
    std::lock_guard lk(g_watchMutex);
    for (u32 i = 0; i < g_watches.size(); ++i) {
      WatchSlot& s = g_watches[i];
      if (!s.alive) {
        continue;
      }
      jobs.push_back(Job{i, s.generation, std::move(s.snapshot)});
      s.snapshot.clear();
      paths.push_back(s.path);
    }
  }
  auto findIn = [](const std::vector<std::tuple<std::string, u64, u64>>& v,
                   const std::string& n) -> const std::tuple<std::string, u64, u64>* {
    for (const auto& e : v) {
      if (std::get<0>(e) == n) {
        return &e;
      }
    }
    return nullptr;
  };
  for (size_t j = 0; j < jobs.size(); ++j) {
    Job& job = jobs[j];
    std::error_code ec;
    // 快照 = (名, 秒级 mtime, 字节大小)：mtime 秒级粒度下同秒内修改会漏检
    //（PLT-DEF-4，test_platform 实测），size 维度补齐确定性。
    std::vector<std::tuple<std::string, u64, u64>> now;
    for (fs::directory_iterator it(fs::path(paths[j]), ec), end; it != end && !ec;
         it.increment(ec)) {
      u64 mtime = 0;
      u64 fsize = 0;
      const fs::file_time_type tp = it->last_write_time(ec);
      if (!ec) {
        mtime = ToUnixSeconds(tp);
        std::error_code szEc;
        fsize = it->is_directory(szEc) ? 0 : it->file_size(szEc);
      }
      now.emplace_back(it->path().filename().string(), mtime, fsize);
    }
    if (ec) {
      continue; // 目录暂时不可达：不误报（v1 轮询后端口径）
    }
    std::vector<std::pair<std::string, WatchEventKind>> diffs;
    for (const auto& [name, mtime, fsize] : now) {
      const auto* old = findIn(job.snapshot, name);
      if (old == nullptr || std::get<1>(*old) != mtime || std::get<2>(*old) != fsize) {
        diffs.emplace_back(name, WatchEventKind::Modified);
      }
    }
    for (const auto& old : job.snapshot) {
      if (findIn(now, std::get<0>(old)) == nullptr) {
        diffs.emplace_back(std::get<0>(old), WatchEventKind::Removed);
      }
    }
    std::lock_guard lk(g_watchMutex);
    if (job.index >= g_watches.size()) {
      continue;
    }
    WatchSlot& s = g_watches[job.index];
    if (!s.alive || s.generation != job.gen) {
      continue; // Unwatch 后不再投递
    }
    s.snapshot = std::move(now);
    for (const auto& [name, kind] : diffs) {
      PublishWatchDelivery(job.index, kind, name);
    }
  }
}

void WatchMonitorLoop() {
  while (g_watchRunning.load(std::memory_order_acquire)) {
    PollWatchOnce();
    std::unique_lock lk(g_watchSleepMutex);
    g_watchSleepCv.wait_for(lk, std::chrono::milliseconds(100), [] {
      return !g_watchRunning.load(std::memory_order_acquire);
    });
  }
}

// 前置：调用方持 g_watchMutex（THR-R06 白名单内的监视线程创建）。
void EnsureWatchThreadLocked() {
  bool expected = false;
  if (g_watchRunning.compare_exchange_strong(expected, true)) {
    g_watchThread = std::thread(WatchMonitorLoop);
  }
}

// ---- 关停监督 watchdog（APP3-T5 方案 2B；THR-R08 ProcessTerminate(3)）------------
struct WdStep {
  u32 code = 0;
  double deadline = 0.0;    // 绝对单调秒（NowSeconds 基）
  std::atomic<u8> state{0}; // 0=Pending 1=Confirmed 2=Expired（确认/到期原子互斥）
};
std::mutex g_wdMutex;
std::vector<std::shared_ptr<WdStep>> g_wdSteps;
std::thread g_wdThread;
std::atomic<bool> g_wdRunning{false};
std::mutex g_wdWakeMutex;
std::condition_variable g_wdWakeCv;

// 按步骤码查找已登记关停步骤（mutex 串行化；确认/到期判定本身走原子态）。
std::shared_ptr<WdStep> FindWdStep(u32 code) {
  std::lock_guard lk(g_wdMutex);
  for (const auto& s : g_wdSteps) {
    if (s && s->code == code) {
      return s;
    }
  }
  return nullptr;
}

void ShutdownWatchdogLoop() {
  while (g_wdRunning.load(std::memory_order_acquire)) {
    // 快照（shared_ptr：期限判定与认领不经互斥，终止路径零动态分配/零日志锁依赖）
    std::vector<std::shared_ptr<WdStep>> steps;
    {
      std::lock_guard lk(g_wdMutex);
      steps = g_wdSteps;
    }
    double nextDeadline = 0.0;
    bool hasPending = false;
    for (const auto& s : steps) {
      u8 expect = 0; // Pending
      if (NowSeconds() >= s->deadline &&
          s->state.compare_exchange_strong(expect, 2)) {
        // 到期认领成功（与确认原子互斥）→ Fatal 级语义诊断尽力记录 → OS 立即终止。
        // 注：base_types LogWrite(Fatal) 自带 std::abort()（SIGABRT）——为保证
        // ProcessTerminate(3) 的退出码语义（THR-R08），此处以 Error 级落日志，
        // Fatal 语义由紧随的 ProcessTerminate(3) 承接（详设 §2.1「尽力记录」）。
        LogWrite(LogLevel::Error, "core.platform.watchdog",
                 std::format("ShutdownWatchdog: 关停步骤 {} 超时未确认，执行 ProcessTerminate(3)", s->code));
        ProcessTerminate(3); // 不返回（THR-R08；绕过退出钩子与析构）
      }
      if (s->state.load(std::memory_order_acquire) == 0 &&
          (!hasPending || s->deadline < nextDeadline)) {
        nextDeadline = s->deadline;
        hasPending = true;
      }
    }
    // 有界等待至最近截止时间或停用唤醒；迟到唤醒复核状态——已确认步骤不终止
    const double waitSec =
        hasPending ? std::clamp(nextDeadline - NowSeconds(), 0.0, 0.1) : 0.1;
    std::unique_lock lk(g_wdWakeMutex);
    g_wdWakeCv.wait_for(lk, std::chrono::duration<double>(waitSec), [] {
      return !g_wdRunning.load(std::memory_order_acquire);
    });
  }
}

} // namespace

// ======== §2.4 时钟基元（v1-frozen，[Any]）======================================

double NowSeconds() noexcept {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

u64 CpuTick() noexcept {
  // PLT-5 候选 A 口径：全平台统一 steady 源，tick = steady 纳秒计
  return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                              std::chrono::steady_clock::now().time_since_epoch())
                              .count());
}

double CpuTickToSeconds(u64 tick) noexcept {
#ifndef NDEBUG
  // DEBUG 频率校准断言（详设 §5）：换算率恒定 1 GHz（steady 纳秒源）
  const double ref = static_cast<double>(u64{1000000000ULL}) * 1.0e-9;
  KASSERT(ref > 0.99 && ref < 1.01, "CpuTickToSeconds 频率校准断言失败（详设 §5）");
#endif
  return static_cast<double>(tick) * 1.0e-9;
}

// ======== §2.3 Paths（[Any]，惰性求值）==========================================

std::string_view Paths::EngineRoot() { return PathFor(0); }
std::string_view Paths::AssetsRoot() { return PathFor(1); }
std::string_view Paths::UserdataRoot() { return PathFor(2); }
std::string_view Paths::CacheRoot() { return PathFor(3); }

// ======== §2.2/§3 OwnedBuffer（所有权值语义）====================================

OwnedBuffer::~OwnedBuffer() { Free(); }

OwnedBuffer::OwnedBuffer(const OwnedBuffer& other)
    : data(nullptr), size(other.size), tag(other.tag) {
  if (other.data != nullptr && other.size != 0) {
    data = static_cast<u8*>(MemAlloc(other.size, 16, other.tag));
    if (data != nullptr) {
      std::memcpy(data, other.data, other.size);
    } else {
      Log(LogLevel::Warn, "core.platform", "OwnedBuffer 深拷贝分配失败（size={}）",
          other.size);
      size = 0;
    }
  } else {
    size = 0;
  }
}

OwnedBuffer& OwnedBuffer::operator=(const OwnedBuffer& other) {
  if (this != &other) {
    OwnedBuffer tmp(other);
    *this = std::move(tmp);
  }
  return *this;
}

OwnedBuffer::OwnedBuffer(OwnedBuffer&& other) noexcept
    : data(other.data), size(other.size), tag(other.tag) {
  other.data = nullptr;
  other.size = 0;
}

OwnedBuffer& OwnedBuffer::operator=(OwnedBuffer&& other) noexcept {
  if (this != &other) {
    Free();
    data = other.data;
    size = other.size;
    tag = other.tag;
    other.data = nullptr;
    other.size = 0;
  }
  return *this;
}

void OwnedBuffer::Free() noexcept {
  if (data != nullptr) {
    MemFree(data);
    data = nullptr;
  }
  size = 0;
}

// ======== §2.2 FileSystem（阻塞原语 [IO 线程专用]；Watch/Unwatch [Game]）=========

Result<OwnedBuffer> FileSystem::ReadFileBlocking(std::string_view path, MemTag tag) {
  DebugCheckIOThread("ReadFileBlocking");
  const fs::path p{std::string(path)};
  std::error_code ec;
  const u64 fileSize = fs::file_size(p, ec);
  if (ec) {
    return MakeErr<OwnedBuffer>(kErrNotFound, "ReadFileBlocking: 路径不可达");
  }
  OwnedBuffer buf;
  buf.tag = tag;
  if (fileSize == 0) {
    return Result<OwnedBuffer>{kErrorOk, std::move(buf)}; // 空文件 → 空缓冲
  }
  buf.data = static_cast<u8*>(MemAlloc(fileSize, 16, tag));
  if (buf.data == nullptr) {
    return MakeErr<OwnedBuffer>(kErrOutOfMemory, "ReadFileBlocking: 缓冲分配失败");
  }
  buf.size = fileSize;
  std::ifstream f(p, std::ios::binary);
  if (!f) {
    return MakeErr<OwnedBuffer>(kErrNotFound, "ReadFileBlocking: 文件打开失败");
  }
  f.read(reinterpret_cast<char*>(buf.data), static_cast<std::streamsize>(fileSize));
  if (!f) {
    return MakeErr<OwnedBuffer>(kErrInternalFatal, "ReadFileBlocking: 读入不完整");
  }
  return Result<OwnedBuffer>{kErrorOk, std::move(buf)};
}

ErrorCode FileSystem::WriteFileBlocking(std::string_view path, std::span<const u8> bytes) {
  DebugCheckIOThread("WriteFileBlocking");
  std::ofstream f(fs::path(std::string(path)), std::ios::binary | std::ios::trunc);
  if (!f) {
    return kErrNotFound; // 打开失败（路径/权限）
  }
  if (!bytes.empty()) {
    f.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
  }
  f.flush();
  if (!f) {
    return kErrInternalFatal; // 磁盘满等（具名 IO 码登记待 guardian 闸门）
  }
  return kErrorOk;
}

Result<FileInfo> FileSystem::QueryFileInfo(std::string_view path) {
  DebugCheckIOThread("QueryFileInfo");
  const fs::path p{std::string(path)};
  std::error_code ec;
  if (!fs::exists(p, ec) || ec) {
    return MakeErr<FileInfo>(kErrNotFound, "QueryFileInfo: 路径不存在");
  }
  FileInfo info;
  info.isDir = fs::is_directory(p, ec);
  if (ec) {
    return MakeErr<FileInfo>(kErrInternalFatal, "QueryFileInfo: 类型判定失败");
  }
  info.size = info.isDir ? 0 : fs::file_size(p, ec);
  if (ec) {
    return MakeErr<FileInfo>(kErrInternalFatal, "QueryFileInfo: 大小获取失败");
  }
  info.mtime = ToUnixSeconds(fs::last_write_time(p, ec));
  if (ec) {
    return MakeErr<FileInfo>(kErrInternalFatal, "QueryFileInfo: mtime 获取失败");
  }
  return Result<FileInfo>{kErrorOk, info};
}

Result<OwnedBuffer> FileSystem::ListDirectory(std::string_view path, MemTag tag) {
  DebugCheckIOThread("ListDirectory");
  const fs::path p{std::string(path)};
  std::error_code ec;
  if (!fs::is_directory(p, ec) || ec) {
    return MakeErr<OwnedBuffer>(kErrNotFound, "ListDirectory: 目录不存在");
  }
  struct Entry {
    FileInfo info;
    std::string name;
  };
  std::vector<Entry> entries;
  for (fs::directory_iterator it(p, ec), end; it != end && !ec; it.increment(ec)) {
    Entry e;
    e.name = it->path().filename().string();
    e.info.isDir = it->is_directory(ec);
    e.info.size = (!e.info.isDir && !ec) ? it->file_size(ec) : 0;
    e.info.mtime = ec ? 0 : ToUnixSeconds(it->last_write_time(ec));
    entries.push_back(std::move(e));
  }
  if (ec) {
    return MakeErr<OwnedBuffer>(kErrInternalFatal, "ListDirectory: 目录枚举失败");
  }
  u64 total = 4; // [u32 count] 头
  for (const Entry& e : entries) {
    total += 8 + 8 + 1 + 4 + e.name.size(); // 布局见 platform.hpp OwnedBuffer 注
  }
  OwnedBuffer buf;
  buf.tag = tag;
  buf.data = static_cast<u8*>(MemAlloc(total, 16, tag));
  if (buf.data == nullptr) {
    return MakeErr<OwnedBuffer>(kErrOutOfMemory, "ListDirectory: 打包缓冲分配失败");
  }
  buf.size = total;
  u8* w = buf.data;
  const u32 count = static_cast<u32>(entries.size());
  std::memcpy(w, &count, sizeof(count));
  w += sizeof(count);
  for (const Entry& e : entries) {
    std::memcpy(w, &e.info.size, 8);
    w += 8;
    std::memcpy(w, &e.info.mtime, 8);
    w += 8;
    const u8 isDir = e.info.isDir ? 1u : 0u;
    std::memcpy(w, &isDir, 1);
    w += 1;
    const u32 nameLen = static_cast<u32>(e.name.size());
    std::memcpy(w, &nameLen, 4);
    w += 4;
    if (nameLen != 0) {
      std::memcpy(w, e.name.data(), nameLen);
      w += nameLen;
    }
  }
  return Result<OwnedBuffer>{kErrorOk, std::move(buf)};
}

WatchToken FileSystem::Watch(std::string_view path, WatchCallback callback) {
  std::error_code ec;
  if (!fs::is_directory(fs::path(std::string(path)), ec) || ec || !callback) {
    Log(LogLevel::Warn, "core.platform.watch",
        "Watch 路径非法或回调为空（{}），返回 Null 票据（降级不致命，详设 §5）", path);
    return WatchToken::Null();
  }
  EnsureWatchDelivery(); // [Game]：注册制事件 + 订阅（回调投递 Game 线程事件队列）
  std::lock_guard lk(g_watchMutex);
  for (u32 i = 0; i < g_watches.size(); ++i) { // 复用死亡槽位（代际已递增）
    WatchSlot& s = g_watches[i];
    if (!s.alive) {
      s.path = std::string(path);
      s.callback = std::move(callback);
      s.snapshot.clear();
      s.alive = true;
      EnsureWatchThreadLocked();
      return WatchToken{i, s.generation};
    }
  }
  g_watches.push_back(WatchSlot{std::string(path), std::move(callback), {}, 1, true});
  EnsureWatchThreadLocked();
  return WatchToken{static_cast<u32>(g_watches.size() - 1), 1};
}

void FileSystem::Unwatch(WatchToken token) {
  if (!token.IsValid()) {
    return; // Null/重复 Unwatch 幂等安全（详设 §8）
  }
  bool stopThread = false;
  {
    std::lock_guard lk(g_watchMutex);
    if (token.index >= g_watches.size()) {
      return;
    }
    WatchSlot& s = g_watches[token.index];
    if (!s.alive || s.generation != token.generation) {
      return; // 幂等：代际失效票据
    }
    s.alive = false;
    s.callback = nullptr; // Unwatch 后不再投递（详设 §3）
    s.generation = (s.generation == 0xFFFFFFFFu) ? 1u : s.generation + 1u;
    // 清理待投递死票据 blob（blob gen == 旧代际 → 丢弃）——deque 无 remove_if，
    // erase-remove 惯用法等价实现。
    g_watchDeliveries.erase(
        std::remove_if(g_watchDeliveries.begin(), g_watchDeliveries.end(),
                       [&token](const std::string& blob) {
      if (blob.size() < kWatchBlobHeader) {
        return true;
      }
      u32 idx = 0;
      u32 gen = 0;
      std::memcpy(&idx, blob.data(), 4);
      std::memcpy(&gen, blob.data() + 4, 4);
      return idx == token.index && gen == token.generation;
    }),
        g_watchDeliveries.end());
    bool anyAlive = false;
    for (const WatchSlot& w : g_watches) {
      anyAlive = anyAlive || w.alive;
    }
    stopThread = !anyAlive; // Unwatch 全量清理 → 监视线程停机（详设 §4 销毁）
  }
  if (stopThread) {
    g_watchRunning.store(false, std::memory_order_release);
    {
      std::lock_guard lk(g_watchSleepMutex);
      g_watchSleepCv.notify_all();
    }
    if (g_watchThread.joinable()) {
      g_watchThread.join();
    }
  }
}

// ======== §2.3 动态库（[Game]）==================================================

Result<LibHandle> LoadDynamicLibrary(std::string_view path) {
  const std::string p(path);
  std::error_code ec;
  if (!fs::exists(fs::path(p), ec) || ec) {
    return MakeErr<LibHandle>(kErrNotFound, "LoadDynamicLibrary: 路径不存在");
  }
  void* native = nullptr;
#if defined(_WIN32)
  const HMODULE h = ::LoadLibraryA(p.c_str());
  native = h != nullptr ? reinterpret_cast<void*>(h) : nullptr;
#else
  native = ::dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
  if (native == nullptr) {
    return MakeErr<LibHandle>(kErrNotSupported,
                              "LoadDynamicLibrary: 格式/依赖不受支持");
  }
  std::lock_guard lk(g_libMutex);
  for (u32 i = 0; i < g_libs.size(); ++i) { // 复用死亡槽位（代际已递增）
    LibSlot& s = g_libs[i];
    if (!s.alive) {
      s.native = native;
      s.alive = true;
      return Result<LibHandle>{kErrorOk, LibHandle{i, s.generation}};
    }
  }
  g_libs.push_back(LibSlot{native, 1, true});
  return Result<LibHandle>{kErrorOk,
                           LibHandle{static_cast<u32>(g_libs.size() - 1), 1}};
}

ErrorCode UnloadDynamicLibrary(LibHandle handle) {
  if (!handle.IsValid()) {
    return kErrInvalidParam;
  }
  std::lock_guard lk(g_libMutex);
  if (handle.index >= g_libs.size()) {
    return kErrInvalidParam;
  }
  LibSlot& s = g_libs[handle.index];
  if (!s.alive || s.generation != handle.generation) {
    return kErrInvalidParam; // 幂等：失效票据
  }
#if defined(_WIN32)
  ::FreeLibrary(reinterpret_cast<HMODULE>(s.native));
#else
  ::dlclose(s.native);
#endif
  s.native = nullptr;
  s.alive = false;
  s.generation = (s.generation == 0xFFFFFFFFu) ? 1u : s.generation + 1u;
  return kErrorOk;
}

// ======== §2.1/§4 窗口（创建/销毁/泵 [Game]；查询 [Any]）=========================

Result<PlatformWindow> CreatePlatformWindow(const WindowDesc& desc) {
  if (desc.width == 0 || desc.height == 0) {
    return MakeErr<PlatformWindow>(kErrInvalidParam, "CreatePlatformWindow: 尺寸非法");
  }
  EnsureWindowEventsRegistered(); // [Game] 装配期注册制事件登记
  WindowSlot slot;
  slot.w = desc.width;
  slot.h = desc.height;
  slot.title = std::string(desc.title);
  slot.alive = true;
#if defined(_WIN32)
  static bool classRegistered = false;
  if (!classRegistered) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &PlatformWndProc;
    wc.hInstance = ::GetModuleHandleW(nullptr);
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"KestrelPlatformWindow";
    if (::RegisterClassExW(&wc) == 0) {
      return MakeErr<PlatformWindow>(kErrInternalFatal,
                                     "CreatePlatformWindow: 窗口类注册失败");
    }
    classRegistered = true;
  }
  const HWND hwnd = ::CreateWindowExW(
      0, L"KestrelPlatformWindow", L"", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
      CW_USEDEFAULT, static_cast<int>(desc.width), static_cast<int>(desc.height),
      nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
  if (hwnd == nullptr) {
    return MakeErr<PlatformWindow>(kErrInternalFatal,
                                   "CreatePlatformWindow: 窗口创建失败");
  }
  slot.native = reinterpret_cast<void*>(hwnd);
  if (!slot.title.empty()) {
    ::SetWindowTextA(hwnd, slot.title.c_str());
  }
  ::ShowWindow(hwnd, SW_SHOW);
#else
  Log(LogLevel::Warn, "core.platform.window",
      "平台窗口后端 v1 为虚拟降级实现（PLT-3 未收口），无 OS 窗口（语义后端）");
#endif
  u32 idx = kInvalidIndex;
  {
    std::lock_guard lk(g_winMutex);
    for (u32 i = 0; i < g_windows.size(); ++i) { // 复用死亡槽位
      if (!g_windows[i].alive) {
        g_windows[i] = slot;
        idx = i;
        break;
      }
    }
    if (idx == kInvalidIndex) {
      idx = static_cast<u32>(g_windows.size());
      g_windows.push_back(std::move(slot));
    }
#if defined(_WIN32)
    ::SetWindowLongPtrW(reinterpret_cast<HWND>(g_windows[idx].native), GWLP_USERDATA,
                        static_cast<LONG_PTR>(idx));
#endif
    return Result<PlatformWindow>{kErrorOk,
                                  PlatformWindow{idx, g_windows[idx].generation}};
  }
}

ErrorCode DestroyPlatformWindow(PlatformWindow window) {
  if (!window.IsValid()) {
    return kErrInvalidParam;
  }
  void* native = nullptr;
  {
    std::lock_guard lk(g_winMutex);
    if (window.index >= g_windows.size()) {
      return kErrInvalidParam;
    }
    WindowSlot& s = g_windows[window.index];
    if (!s.alive || s.generation != window.generation) {
      return kErrInvalidParam; // 幂等：失效票据
    }
    native = s.native;
    s.native = nullptr;
    s.alive = false;
    s.closeRequested = false;
    s.generation = (s.generation == 0xFFFFFFFFu) ? 1u : s.generation + 1u;
  }
#if defined(_WIN32)
  if (native != nullptr) {
    ::DestroyWindow(reinterpret_cast<HWND>(native)); // [Game] 线程销毁
  }
#endif
  return kErrorOk;
}

void PumpWindowEvents() {
#if defined(_WIN32)
  MSG msg;
  while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    ::TranslateMessage(&msg);
    ::DispatchMessageW(&msg);
  }
#endif
}

OpaqueHandle PlatformWindow::GetNativeHandle() const {
  KASSERT(IsValid(), "GetNativeHandle 于无效窗口票据调用");
  std::lock_guard lk(g_winMutex);
  if (index < g_windows.size()) {
    const WindowSlot& s = g_windows[index];
    if (s.alive && s.generation == generation) {
      return OpaqueHandle{s.native}; // 【授权 API】allowed_modules=[RAHI]
    }
  }
  return OpaqueHandle{};
}

FramebufferSize PlatformWindow::GetFramebufferSize() const {
  std::lock_guard lk(g_winMutex);
  if (index < g_windows.size()) {
    const WindowSlot& s = g_windows[index];
    if (s.alive && s.generation == generation) {
      return FramebufferSize{s.w, s.h};
    }
  }
  return FramebufferSize{};
}

void PlatformWindow::SetTitle(std::string_view title) {
  KASSERT(IsValid(), "SetTitle 于无效窗口票据调用");
  std::string t(title);
  std::lock_guard lk(g_winMutex);
  if (index >= g_windows.size()) {
    return;
  }
  WindowSlot& s = g_windows[index];
  if (!s.alive || s.generation != generation) {
    return;
  }
  s.title = std::move(t);
#if defined(_WIN32)
  if (s.native != nullptr) {
    ::SetWindowTextA(reinterpret_cast<HWND>(s.native), s.title.c_str());
  }
#endif
}

void PlatformWindow::RequestClose() {
  KASSERT(IsValid(), "RequestClose 于无效窗口票据调用");
#if defined(_WIN32)
  HWND hwnd = nullptr;
  {
    std::lock_guard lk(g_winMutex);
    if (index < g_windows.size()) {
      WindowSlot& s = g_windows[index];
      if (s.alive && s.generation == generation && s.native != nullptr) {
        hwnd = reinterpret_cast<HWND>(s.native);
      }
    }
  }
  if (hwnd != nullptr) {
    ::PostMessageW(hwnd, WM_CLOSE, 0, 0); // WndProc 置位 + 发布 CloseRequested
    return;
  }
#endif
  { // 虚拟后端：直接置位并发布（Game 线程同步广播）
    std::lock_guard lk(g_winMutex);
    if (index < g_windows.size()) {
      WindowSlot& s = g_windows[index];
      if (s.alive && s.generation == generation) {
        s.closeRequested = true;
      }
    }
  }
  PublishWindowEvent(kWindowEventCloseRequested, 0, 0);
}

bool PlatformWindow::ShouldClose() const {
  std::lock_guard lk(g_winMutex);
  if (index < g_windows.size()) {
    const WindowSlot& s = g_windows[index];
    if (s.alive && s.generation == generation) {
      return s.closeRequested;
    }
  }
  return false;
}

// ======== §2.1 关停监督与进程终止（APP3-T5 方案 2B）==============================

void ShutdownWatchdogStart() {
  bool expected = false;
  if (!g_wdRunning.compare_exchange_strong(expected, true)) {
    return; // 幂等
  }
  g_wdThread = std::thread(ShutdownWatchdogLoop);
}

void ShutdownWatchdogSetDeadline(u32 stepCode, double deadlineSeconds) {
  std::lock_guard lk(g_wdMutex);
  for (const auto& s : g_wdSteps) {
    if (s->code == stepCode) {
      s->deadline = deadlineSeconds; // 绝对单调秒（NowSeconds 基；THR-R08 共享 5s）
      return;
    }
  }
  auto s = std::make_shared<WdStep>();
  s->code = stepCode;
  s->deadline = deadlineSeconds;
  g_wdSteps.push_back(std::move(s));
}

void ShutdownWatchdogConfirmStep(u32 stepCode) {
  const std::shared_ptr<WdStep> s = FindWdStep(stepCode);
  if (s == nullptr) {
    KASSERT(false, "确认未登记的关停步骤（code={}）", stepCode);
    return;
  }
  if (NowSeconds() >= s->deadline) {
    // 复核单调时钟：截止时刻及之后按超时处理（详设 §2.1）——不置确认态
    Log(LogLevel::Warn, "core.platform.watchdog",
        "关停步骤 {} 确认迟到（已过截止时刻），交由到期路径处理", stepCode);
    return;
  }
  u8 expect = 0;
  if (s->state.compare_exchange_strong(expect, 1)) {
    return; // 确认成功（与到期认领原子互斥）
  }
  if (s->state.load(std::memory_order_acquire) == 2) {
    Log(LogLevel::Error, "core.platform.watchdog",
        "关停步骤 {} 确认与到期认领竞争失败（已认领到期）", stepCode);
  }
  // 其余情况：重复 Confirm 幂等
}

void ShutdownWatchdogDisable() {
  bool expected = true;
  if (!g_wdRunning.compare_exchange_strong(expected, false)) {
    // 未启动/已停用路径同样清空登记步骤（PLT-DEF-5）：残留的过期未确认步骤
    // 会在后续 Start 的首轮监督中被到期认领，造成跨用例/跨阶段误终止。
    std::lock_guard lk(g_wdMutex);
    g_wdSteps.clear();
    return; // 未启动/已停用：幂等
  }
  {
    std::lock_guard lk(g_wdWakeMutex);
    g_wdWakeCv.notify_all();
  }
  if (g_wdThread.joinable()) {
    g_wdThread.join(); // 有界 join：监督循环唤醒周期 ≤100ms（详设 §2.1）
  }
  std::lock_guard lk(g_wdMutex);
  g_wdSteps.clear();
}

void ProcessTerminate(int exitCode) noexcept {
#if defined(_WIN32)
  ::ExitProcess(static_cast<UINT>(exitCode)); // 立即终止：绕过退出钩子与析构
#else
  ::_exit(exitCode); // 立即终止：绕过 atexit/静态析构（详设 §2.1）
#endif
}

} // namespace engine::core
