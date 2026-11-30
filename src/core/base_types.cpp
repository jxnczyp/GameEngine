// =============================================================================
// Core/base_types 叶子：故障表达原语实现（Log 后端 + 断言失败汇聚点）
// 详设路径：docs/core/base_types_detailed_design.md（v1.1，已冻结落卷）
// 契约锚点：详设 §2.4/§4.1/§4.3/§4.4/§5；rules/engine_rules.yaml（THR-R06：
//           本叶零线程创建，互斥串行化输出为后端线程安全口径，详设 §4.3）
// 后端形态：BT-1 开放项，当前=同步串行输出（控制台 + 可选文件；崩溃快照一致
//           性优先，详设 §9 BT-1 方案 A 口径）；文件写失败降级 stderr/控制台，
//           连续失败静默丢弃防日志风暴（详设 §5）。
// =============================================================================

#include "core/base_types.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>

namespace engine::core {

namespace {

std::mutex g_backend_mutex;              // 后端串行化（详设 §4.3：任意线程 Log）
FILE* g_file_sink = nullptr;             // 可选文件后端（LogInit 开启）
bool g_file_disabled = false;            // 连续失败后静默丢弃（防日志风暴，详设 §5）
u32 g_file_fail_streak = 0;
constexpr u32 kMaxConsecutiveFileFailures = 8;
std::atomic<int> g_min_level{static_cast<int>(LogLevel::Trace)};

const char* LevelTag(LogLevel level) noexcept {
  switch (level) {
    case LogLevel::Trace:
      return "TRACE";
    case LogLevel::Debug:
      return "DEBUG";
    case LogLevel::Info:
      return "INFO";
    case LogLevel::Warn:
      return "WARN";
    case LogLevel::Error:
      return "ERROR";
    case LogLevel::Fatal:
      return "FATAL";
  }
  return "?????";
}

// 控制台输出（Warn 以上走 stderr 降级通道）；文件后端尽力而为，写失败计数，
// 连续失败达阈值后静默停用文件通道（消息已由控制台/stderr 承接，详设 §5）。
void EmitLine(LogLevel level, const std::string& line) noexcept {
  std::FILE* console = (level >= LogLevel::Warn) ? stderr : stdout;
  std::fwrite(line.data(), 1, line.size(), console);
  std::fputc('\n', console);
  std::fflush(console); // 同步串行口径：逐条 flush 保证崩溃快照一致（BT-1）
  if (g_file_sink != nullptr && !g_file_disabled) {
    // 每消息恰好一行：行内容后追加单个 '\n' 行终止符（详设 §8 日志-并发行
    // 「每消息恰好一行，无截断拼接」，文件行数 = 消息数；控制台路径同样单 '\n'）
    const bool body_ok =
        std::fwrite(line.data(), 1, line.size(), g_file_sink) == line.size();
    const bool nl_ok = std::fputc('\n', g_file_sink) != EOF;
    if (!body_ok || !nl_ok || std::fflush(g_file_sink) != 0) {
      ++g_file_fail_streak;
      if (g_file_fail_streak >= kMaxConsecutiveFileFailures) {
        g_file_disabled = true; // 静默丢弃，不再尝试文件通道（防日志风暴）
      }
    } else {
      g_file_fail_streak = 0;
    }
  }
}

} // namespace

LogLevel LogMinLevel() noexcept {
  return static_cast<LogLevel>(g_min_level.load(std::memory_order_relaxed));
}

bool LogInit(LogLevel min_level, std::string_view file_path) noexcept {
  std::lock_guard<std::mutex> lock(g_backend_mutex);
  g_min_level.store(static_cast<int>(min_level), std::memory_order_relaxed);
  if (!file_path.empty()) {
    if (g_file_sink != nullptr) {
      std::fclose(g_file_sink);
      g_file_sink = nullptr;
    }
    const std::string path(file_path);
    g_file_sink = std::fopen(path.c_str(), "ab"); // 追加模式
    g_file_disabled = false;
    g_file_fail_streak = 0;
    if (g_file_sink == nullptr) {
      return false; // 文件打开失败：降级控制台（详设 §5），不抛异常
    }
  }
  return true;
}

void LogShutdown() noexcept {
  std::lock_guard<std::mutex> lock(g_backend_mutex);
  if (g_file_sink != nullptr) {
    std::fflush(g_file_sink); // flush 后关闭（详设 §4.4）
    std::fclose(g_file_sink);
    g_file_sink = nullptr;
  }
  g_file_disabled = false;
  g_file_fail_streak = 0;
  std::fflush(stdout);
  std::fflush(stderr);
}

void LogWrite(LogLevel level, std::string_view channel, std::string_view message) noexcept {
  if (static_cast<int>(level) < g_min_level.load(std::memory_order_relaxed)) {
    return;
  }
  // 时间戳与行拼装、输出全程在互斥锁内（std::localtime 非线程安全；
  // 后端串行化口径 = 详设 §4.3，锁外仅完成 std::format 消息格式化）
  std::lock_guard<std::mutex> lock(g_backend_mutex);
  const auto now = std::chrono::system_clock::now();
  const std::time_t tt = std::chrono::system_clock::to_time_t(now);
  const long ms_part = static_cast<long>(
      std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch())
          .count() %
      1000);
  std::tm tmv{};
  if (const std::tm* tmp = std::localtime(&tt); tmp != nullptr) {
    tmv = *tmp;
  }
  char clock_buf[16];
  std::strftime(clock_buf, sizeof(clock_buf), "%H:%M:%S", &tmv);

  // 行格式：[HH:MM:SS.mmm][LEVEL][channel] message
  char head_buf[32];
  std::snprintf(head_buf, sizeof(head_buf), "[%s.%03ld][%s]", clock_buf, ms_part,
                LevelTag(level));
  std::string line;
  line.reserve(32 + channel.size() + message.size() + 4);
  line.append(head_buf);
  line.push_back('[');
  line.append(channel.data(), channel.size());
  line.append("] ", 2);
  line.append(message.data(), message.size());

  EmitLine(level, line);

  if (level == LogLevel::Fatal) {
    std::fflush(nullptr); // 全流 flush 后终止进程（详设 §4.4）；崩溃报告由 diag
                          // 叶 SIGABRT 信号处理器承接——本叶零反向边
    std::abort();
  }
}

// ---- 断言失败汇聚点（detail，非对外契约）------------------------------------

namespace detail {

void AssertFailMsg(LogLevel level, const char* tag, const char* expr, const char* file,
                   int line, std::string_view msg) noexcept {
  Log(level, "core.assert", "[{}] {} —— {} ({}:{})", tag, expr, msg, file, line);
  // DEBUG 中断进调试器（详设 §5）；SIGABRT 由 diag 信号处理器承接崩溃报告。
  std::abort();
}

void VerifyFail(std::string_view msg) noexcept {
  Log(LogLevel::Fatal, "core.verify", "{}", msg); // Fatal：输出后 LogWrite 内终止
}

} // namespace detail

} // namespace engine::core
