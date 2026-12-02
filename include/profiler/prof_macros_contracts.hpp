// =============================================================================
// Profiler/PF-A 叶子：打点宏与裁剪守卫契约（prof_macros_contracts）
// 详设路径：docs/profiler/prof_macros_contracts_detailed_design.md（v1.0，
//           评审通过+冻结落卷 2026-11-29，归档 MODULE2-LEAF-RELEASE.md）
// 契约锚点：profiler 模块详设 v1.3 §1.4/§1.5/§2.1/§2.2/§2.6/§2.7；
//           split_L1.md §3 PF-A 行（层内零出边，纯契约底座，本头 = 全模块唯一
//           跨模块契约头/被依赖面唯一 include 面）；
//           global_deps.md v1.4（profiler: [core] 全图唯一权威出边；12 条业务
//           →Profiler 显式允许观测边，回填后 13 条）；
//           宪法 v1.8（DEP-R01/R03/R09/R11/R12 · THR-R01/R03 · MEM-R01/R05/R08
//           · API-R01/R02/R04 · MemTag v1.2 Tag=Profiler）。
// 已内化决议：PF-ARB-1=A（MemTag=Profiler，本叶零分配面、记账空转）/
//             PF-ARB-2=B（专属采样线程归 PF-E，本叶零线程符号）/
//             PF-ARB-3=1A（三态③裁剪态仅落 Core 原语，链接产物 Profiler 实现
//             定义和引用均为零——核查单位=调用点个体而非宏种类，教训①）/
//             PF-ARB-9=②（导出落盘经 Core §2.9 统一 IO 投递通道归 PF-F，本叶
//             零落盘符号）。
// 上游依赖（唯一模块级上游 = Core）：core/base_types（Result/ErrorCode 通用段
//             0x0001/u32/u64/MemTag）；core/diag（§2.10 Zone 原语 BeginZone/
//             EndZone/ZoneCounter/ZoneGuard/kZoneMaxDepth=32）。
// 边界（详设 §1.2/§1.4）：不做打点记录写入（PF-B）/登记聚合（PF-C）/查询
//             （PF-D）/会话线程面（PF-E）/导出（PF-F）；零堆分配（MEM-R01）；
//             无平台条件编译（DEP-R03）；零线程创建符号（THR-R06）；零
//             文件系统/统一 IO 投递通道符号（PF-ARB-9）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/diag.hpp"

#include <span>
#include <string_view>

namespace engine::profiler {

// ---- §1.3 依赖面（详设）：层内零出边；模块级仅 Core；本头为业务方与 App/Editor
// ---- 顶层消费边的唯一 include 面（宏头保留下业务→Profiler 边为合法显式允许边，
// ---- DEP-R01 无豁免口径，裁剪与否均成立——详设 §1.5 硬红线③）。

// 详设计法 f64（与 core/runtime 别名同款；本叶值类型字段承载）。
using f64 = double;

// ---- §2 错误码 0x0010 段映射（v1-frozen；机读 = engine_rules error_segments）----
inline constexpr core::ErrorCode kProfilerErrorExportFailed = 0x0010'0001;      // 导出失败
inline constexpr core::ErrorCode kProfilerErrorNotEnabled = 0x0010'0002;        // 关断态请求
inline constexpr core::ErrorCode kProfilerErrorZoneTableFull = 0x0010'0003;     // Zone 注册表满
inline constexpr core::ErrorCode kProfilerErrorExportInProgress = 0x0010'0004;  // 并发导出冲突

// ---- §2 值类型（v1-frozen 面 + v1-evolving 字段只增；API-R01 值语义）----------

// Zone 注册句柄（v1-frozen）：值语义 u32（API-R01）；0 = 无效 id（裁剪态替身）；
// 注册表启动期只增、进程期稳定不回收（非 Handle<T>，无代际需求——PF-C §3 承载）。
using ZoneId = core::u32;
inline constexpr ZoneId kInvalidZoneId = 0;

// 单帧聚合统计（v1-evolving：字段只增；单一真值源，Input §2.5 对账同构）。
struct FrameStats {
    core::u32 frameIndex = 0;
    f64 frameMs = 0.0;
    core::u32 zoneRecordCount = 0;
    core::u32 droppedSamples = 0;
    core::u32 threadSlotUsed = 0;
    core::u32 zoneRegistered = 0;
};

// 预算条目（v1-evolving POD；值拷贝登记契约见 PF-D）。
struct BudgetEntry {
    core::u32 metricId = 0;
    f64 warnValue = 0.0;
};

// Profiler 配置（v1-evolving；实现归属 PF-E §2.3）。
// budgets span 生命周期契约（R2 P2-4）：Init 期一次性值拷贝登记，调用方允许栈上
// 临时 span，Init 返回后源 span 即可失效——执行面在 PF-D/PF-E，本叶仅类型承载。
struct ProfilerConfig {
    core::u32 frameRecordCapacity = 4096;
    core::u32 zoneTableCapacity = 256;
    core::u32 threadSlotCapacity = 32;
    core::u32 historyFrames = 600;
    bool enabledOnStart = false;
    std::span<const BudgetEntry> budgets;
    bool autoExportOnShutdown = false;
};

// Zone 聚合报告（不可变聚合树视图；v1-evolving：字段只增；快照值拷贝聚合，
// 句柄形态见 PF-D/PF-C；零跨模块句柄进出——§3 指针/引用约束）。
struct ZoneReportEntry {
    ZoneId zoneId = kInvalidZoneId;
    f64 totalMs = 0.0;      // 累计耗时
    core::u32 callCount = 0;      // 调用次数
    core::u64 counterTotal = 0;   // 计数器累计值
};
struct ZoneReport {
    std::span<const ZoneReportEntry> entries;
};

// 导出格式（v1-evolving；实现归属 PF-F）。
enum class ExportFormat : core::u8 { BinaryV1 };

// 事件载荷：性能预算突破（v1-evolving POD）。
struct PerfBudgetBreach {
    core::u32 metricId = 0;
    f64 value = 0.0;
    f64 warnValue = 0.0;
};

// 事件载荷：导出完成（v1-evolving POD）。path 指向导出目标路径存储，仅在事件
// 分发消费期有效（存储归 PF-F 承载；本叶仅类型定义，值语义拷贝，MEM-R08）。
struct ProfileExportFinished {
    bool ok = false;
    std::string_view path;
    core::ErrorCode code = core::kErrorOk;
};

// ---- RegisterZone 入口转发契约（v1-frozen 签名；登记动作本体归 PF-C）--------
// [Game]（业务模块 Init 期登记窗口，启动期单线程）。本叶承载契约形态与错误映射：
// 经 detail::BindZoneRegisterBody 注入接缝转发 PF-C ZoneRegisterBody（本叶层内
// 零出边——§1.4，接缝为唯一集成点）；转发失败（PF-C 注册表满）映射 0x0010_0003
// 返回调用方（详设 §5，不崩溃、已登记 ZoneId 全部不受影响）。ZoneId 值语义 u32
// （API-R01）；注册表启动期只增、进程期稳定不回收。裁剪态调用形态：
// PROF_GUARDED_EXPR(RegisterZone(name), ZoneId{0})——替身 0 为无效 id，裁剪态
// Core 打点使用静态调用点名称（详设 §2.2 替身口径）。
[[nodiscard]] ZoneId RegisterZone(std::string_view name);

// ---- 门控字接缝（internal；本叶唯一可变状态，存储 GateWord 归实现单元）--------
// [Any] 门控原子读：1 原子读（<5ns，人工硬约束②首要验收项 R2 P2-2 口径）；仅由
// 三态②宏展开最前置与 IsEnabled（PF-E）消费；非跨模块 API（不经守卫，实现单元
// 随裁剪整体排除——PF-ARB-3 方案 1A）。
[[nodiscard]] bool GateEnabledRead() noexcept;

// [Game]（PF-E SetEnabled 调用，原子翻转 release 语义，THR-R03 可见性：翻转后
// 宏展开读点即刻生效）；写权限唯一面——PF-B~PF-F 禁止触碰（split_L1 PF-E→PF-A
// 边唯一承载）。
void GateFlip(bool v) noexcept;

// ---- 三态打点宏与非宏守卫宏（v1-frozen 展开语义；PF-ARB-3 方案 1A）-----------
// 构建档位宏 KESTREL_PROF_TRIMMED（构建系统定义；同 NDEBUG/KESTREL_ASSERT_LEVEL
// 档位宏性质，非平台宏，DEP-R03 安全）：定义 = 三态③ 编译裁剪（仅落 Core §2.10
// 原语符号，链接产物 Profiler 实现定义和引用均为零）；未定义 = 三态①/②（同一
// 二进制：运行关断态由门控原子读前置承接，详见各宏）。

// 三态① 双通道并存的聚合内联路径注入接缝（internal，非对外契约面）：内联路径
// 落点 = PF-B ZoneTickBegin/End/CounterAdd（详设 §1.4/§4）。本叶层内零出边
// （§1.4），聚合通道由 PF-B 集成单元经构建定义注入；缺省空展开 = Core 单通道
// （运行语义不受影响；符号扫描口径：缺省展开零 Profiler 符号）。
#ifndef KESTREL_PROF_AGG_ZONE_BEGIN
#define KESTREL_PROF_AGG_ZONE_BEGIN(name)
#endif
#ifndef KESTREL_PROF_AGG_ZONE_END
#define KESTREL_PROF_AGG_ZONE_END(name)
#endif
#ifndef KESTREL_PROF_AGG_COUNTER
#define KESTREL_PROF_AGG_COUNTER(name, delta)
#endif
#ifndef KESTREL_PROF_AGG_FRAME_MARK
#define KESTREL_PROF_AGG_FRAME_MARK()
#endif

#define KESTREL_PROF_CAT2_INNER(a, b) a##b
#define KESTREL_PROF_CAT2(a, b) KESTREL_PROF_CAT2_INNER(a, b)

namespace detail {

// Zone RAII 守卫（三态① 展开承载；仅本头内由 PROF_ZONE 使用，非对外契约面）。
// 门控原子读为构造最前置（三态②：1 原子读 + 1 分支，<5ns 全宏展开全程，Core
// §2.10 原语调用点与聚合内联路径一并被跳过；零堆分配/零 syscall/零锁）；嵌套
// 深度 ≤32 由 Core §2.10 设施侧截断（kZoneMaxDepth 同口径）。裁剪构建整体
// 不参与展开（PROF_ZONE ③ 态仅落 Core 原语，本类无引用即零符号）。
#ifndef KESTREL_PROF_TRIMMED
class ProfZoneGuard {
public:
    explicit ProfZoneGuard(const char* name) noexcept {
        if (!GateEnabledRead()) {
            return; // 三态② 关断态：整体返回（Core 原语调用点一并跳过）
        }
        active_ = true;
        ::engine::core::BeginZone(name);    // 通道①：Core §2.10 Zone 原语
        KESTREL_PROF_AGG_ZONE_BEGIN(name);  // 通道②：聚合内联路径（PF-B 注入）
    }
    ~ProfZoneGuard() noexcept {
        if (!active_) {
            return;
        }
        KESTREL_PROF_AGG_ZONE_END(name_);
        ::engine::core::EndZone();
    }
    ProfZoneGuard(const ProfZoneGuard&) = delete;
    ProfZoneGuard& operator=(const ProfZoneGuard&) = delete;

private:
    [[maybe_unused]] const char* name_ = nullptr;
    bool active_ = false;
};
#endif // !KESTREL_PROF_TRIMMED

} // namespace detail

// ---- 三态打点宏（v1-frozen 展开语义；THR-R01 线程标注逐宏登记）---------------
// id 实参 = 调用点静态名称 token（编译期字符串化提供 Core 原语名称——详设 §5
// 替身口径；与 RegisterZone(name) 同名登记；未登记 ZoneId 打点在聚合内联路径
// 静默跳过 + 计数，映射面在本叶、计数落 PF-B）。PROF_ZONE 须处于语句位置
// （声明 RAII 守卫，作用域至块退出）。

// [Any] RAII 作用域打点（嵌套 ≤32，Core §2.10 同口径，超深由设施侧截断）。
// 三态③：展开 = 仅 Core §2.10 Zone 原语，零 Profiler 符号（PF-ARB-3 方案 1A）；
// 三态②：最前置门控原子读命中即整体返回。
#ifndef KESTREL_PROF_TRIMMED
#define PROF_ZONE(id)                                                                  \
    ::engine::profiler::detail::ProfZoneGuard KESTREL_PROF_CAT2(kProfZone_, __LINE__)(#id)
#else
#define PROF_ZONE(id)                                                                  \
    ::engine::core::detail::ZoneGuard KESTREL_PROF_CAT2(kProfZone_, __LINE__)(#id)
#endif

// [Any] 计数器聚合（DrawCall/实体数/队列深度）；三态②③ 同 PROF_ZONE 口径
// （关断态整体跳过 / 裁剪态仅 Core 原语）。
#ifndef KESTREL_PROF_TRIMMED
#define PROF_COUNTER(id, delta)                                                        \
    do {                                                                               \
        if (::engine::profiler::GateEnabledRead()) {                                   \
            ::engine::core::ZoneCounter(#id, static_cast<::engine::core::u64>(delta)); \
            KESTREL_PROF_AGG_COUNTER(#id, (delta));                                    \
        }                                                                              \
    } while (false)
#else
#define PROF_COUNTER(id, delta)                                                        \
    do {                                                                               \
        ::engine::core::ZoneCounter(#id, static_cast<::engine::core::u64>(delta));     \
    } while (false)
#endif

// [Game] 帧界标记（App 于 EndFrameSample 内隐式使用，不对外直接暴露调用点——
// 列于 ABI 总表备导出解析；固定名称打点）。三态②③ 同前。
#ifndef KESTREL_PROF_TRIMMED
#define PROF_FRAME_MARK()                                                              \
    do {                                                                               \
        if (::engine::profiler::GateEnabledRead()) {                                   \
            ::engine::core::ZoneCounter("prof_frame_mark", 1);                         \
            KESTREL_PROF_AGG_FRAME_MARK();                                             \
        }                                                                              \
    } while (false)
#else
#define PROF_FRAME_MARK()                                                              \
    do {                                                                               \
        ::engine::core::ZoneCounter("prof_frame_mark", 1);                             \
    } while (false)
#endif

// ---- 非宏守卫宏（v1-frozen；与打点宏同头，同受 PF-ARB-3 机读口径约束）--------
// [Any]（跟随被守卫调用点线程属性）。守卫覆盖面 = 全部跨模块非宏 API 调用点个体
// （详设 §2.2，教训①核查单位=调用点个体）：Init（替身 Result<void>{}）/
// Shutdown（空）/SetEnabled（空）/IsEnabled（替身 false）/BeginFrameSample/
// EndFrameSample（空）（PF-E）/RegisterZone（本叶，替身 ZoneId{0}）/
// QueryFrameStats（替身 FrameStats{}）/QueryZoneReport（空句柄）/
// QueryCounterValue（替身 0）/QueryFrameHistory（空 span）（PF-D）/
// ExportProfile（替身 Result<void>{}）（PF-F）。模块内部自调用不经守卫（守卫
// 只为跨模块调用点服务——详设 §2.2）。替身承载形态 = 直接替身表达式（PFA-T2
// 方案 A：展开透明，扫描口径唯一化）。
#ifndef KESTREL_PROF_TRIMMED
#define PROF_GUARDED(call_expr) (call_expr)
#define PROF_GUARDED_EXPR(call_expr, fallback) (call_expr)
#else
#define PROF_GUARDED(call_expr) (static_cast<void>(0))        // 空语句：零符号零残留
#define PROF_GUARDED_EXPR(call_expr, fallback) (fallback)     // 替身表达式：分支/赋值结构合法编译
#endif

// ---- internal（非对外契约面；详设 §2.3 RegisterZone 转发接缝）----------------
namespace detail {

// PF-C ZoneRegisterBody 登记体签名：kErrorOk = 成功并回填 out；非 kErrorOk =
// 转发失败（PF-C 注册表满），由 RegisterZone 统一映射 0x0010_0003（详设 §5）。
using ZoneRegisterBodyFn = core::ErrorCode (*)(std::string_view name, ZoneId& out) noexcept;

// [Game，PF-C Init 装配期] 登记体注入（PF-C→PF-A 集成接缝唯一写点；幂等覆盖）。
void BindZoneRegisterBody(ZoneRegisterBodyFn body) noexcept;

} // namespace detail

} // namespace engine::profiler
