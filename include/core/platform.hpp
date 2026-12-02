// =============================================================================
// Core/platform 叶子：L1-8 平台层 —— 一切平台差异的唯一吸收落点
// 详设路径：docs/core/platform_detailed_design.md（v1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外公开 API 契约（§2.1 窗口 / §2.2 文件系统 / §2.3 动态库
//           与路径 / §2.4 时钟基元 / §2.1 关停监督与进程终止）/ §3 所有权模型 /
//           §4 关键时序 / §5 失败表；
//           rules/engine_rules.yaml（THR-R01 线程标注 / THR-R04 IO 线程边界 /
//           THR-R06 线程创建白名单 src/core/platform/ / THR-R08 关停监督与
//           ProcessTerminate(3) / DEP-R03 平台条件编译宏唯一白名单目录 /
//           authorization_lists：Core.PlatformWindow.GetNativeHandle → [RAHI]）
// 上游依赖：core/base_types（Result/Log/KASSERT/ErrorCode，Core 段 0x0001_xxxx）、
//           core/memory（MemAlloc/MemFree 记账分配）、core/eventbus（窗口事件与
//           Watch 回调经 Game 线程事件队列投递）——严格单向；除此之外仅
//           C++ 标准库 + OS API。
// DEP-R03：平台条件编译宏（_WIN32 / __APPLE__ / Linux）仅出现于本叶实现文件
//           src/core/platform/；本头文件零平台宏。
// 线程标注（THR-R01，逐函数见下）：时钟基元 / Paths [Any]；窗口非查询接口、
//           Watch/Unwatch、动态库装载、关停监督 [Game]；FileSystem 阻塞原语
//           [IO 线程专用]（THR-R04，DEBUG 违规断言）。
// 伪签名具象化注记（逐条登记于交付报告，非契约变更）：
//   - ReadFileBlocking/ListDirectory 的 allocator 形参 → MemTag（memory 叶公开
//     分配面唯一入口 MemAlloc(size, align, tag)；释放经 OwnedBuffer::Free）；
//   - GetFramebufferSize() -> (u32 w, u32 h) → FramebufferSize 值结构；
//   - Paths type → struct Paths 静态成员族（无状态）；
//   - 详设 §4/§5 明确约定、§2 未列伪签名的装配/销毁/事件泵/关停监督接口
//     （窗口创建销毁、PumpWindowEvents、UnloadDynamicLibrary、ShutdownWatchdog*、
//     ProcessTerminate），按 §4/§5 语义具象化，未新增契约外能力。
// =============================================================================
#pragma once

#include "core/base_types.hpp"
#include "core/memory.hpp"

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace engine::core {

// ---- §2.4 时钟基元（v1-frozen；供 diag/jobs/runtime）--------------------------
// [Any] 单调时钟（steady 口径）；<100ns 量级热路径（详设 §6：diag Zone 打点与
// jobs watchdog 依赖其低开销）。无状态。
// PLT-5 权衡注记：v1 取候选 A（std::chrono::steady_clock 全平台统一，tick =
// steady 纳秒）；候选 B（QPC/mach_absolute_time 直通）待 guardian 收口。
[[nodiscard]] double NowSeconds() noexcept;  // [Any] 单调秒（steady 口径）
[[nodiscard]] u64 CpuTick() noexcept;     // [Any] 打点用（steady 纳秒计）
[[nodiscard]] double CpuTickToSeconds(u64 tick) noexcept; // [Any] 纳秒恒定换算率

// ---- §2.1 OpaqueHandle（授权通道交付的原生句柄值类型）------------------------
// 仅经授权 API（GetNativeHandle，allowed_modules=[RAHI]）交付且仅值传递（详设 §3）。
struct OpaqueHandle {
  void* ptr = nullptr;
};
static_assert(std::is_trivially_copyable_v<OpaqueHandle>,
              "OpaqueHandle 须 trivially copyable（值传递授权通道，详设 §3）");

// ---- §2.1 窗口事件 typeTag 数据契约（详设 §2.1 事件行具象化）------------------
// 事件经 eventbus 入队（EventId 由本叶在首个窗口创建时注册，事件名见下）：
//   "core.platform.window.size_changed" / "core.platform.window.focus_lost" /
//   "core.platform.window.focus_gained" / "core.platform.window.close_requested"
// payload 布局：WindowSizeChanged = { u32 w; u32 h }（8 字节）；其余三事件 payload 为空。
inline constexpr u16 kWindowEventSizeChanged    = 1;
inline constexpr u16 kWindowEventFocusLost      = 2;
inline constexpr u16 kWindowEventFocusGained    = 3;
inline constexpr u16 kWindowEventCloseRequested = 4;

// ---- §2.1/§4 窗口装配值结构（详设 §4 装配期创建 / §5 创建失败转 Result）--------
struct WindowDesc { // v1-evolving 装配参数（父 §2.12 能力查询字段只增口径）
  u32 width = 1280;
  u32 height = 720;
  std::string_view title;
};
struct FramebufferSize { // GetFramebufferSize() -> (u32 w, u32 h) 具象化
  u32 w = 0;
  u32 h = 0;
};

// ---- §2.2 FileInfo（v1 运行时结构，无持久化格式，详设 §7）---------------------
struct FileInfo {
  u64 size = 0;  // 字节数（目录恒 0）
  u64 mtime = 0; // Unix 秒（system_clock 口径）
  bool isDir = false;
};

// ---- §2.2/§3 OwnedBuffer（所有权值语义：分配器 + 尺寸）------------------------
// 内存经 MemAlloc（携带 tag 记账）分配、MemFree 归还；拷贝 = 深拷贝（值语义，
// 使 Result<OwnedBuffer> 的 TryUnwrap/ValueOr 拷贝路径安全）；移动 = 转移所有权。
// ListDirectory 字节块布局（v1，运行时结构，格式归数据模块，详设 §7）：
//   [u32 count][count × 记录]，记录 = { u64 size; u64 mtime; u8 isDir;
//   u32 nameLen; nameLen 字节 UTF-8 名（不含 NUL）}，字段连续无对齐填充。
struct OwnedBuffer {
  u8* data = nullptr;
  u64 size = 0;
  MemTag tag = MemTag::Temp;

  OwnedBuffer() noexcept = default;
  ~OwnedBuffer();
  OwnedBuffer(const OwnedBuffer& other);            // 深拷贝（值语义）
  OwnedBuffer& operator=(const OwnedBuffer& other); // 深拷贝赋值
  OwnedBuffer(OwnedBuffer&& other) noexcept;        // 所有权转移
  OwnedBuffer& operator=(OwnedBuffer&& other) noexcept;
  void Free() noexcept; // [Any] 经引擎堆归还（MemFree）；幂等
};

// ---- §2.2 Watch 票据与回调（句柄化票据，复用代际语义，详设 §3）----------------
// 回调对象生命周期归调用方；Unwatch 后不再投递（详设 §3）。
struct WatchToken {
  u32 index = 0xFFFFFFFFu;
  u32 generation = 0; // 代际 0 保留 Null 语义（MEM-R04 同构）

  [[nodiscard]] bool IsValid() const noexcept {
    return index != 0xFFFFFFFFu && generation != 0;
  }
  static constexpr WatchToken Null() noexcept { return WatchToken{}; }
};

enum class WatchEventKind : u8 { Modified, Removed };

// 回调签名收值参数（跨线程投递边界，详设 §3）；回调在 Game 线程执行
// （经 eventbus S0 派发投递，详设 §4）。
struct WatchEvent {
  WatchToken token;
  WatchEventKind kind = WatchEventKind::Modified;
  std::string path; // 监视根目录下的相对名（v1 非递归监视）
};
using WatchCallback = std::function<void(WatchEvent)>;

// ---- §2.3 LibHandle（句柄化票据，复用代际语义，详设 §3）-----------------------
struct LibHandle {
  u32 index = 0xFFFFFFFFu;
  u32 generation = 0;

  [[nodiscard]] bool IsValid() const noexcept {
    return index != 0xFFFFFFFFu && generation != 0;
  }
  static constexpr LibHandle Null() noexcept { return LibHandle{}; }
};

// ---- §2.1 PlatformWindow（内部句柄不外泄的票据类型）---------------------------
// 票据（弱句柄）值语义可拷贝；原生窗口实例归本叶内部表所有；创建/销毁由 App
// 装配期与调用序经本叶 API 完成（详设 §4），窗口事件经 eventbus 入队（§2.1）。
struct PlatformWindow {
  u32 index = 0xFFFFFFFFu;
  u32 generation = 0;

  [[nodiscard]] bool IsValid() const noexcept {
    return index != 0xFFFFFFFFu && generation != 0;
  }
  static constexpr PlatformWindow Null() noexcept { return PlatformWindow{}; }

  // 【授权 API】allowed_modules=[RAHI]（rules/engine_rules.yaml
  // authorization_lists；其余模块调用违规）。[Any]
  [[nodiscard]] OpaqueHandle GetNativeHandle() const;

  // [Any]
  [[nodiscard]] FramebufferSize GetFramebufferSize() const;

  // [Game]
  void SetTitle(std::string_view title);
  void RequestClose();
  [[nodiscard]] bool ShouldClose() const;
};

// ---- §2.2 FileSystem（阻塞 IO 原语族）----------------------------------------
// 阻塞原语族 [IO 线程专用]（THR-R04：仅 IO 线程调用，DEBUG 违规断言）；Watch/
// Unwatch [Game]。无状态原语族 → 静态成员具象化（伪签名 type FileSystem）。
struct FileSystem {
  // [IO 线程专用] 失败 → Core 段错误码（NotFound / OutOfMemory），不重试（§5.1）。
  [[nodiscard]] static Result<OwnedBuffer> ReadFileBlocking(std::string_view path,
                                                            MemTag tag);
  // [IO 线程专用] 全量覆盖写；失败 → Core 段错误码（磁盘满/权限 → InternalFatal
  // 段承载，具名 IO 码登记待 guardian 闸门）。
  [[nodiscard]] static ErrorCode WriteFileBlocking(std::string_view path,
                                                   std::span<const u8> bytes);
  // [IO 线程专用]
  [[nodiscard]] static Result<FileInfo> QueryFileInfo(std::string_view path);
  // [IO 线程专用] 字节块内含 FileInfo 记录（布局见 OwnedBuffer 注）；所有权归
  // 调用方（经 tag 记账分配、OwnedBuffer::Free 释放）。
  [[nodiscard]] static Result<OwnedBuffer> ListDirectory(std::string_view path,
                                                         MemTag tag);
  // [Game] 热重载文件监视；回调投递 Game 线程事件队列（eventbus S0 派发）；
  // 后端不可用/路径非法返回 Null 票据 + Warn（降级不致命，§5）。v1 轮询后端
  // （§9 PLT-2 候选 B 降级口径）。
  [[nodiscard]] static WatchToken Watch(std::string_view path, WatchCallback callback);
  // [Game] 幂等；Unwatch 后不再投递（详设 §3）。
  static void Unwatch(WatchToken token);
};

// ---- §2.9 统一 IO 投递通道（PF-9 ② 落定增补回灌，2026-11-29；v1-evolving 只增）----
// 增补回灌注记：工单包 ⑪~⑲ 签名级增补（2026-11-29）晚于本叶 v1 冻结，本节为增补
// 面落位（split_L1.md L1-8 platform 叶职责映射 =「§2.9 全部」）；本叶既有公开面
// 零改动。通道内部 = 有界细锁队列 + 固定容量预分配缓冲池（零堆分配，单块峰值
// 可控，容量常量见 src/core/platform/io_channel.cpp）；写盘执行面复用本叶
// FileSystem 阻塞原语，由 Asset IO 线程（资源模块自建）周期驱动 internal 泵
// platform_detail::IoChannelPump（C-ARB-6 划界：Core 不自建线程）。
// PF-F（4A）回执契约：Pending 包含取消请求已发出但执行尚未停止的状态；Done 或
// 终态 Err 只在对应票据的后台访问已结束时发布，包括文件提交或撤销清理；已接单
// 票据须保持可轮询至消费侧确认终态；未获票据的投递失败不产生后台工作。
// 错误码口径：满载/Pending 承载 = 0x0001_0008（Core 通用段 Busy，详设 §2.9/§4.4；
// Core 段无具名宿主，字面量 + 锚点注释，消费先例 = profiler/export_chain
// kIoSubmitPending）。

// 投递票据（值语义；Owner=Core 投递通道；代际索引句柄，MEM-R04 同构 Watch 票据）
struct IoSubmitToken {
  u32 index = 0xFFFFFFFFu;
  u32 generation = 0; // 代际 0 保留 Null 语义（MEM-R04 同构）

  [[nodiscard]] bool IsValid() const noexcept {
    return index != 0xFFFFFFFFu && generation != 0;
  }
  static constexpr IoSubmitToken Null() noexcept { return IoSubmitToken{}; }
};

// [Any] 通用后台落盘投递设施：入队后由 Core IO 执行面在 IO 线程完成写盘
// （THR-R04 边界），投递点立即返回零阻塞（O(1) 入队 <1µs 口径，详设 §6；队列
// 有界，满载 → 0x0001_0008 Busy，调用方下帧重试投递；未获票据的投递失败不产生
// 后台工作）。写盘内容投递时拷贝入通道内部缓冲（零调用方 span 生命周期依赖）；
// 单块峰值受通道预分配容量约束，超限（路径/字节）→ 0x0001_0002 InvalidParam。
[[nodiscard]] Result<IoSubmitToken> IoSubmitWrite(std::string_view path,
                                                  std::span<const u8> bytes);

// [Any] 有界轮询完成态（Pending/Done/Err——错误码透传；无完成回调派发面，对齐
// Job"无完成回调"契约决策，调用方经轮询感知，THR-R08 有界）。三态承载映射：
//   Pending = 0x0001_0008（Core 通用段 Busy 承载，PF-F 4A 回执契约；含取消请求
//             已发出但执行尚未停止的状态）；
//   Done    = kErrorOk（写盘已完成，含文件提交）；
//   Err     = 其余非零码（写盘失败错误码透传，含失败清理完成后的终态）。
// 票据代际校验防复用误轮询：失效/已被复用票据回退 Pending 承载值（不静默丢弃，
// 消费侧经 THR-R08 截止时间兜底）。
[[nodiscard]] ErrorCode IoSubmitPoll(IoSubmitToken token);

// ---- §2.3 Paths（[Any]；EngineRoot 定位后惰性求值，详设 §4）--------------------
struct Paths {
  static std::string_view EngineRoot();   // [Any]
  static std::string_view AssetsRoot();   // [Any]
  static std::string_view UserdataRoot(); // [Any]
  static std::string_view CacheRoot();    // [Any]
};

// ---- §2.3 动态库（[Game]；插件装配用，App 依赖）--------------------------------
// 失败两态：NotFound（路径）/ NotSupported（格式）（详设 §5）。
[[nodiscard]] Result<LibHandle> LoadDynamicLibrary(std::string_view path);
// [Game] 卸载语义（详设 §4 销毁序：App 装配层负责调用）；幂等，失效票据 =
// InvalidParam。
[[nodiscard]] ErrorCode UnloadDynamicLibrary(LibHandle handle);

// [Game] App 装配期；失败（尺寸非法/后端创建失败）→ Result 错误码（§5）。
[[nodiscard]] Result<PlatformWindow> CreatePlatformWindow(const WindowDesc& desc);
// [Game] 窗口销毁由 App 调用序决定（详设 §4）；幂等，失效票据 = InvalidParam。
[[nodiscard]] ErrorCode DestroyPlatformWindow(PlatformWindow window);
// [Game] 每帧窗口事件泵入队（详设 §4 每帧更新；调用点由 App 驱动）。
void PumpWindowEvents();

// ---- §2.1 关停监督与进程终止（APP3-T5 方案 2B）---------------------------------
// APP-3 只调用启动/设置截止时间/确认步骤完成/停用；状态与监督线程句柄由本叶
// 持有，跨过 Core::Shutdown 存活，直到 APP-3 有界 join 确认（详设 §2.1）。
// 截止时间 = 绝对单调秒（NowSeconds 基；THR-R08：共享 5 秒单调时钟截止时间，
// APP-3 以 NowSeconds()+5.0 设置）。
void ShutdownWatchdogStart(); // [Game/App 主控线程] 启动监督线程（幂等）
void ShutdownWatchdogSetDeadline(u32 stepCode, double deadlineSeconds); // [Game]
void ShutdownWatchdogConfirmStep(u32 stepCode); // [Game] 确认与到期认领原子互斥；
                                                // 复核单调时钟，截止时刻及之后
                                                // 按超时处理（详设 §2.1）
void ShutdownWatchdogDisable(); // [Game] 停用（有界 join 确认）；幂等

// 不返回的平台原语（详设 §2.1）：调用 OS 立即终止，绕过退出钩子与析构；
// watchdog 到期认领后执行 ProcessTerminate(3)（THR-R08）。
[[noreturn]] void ProcessTerminate(int exitCode) noexcept;

// ---- internal（非公开契约面）--------------------------------------------------
namespace platform_detail {

// 资源模块（Asset）IO 线程启动时登记当前线程为 IO 线程（THR-R04 违规断言的
// 登记入口；白名单登记待办随 Asset 叶收口，非对外契约）。
void MarkCurrentThreadAsIO() noexcept;

// §2.9 统一 IO 投递通道 internal 泵（C-ARB-6 划界：Core 不自建线程——本接口即
// 消费面接缝，由 Asset IO 线程周期驱动，非 Core 自建）。[IO 线程专用]（THR-R01
// 标注；THR-R04 违规断言经 FileSystem::WriteFileBlocking 内部既有断言承接）。
// 有界步进：单次至多消费 max_entries 条待写盘项（每条一次阻塞写盘），返回实际
// 消费条数；队列空时立即返回 0（零阻塞，无自旋/睡眠等待）。
u32 IoChannelPump(u32 max_entries);

} // namespace platform_detail

} // namespace engine::core
