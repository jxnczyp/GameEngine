// =============================================================================
// Profiler/PF-A 实现单元：门控原子字 + RegisterZone 入口转发（纯契约底座）
// 详设路径：docs/profiler/prof_macros_contracts_detailed_design.md（v1.0 冻结落卷）
// 裁剪口径（PF-ARB-3 方案 1A）：本 TU 为三态②实现单元（GateEnabledRead 存储），
// 裁剪构建（KESTREL_PROF_TRIMMED）整体排除——链接产物零 Profiler 实现定义和引用。
// 零分配面（MemTag=Profiler 记账空转，PF-ARB-1 方案 A）：本 TU 零堆分配（MEM-R01）、
// 零锁、零 syscall；零线程创建（THR-R06，唯一线程面 = PF-E）；零平台条件编译
// （DEP-R03，时钟原语经 Core 注入）；零 FileSystem/IO 投递符号（PF-ARB-9 方案②，
// 落盘唯一接缝 = PF-F）。
// =============================================================================

#include "profiler/prof_macros_contracts.hpp"

#include <atomic>
#include <type_traits>

namespace engine::profiler {
namespace {

// ---- §3 数据模型：门控字 GateWord（本叶唯一可变状态）-------------------------
// PFA-T1 方案 A：独立 cache line 对齐（防 13 条观测边多线程写侧伪共享——详设 §6
// 风险③/§9 权衡；<5ns 关断门控预算的结构性防护）。进程期静态存储，出厂 false =
// 关断态（§4：零构造时序依赖，Init 前即存在，即零开销口径的编译期保证位）；
// 写点唯一 = GateFlip（PF-E SetEnabled）。
struct GateWord {
    alignas(64) std::atomic<bool> enabled{false};
};

GateWord s_gate;

// ---- RegisterZone 转发目标接缝存储（PF-C 注入；详设 §2.3/§4 转发时序）--------
detail::ZoneRegisterBodyFn s_zoneRegisterBody = nullptr;  // 出厂未注入

} // namespace

// ---- §3 POD 契约静态断言（MEM-R08：跨边界值类型必须 trivially copyable）------
static_assert(std::is_trivially_copyable_v<FrameStats>, "MEM-R08: FrameStats must be trivially copyable");
static_assert(std::is_trivially_copyable_v<BudgetEntry>, "MEM-R08: BudgetEntry must be trivially copyable");
static_assert(std::is_trivially_copyable_v<ZoneReportEntry>, "MEM-R08: ZoneReportEntry must be trivially copyable");
static_assert(std::is_trivially_copyable_v<PerfBudgetBreach>, "MEM-R08: PerfBudgetBreach must be trivially copyable");
static_assert(std::is_trivially_copyable_v<ProfileExportFinished>, "MEM-R08: ProfileExportFinished must be trivially copyable");
static_assert(alignof(GateWord) == 64, "PFA-T1 方案 A: GateWord 独立 cache line 对齐");

// ---- internal 接缝：PF-C 登记体注入（头 detail 声明；PF-C Init 装配期调用）----
void detail::BindZoneRegisterBody(ZoneRegisterBodyFn body) noexcept {
    s_zoneRegisterBody = body;
}

// ---- [Game] RegisterZone 入口转发（详设 §2.3 v1-frozen 签名）-----------------
// 契约形态与 0x0010_0003 错误映射在本叶；登记动作本体归 PF-C ZoneRegisterBody。
// 启动期单线程窗口（业务 Init 期）；仅以 string_view 值进入（禁持有调用方任何
// 指针/引用——§3，值拷贝登记在 PF-C 侧）；失败不崩溃、已登记 ZoneId 不受影响。
ZoneId RegisterZone(std::string_view name) {
    if (s_zoneRegisterBody == nullptr) {
        return kInvalidZoneId;  // 接缝未注入（Init 前/裁剪集成）：无效 id 语义，零状态扰动
    }
    ZoneId id = kInvalidZoneId;
    if (s_zoneRegisterBody(name, id) != core::kErrorOk) {
        // 转发失败（PF-C 注册表满）→ 映射 0x0010_0003 返回调用方（详设 §5；
        // 合法 ZoneId 为注册表槽位小值，与错误映射值域不相交）。
        return static_cast<ZoneId>(kProfilerErrorZoneTableFull);
    }
    return id;
}

// ---- [Any] 门控原子读（三态② 宏展开最前置消费点；1 原子读 + <5ns）------------
// 零堆分配/零 syscall/零锁（人工硬约束②）；acquire 语义承接 GateFlip release
//（THR-R03 可见性契约：SetEnabled 翻转后宏展开读点即刻生效）。
bool GateEnabledRead() noexcept {
    return s_gate.enabled.load(std::memory_order_acquire);
}

// ---- [Game] 门控翻转（写权限唯一面 = PF-E SetEnabled）-------------------------
// release 语义保证翻转对各观测边读点即刻生效（THR-R03）；PF-B~PF-F 禁止触碰
// （split_L1 PF-E→PF-A 边唯一承载）。SetEnabled(true) 重启聚合无状态重建（详设 §5）。
void GateFlip(bool v) noexcept {
    s_gate.enabled.store(v, std::memory_order_release);
}

} // namespace engine::profiler
