// =============================================================================
// Core/base_types 叶子：L1-1 公共类型源与故障表达原语
// 详设路径：docs/core/base_types_detailed_design.md（v1.1，已冻结落卷 2026-11-29，
//           工单包 ⑥ BT-3 决议注记回填）
// 契约锚点：父详设 docs/core_module_detailed_design.md §2.1/§2.2/§2.3 仅枚举/
//           §2.5/§2.12/§3.1/§3.2/§5.2 Verify 调用点边界/§8 句柄 Result 行；
//           split_L1.md §3（L1-1，Core 内 DAG 拓扑序第 1 位，零模块内依赖）；
//           rules/engine_rules.yaml（THR-R01 线程标注 / MEM-R04 句柄代际 /
//           API-R04 错误不静默 / API-R06 当帧同步点指针 / DEP-R01 Core→* banned）
// 冻结面：Handle<T> 布局与 Null 语义、HandleTable<T> 全组语义（本叶唯一实现点）、
//         Result<T> 布局与 Unwrap RELEASE 禁用语义、ErrorCode 分段登记表宿主、
//         MemTag 枚举值、Log/LogLevel/KASSERT/Verify 故障表达原语
//         —— 均在本叶唯一定义；语义改动 = 冻结违约（详设 §1.1/§1.2）。
// 依赖：仅 C++ 标准库；零模块内依赖（Core 内 DAG 最底层，split §3）；
//       零引擎模块 include（DEP-R01）；零平台 OS 条件编译宏（DEP-R03，
//       NDEBUG/KESTREL_ASSERT_LEVEL 为构建档位宏，非平台宏）。
// 线程：HandleTable 全组 [Owner 主控线程]（构造线程即 Owner，DEBUG 违规断言，
//       详设 §8 并发-句柄表用例）；其余接口 [Any]；Log 后端线程安全
//       （互斥串行化输出，详设 §4.3）。
// 故障表达：Verify/KASSERT 失败 = 日志 + std::abort()（SIGABRT 由 diag 叶信号
//       处理器承接崩溃报告——本叶零反向边，仅判定失败+记录+终止，详设 §4.4）。
// =============================================================================

#pragma once

#include <cstdint>
#include <cstdlib>
#include <format>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace engine::core {

// ---- 整型别名（详设计法 u8/u32 对应实现类型）--------------------------------
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---- §2.2 ErrorCode（v1-frozen）--------------------------------------------
// 分段表承父详设 §2.2，本叶为登记表宿主（唯一权威）；机读镜像 =
// rules/engine_rules.yaml error_segments。新模块申请新段必须登记父详设 §2.2
// （详设 §7）。0 = OK（kErrorOk）；已登记段：0x000B Animation / 0x000C Input /
// 0x000D Audio / 0x000E UI / 0x000F Network / 0x0010 Profiler / 0x0011
// Navigation / 0x0012 Localization / 0x0013 Streaming。
using ErrorCode = u32;
inline constexpr ErrorCode kErrorOk = 0;

// ---- §2.3 MemTag 枚举（v1-frozen 冻结面，唯一归属本叶）-----------------------
// 枚举值定义唯一归属本叶；任何变更走 ARB-D06 流程，禁止其他叶私增枚举值
// （详设 §2.3 / split §7 移交说明）。
// 版本注记：v1.1 冻结面 = 前 11 值（PerFrame..Scene，ARB-D06 增补 RAHI/Scene，
// 工单包 ⑥ BT-3 决议维持紧凑位段、拒绝扩展位预留）；v1.2 增补后 9 值
// （Animation..Streaming，宪法 v1.5，ARB-D06 同批决议，工单包 ⑪~⑲，2026-11-29，
// 归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；机读权威 =
// rules/engine_rules.yaml mem_tag_enum，既有 11 值与编号次序不变）。
// 本实现按机读唯一事实源 20 值落码（偏差登记见交付报告）。
enum class MemTag : u8 {
  PerFrame,
  Asset,
  ECS,
  Renderer,
  Physics,
  Editor,
  String,
  Temp,
  Serialization,
  RAHI,
  Scene,
  Animation,
  Input,
  Audio,
  UI,
  Network,
  Profiler,
  Navigation,
  Localization,
  Streaming,
};

// ---- §2.4 LogLevel（v1-frozen）---------------------------------------------
enum class LogLevel : u8 { Trace, Debug, Info, Warn, Error, Fatal };

// ---- §2.4 日志原语（[Any]）--------------------------------------------------
// internal 原语（非对外契约）：当前日志级别，供 Log 级别判定短路（详设 §6
// <10ns/次）。Init 前默认控制台后端 + Trace 级（早期日志不静默）。
LogLevel LogMinLevel() noexcept;

// internal 原语（非对外契约）：Log 后端初始化，由 runtime 叶在 Core::Init 编排
// 中调用（详设 §4.1）。file_path 非空时增开文件后端（追加模式）；
// 文件打开失败返回 false 并降级控制台（详设 §5），不影响控制台输出。
bool LogInit(LogLevel min_level, std::string_view file_path = {}) noexcept;

// internal 原语（非对外契约）：Log 后端关停，flush 后关闭（详设 §4.4，
// 由 runtime 编排调用）。
void LogShutdown() noexcept;

// internal 原语（非对外契约）：格式化后消息的统一汇聚点（sink）。
// 后端线程安全：互斥串行化输出（详设 §4.3）；Fatal 输出后终止进程
// （std::abort()，崩溃报告由 diag 叶 SIGABRT 信号处理器承接——零反向边，§4.4）。
void LogWrite(LogLevel level, std::string_view channel, std::string_view message) noexcept;

// [Any] 日志（详设 §2.4）：fmt 形参为 string_view 语义（std::format_string
// 编译期校验的 string_view 包装，非裸指针，详设 §3.4）；级别判定短路在先。
template <typename... Args>
inline void Log(LogLevel level, std::string_view channel,
                std::format_string<Args...> fmt, Args&&... args) noexcept {
  if (static_cast<u8>(level) < static_cast<u8>(LogMinLevel())) {
    return; // 级别判定短路（详设 §6：日志不进帧预算热点）
  }
  LogWrite(level, channel, std::format(fmt, std::forward<Args>(args)...));
}

// ---- 断言失败汇聚点（internal detail，非对外契约）----------------------------
namespace detail {

// 统一失败路径：日志 + std::abort()。DEBUG 中断进调试器（详设 §5）；SIGABRT
// 由 diag 信号处理器承接崩溃报告（详设 §4.4 零反向边）。
void AssertFailMsg(LogLevel level, const char* tag, const char* expr,
                   const char* file, int line, std::string_view msg) noexcept;
void VerifyFail(std::string_view msg) noexcept;

// 带格式化消息的断言失败（[[noreturn]]）。
template <typename... Args>
[[noreturn]] inline void AssertFail(LogLevel level, const char* tag, const char* expr,
                                    const char* file, int line,
                                    std::format_string<Args...> fmt, Args&&... args) noexcept {
  AssertFailMsg(level, tag, expr, file, line, std::format(fmt, std::forward<Args>(args)...));
  std::abort(); // [[noreturn]] 契约兜底：AssertFailMsg 实际必终止，此处不可达
}
[[noreturn]] inline void AssertFail(LogLevel level, const char* tag, const char* expr,
                                    const char* file, int line,
                                    std::string_view msg = {}) noexcept {
  AssertFailMsg(level, tag, expr, file, line, msg);
  std::abort(); // [[noreturn]] 契约兜底：AssertFailMsg 实际必终止，此处不可达
}

} // namespace detail

// ---- §2.4 Verify（v1-frozen，[Any]）----------------------------------------
// RELEASE 也生效的硬断言；失败 = Fatal 日志 + 进程终止（详设 §2.4/§4.4/§5）。
inline void Verify(bool cond) noexcept {
  if (!cond) [[unlikely]] {
    detail::VerifyFail("Verify 失败：Fatal 终止进程（崩溃报告由 diag 承接，详设 §4.4）");
  }
}
template <typename... Args>
inline void Verify(bool cond, std::format_string<Args...> fmt, Args&&... args) noexcept {
  if (!cond) [[unlikely]] {
    detail::VerifyFail(std::format(fmt, std::forward<Args>(args)...));
  }
}

// ---- §2.4 KASSERT（v1-frozen，[Any]）---------------------------------------
// DEBUG 必然生效；RELEASE 由 KESTREL_ASSERT_LEVEL 构建开关决定：
//   0=Off（全部编译期剔除） / 1=Minimal / 2=Full。
// Minimal/Full 档当前使全部 KASSERT 生效（内存安全类超集口径——Minimal 集合
// 收窄为 BT-4 开放权衡项，决议后随构建定义收窄，本叶接口面不变）。
#if !defined(NDEBUG)
#define KASSERT(cond, ...)                                                                          \
  do {                                                                                              \
    if (!(cond)) {                                                                                  \
      ::engine::core::detail::AssertFail(::engine::core::LogLevel::Error, "KASSERT", #cond,         \
                                         __FILE__, __LINE__ __VA_OPT__(, ) __VA_ARGS__);            \
    }                                                                                               \
  } while (false)
#else
#if !defined(KESTREL_ASSERT_LEVEL)
#define KESTREL_ASSERT_LEVEL 1 // RELEASE 默认 Minimal 档
#endif
#if KESTREL_ASSERT_LEVEL >= 1
#define KASSERT(cond, ...)                                                                          \
  do {                                                                                              \
    if (!(cond)) {                                                                                  \
      ::engine::core::detail::AssertFail(::engine::core::LogLevel::Error, "KASSERT", #cond,         \
                                         __FILE__, __LINE__ __VA_OPT__(, ) __VA_ARGS__);            \
    }                                                                                               \
  } while (false)
#else
#define KASSERT(cond, ...) ((void)0)
#endif
#endif

// ---- §2.2 Result<T>（v1-frozen）--------------------------------------------
// 布局 { ErrorCode(4B); T }（详设 §3.2）；值语义自带；禁止堆上持有（用完即弃）。
// Unwrap 仅 DEBUG 可用，RELEASE 编译期禁用（调用点改 TryUnwrap/ValueOr；
// 实现口径 = 删除符号，BT-5 开放项，决议后如改编译期属性标记接口面不变）。
template <typename T>
struct Result {
  ErrorCode error = kErrorOk;
  T value{}; // T 须可默认构造（Err 时值域为 T{}，调用方以 error 判定）

  [[nodiscard]] bool IsOk() const noexcept { return error == kErrorOk; } // [Any]
  [[nodiscard]] bool IsErr() const noexcept { return error != kErrorOk; } // [Any]

#ifndef NDEBUG
  // 仅 DEBUG 可用（详设 §2.2）；Err 状态调用 = 违规断言。
  [[nodiscard]] T Unwrap() const {
    if (IsErr()) {
      detail::AssertFail(LogLevel::Error, "Result", "IsOk", __FILE__, __LINE__,
                         "Unwrap 于 Err 状态调用（code={:#x}）；RELEASE 调用点必须改用 "
                         "TryUnwrap/ValueOr（详设 §2.2，BT-5）",
                         error);
    }
    return value;
  }
#endif

  // [Any][RELEASE 安全]：Ok 时 out=value 返回 kErrorOk；Err 时返回错误码。
  [[nodiscard]] ErrorCode TryUnwrap(T& out) const {
    if (IsOk()) {
      out = value;
      return kErrorOk;
    }
    return error;
  }

  // [Any]：Err 时记 Warn（错误不静默，API-R04）；返回 fallback。
  [[nodiscard]] T ValueOr(T fallback) const {
    if (IsOk()) {
      return value;
    }
    Log(LogLevel::Warn, "core.result", "ValueOr 于 Err 状态回退 fallback（code={:#x}）", error);
    return fallback;
  }
};

// void 特化（详设 §8 测试清单「Result-异常：void 特化」）：无值域，
// TryUnwrap 无 out 参，返回值即结果（kErrorOk=成功）。
template <>
struct Result<void> {
  ErrorCode error = kErrorOk;

  [[nodiscard]] bool IsOk() const noexcept { return error == kErrorOk; } // [Any]
  [[nodiscard]] bool IsErr() const noexcept { return error != kErrorOk; } // [Any]

#ifndef NDEBUG
  void Unwrap() const {
    if (IsErr()) {
      detail::AssertFail(LogLevel::Error, "Result", "IsOk", __FILE__, __LINE__,
                         "Unwrap 于 Err 状态调用（code={:#x}）；RELEASE 调用点必须改用 "
                         "TryUnwrap（详设 §2.2，BT-5）",
                         error);
    }
  }
#endif

  [[nodiscard]] ErrorCode TryUnwrap() const noexcept { return error; } // [Any][RELEASE 安全]
};

// [Any] 构造原语。MakeErr 的 ctx 经 Log 输出（API-R04 错误不静默，详设 §2.2，
// Result.MakeErr→Log 强耦合在本叶内消解，不产生跨叶边）。
template <typename T>
[[nodiscard]] Result<T> MakeOk(T value) {
  return Result<T>{kErrorOk, std::move(value)};
}
[[nodiscard]] inline Result<void> MakeOk() noexcept {
  return Result<void>{};
}

template <typename T>
Result<T> MakeErr(ErrorCode code, std::string_view ctx) {
  Log(LogLevel::Error, "core.result", "MakeErr code={:#x} ctx={}", code, ctx);
  return Result<T>{code, T{}};
}
template <>
inline Result<void> MakeErr<void>(ErrorCode code, std::string_view ctx) {
  Log(LogLevel::Error, "core.result", "MakeErr code={:#x} ctx={}", code, ctx);
  return Result<void>{code};
}

// ---- §2.1 Handle<T>（v1-frozen）--------------------------------------------
// 8 bytes / align 4 / trivially copyable（详设 §2.1）；句柄为弱票据，表归
// Owner 模块（详设 §3.1）；禁止从句柄推导裸指针后跨同步点持有（MEM-R03/API-R06）。
inline constexpr u32 kHandleInvalidIndex = 0xFFFFFFFFu;

template <typename T>
struct Handle {
  u32 index = kHandleInvalidIndex;
  u32 generation = 0; // MEM-R04：强制携带 gen 字段，API 封死裸索引访问

  // [Any]：index != INVALID && gen != 0（详设 §2.1）。
  [[nodiscard]] bool IsValid() const noexcept {
    return index != kHandleInvalidIndex && generation != 0;
  }

  // 常量句柄 {0xFFFFFFFF, 0}。类内 constexpr 变量在自身类型未完整处非法，
  // 静态成员函数形式同 math 叶先例（2026-11-30 主会话编译验证口径）。
  static constexpr Handle Null() noexcept { return Handle{}; }
};

template <typename T>
[[nodiscard]] constexpr bool operator==(Handle<T> a, Handle<T> b) noexcept {
  return a.index == b.index && a.generation == b.generation;
} // operator!= 经 C++20 相等运算符重写合成

static_assert(sizeof(Handle<int>) == 8 && alignof(Handle<int>) == 4 &&
                  std::is_trivially_copyable_v<Handle<int>>,
              "Handle<T> 契约：8 bytes / align 4 / trivially copyable（详设 §2.1）");

// ---- §2.1 HandleTable<T>（v1-frozen，Owner 模块内部专用工具类）---------------
// 【禁止跨模块公共 API】（父详设 §2.1 / X09 定性）；生命周期归 Owner 模块，
// 随 Owner 创建/销毁，本叶不持有全局表实例（详设 §3.3）。
// 线程：全组 [Owner 主控线程]——构造线程即 Owner，DEBUG 违规断言（详设 §8）。
// T 须可默认构造：Acquire 不携带值（契约 fn Acquire() -> Handle<T> 无参），
// 复用槽位沿用旧值域，Owner 须在当帧同步点内经 TryGet/GetUnsafe 写入初值。
// 内部布局 internal 不承诺 ABI（详设 §3.3；BT-2 开放项，当前=平铺槽位数组+
// 空闲链，引擎 allocator 绑定随 memory 叶落定后替换，稳态零分配不变）。
namespace detail {

inline constexpr u32 kMaxGeneration = 0xFFFFFFFFu;   // 代际 0 保留给 Null 语义
inline constexpr u32 kMaxHandleSlots = 0xFFFFFFFEu;  // index=INVALID 保留

// internal：Compact 前必须 Publish 槽位迁移事件的 DEBUG 校验挂钩（C-ARB-4
// 放行落点；事件系统契约落定前由测试/事件 glue 经此注册探针，非对外契约）。
// 探针返回 true = 调用方已在编译期标记的帧同步点完成 Publish。
using CompactPublishProbe = bool (*)();
inline CompactPublishProbe& CompactPublishProbeSlot() noexcept {
  static CompactPublishProbe probe = nullptr;
  return probe;
}
inline void SetCompactPublishProbe(CompactPublishProbe probe) noexcept {
  CompactPublishProbeSlot() = probe;
}

} // namespace detail

template <typename T>
class HandleTable {
public:
  HandleTable() noexcept : owner_thread_(std::this_thread::get_id()) {}
  HandleTable(const HandleTable&) = delete;
  HandleTable& operator=(const HandleTable&) = delete;

  // [Owner 主控线程] O(1) 摊还；耗尽返回 Null 并 Warn（非 Fatal，详设 §5）。
  Handle<T> Acquire() {
    DebugCheckOwner("Acquire");
    u32 index;
    if (free_head_ != kHandleInvalidIndex) {
      index = free_head_;
      free_head_ = slots_[index].next_free;
      slots_[index].alive = true; // 代际已在 Release 时递增
    } else if (slots_.size() >= detail::kMaxHandleSlots) {
      Log(LogLevel::Warn, "core.handletable", "HandleTable 耗尽（{} 槽位），Acquire 返回 Null",
          detail::kMaxHandleSlots);
      return Handle<T>::Null();
    } else {
      index = static_cast<u32>(slots_.size());
      Slot s{};
      s.generation = 1; // 代际 0 保留给 Null 语义（MEM-R04）
      s.alive = true;
      slots_.push_back(s);
    }
    ++alive_count_;
    return Handle<T>{index, slots_[index].generation};
  }

  // [Owner 主控线程] O(1)；代际递增；重复释放 = 违规断言（详设 §2.1；
  // 内存安全类断言，Minimal 档仍生效，BT-4 口径）；代际回绕 Warn 不中断（§5）。
  void Release(Handle<T> h) noexcept {
    DebugCheckOwner("Release");
    if (!h.IsValid() || h.index >= slots_.size()) {
      KASSERT(false, "Release 非法句柄（index={}，gen={}）", h.index, h.generation);
      return;
    }
    Slot& s = slots_[h.index];
    KASSERT(s.alive && s.generation == h.generation,
            "HandleTable 重复释放/代际失效句柄（index={}，gen={}）", h.index, h.generation);
    if (!s.alive || s.generation != h.generation) {
      return; // Off 档防御路径：不破坏代际账本
    }
    if (s.generation == detail::kMaxGeneration) {
      s.generation = 1u; // 0 保留给 Null 语义，回绕重置为 1
      Log(LogLevel::Warn, "core.handletable",
          "Handle 代际回绕（≥2^32 次释放，index={}）——告警不中断（详设 §5）", h.index);
    } else {
      ++s.generation;
    }
    s.alive = false;
    s.next_free = free_head_;
    free_head_ = h.index;
    --alive_count_;
  }

  // [Owner 主控线程] O(1)；失效返回 nullptr（MEM-R04 代际校验）；返回指针仅限
  // 当帧同步点内使用，禁止缓存 T*（API-R06，详设 §3.4）。
  [[nodiscard]] T* TryGet(Handle<T> h) noexcept {
    DebugCheckOwner("TryGet");
    if (!h.IsValid() || h.index >= slots_.size()) {
      return nullptr;
    }
    Slot& s = slots_[h.index];
    if (!s.alive || s.generation != h.generation) {
      return nullptr;
    }
    return &s.value;
  }

  // [Owner 主控线程] O(1)；DEBUG 校验，RELEASE 无校验零分支（详设 §6 热点函数，
  // 全引擎热路径）。【本叶唯一实现点】其他叶禁止复刻该语义（详设 §2.1）。
  [[nodiscard]] T& GetUnsafe(Handle<T> h) noexcept {
    DebugCheckOwner("GetUnsafe");
    Slot& s = slots_[h.index];
#ifndef NDEBUG
    KASSERT(h.IsValid() && h.index < slots_.size(), "GetUnsafe 非法句柄（index={}，gen={}）",
            h.index, h.generation);
    KASSERT(s.alive && s.generation == h.generation,
            "GetUnsafe 代际校验失败（index={}，gen={}，DEBUG 全校验）", h.index, h.generation);
#endif
    return s.value;
  }

  // [Owner 主控线程] O(n)；仅限编译期标记的帧同步点，调用前必须 Publish 槽位
  // 迁移事件（C-ARB-4 放行落点，DEBUG 探针校验，detail::SetCompactPublishProbe）；
  // 分帧 Compact 策略归各 Owner 模块，本叶不设策略（详设 §2.1/§4.2）。
  // 迁移槽位代际递增：迁移前旧句柄 TryGet 必然失效（详设 §8「Compact 后旧句柄
  // 失效」）；空闲槽位整体回收，索引空间紧凑重排。
  void Compact() {
    DebugCheckOwner("Compact");
#ifndef NDEBUG
    if (detail::CompactPublishProbeSlot() != nullptr) {
      KASSERT(detail::CompactPublishProbeSlot()(),
              "Compact 前必须 Publish 槽位迁移事件（C-ARB-4，详设 §2.1）");
    }
#endif
    u32 write = 0;
    for (u32 read = 0; read < slots_.size(); ++read) {
      Slot& s = slots_[read];
      if (!s.alive) {
        continue;
      }
      if (write != read) {
        slots_[write] = std::move(s);
        Slot& moved = slots_[write];
        moved.generation = (moved.generation == detail::kMaxGeneration)
                               ? 1u
                               : moved.generation + 1u;
      }
      ++write;
    }
    slots_.resize(write); // BT-2 布局 internal，不承诺 ABI
    free_head_ = kHandleInvalidIndex;
    alive_count_ = write;
  }

private:
  struct Slot {
    T value{};
    u32 generation = 1;
    u32 next_free = kHandleInvalidIndex;
    bool alive = false;
  };

  void DebugCheckOwner(const char* api) const noexcept {
#ifndef NDEBUG
    if (std::this_thread::get_id() != owner_thread_) {
      detail::AssertFail(LogLevel::Error, "HandleTable", "owner-thread", __FILE__, __LINE__,
                         "{} 必须在 Owner 主控线程调用（详设 §2.1/§8）", api);
    }
#else
    (void)api;
#endif
  }

  std::vector<Slot> slots_;
  u32 free_head_ = kHandleInvalidIndex;
  u32 alive_count_ = 0;
  std::thread::id owner_thread_; // 构造线程 = Owner 主控线程
};

} // namespace engine::core
