// =============================================================================
// RAHI-1 设备与能力 · internal 头（叶子内部消费面；非公共 ABI）
// 详设路径：docs/rahi/device_detailed_design.md（v1.2，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2（CreateDevice/DestroyDevice/QueryCaps/Backend_Select/
//           LeafHook_Register）、§3（RhiDevice 所有权/钩子表/AssembleCtx）、
//           §4.1（装配时序）/§4.4（销毁编排，v1.2 RAHI 收口确认义务）
// 装配机制：钩子注册（TW-DEV-1 登记备查，方案 A）——子叶→本叶单向注册，
//           本叶按序触发，保持边集 {2/3/4/5/6/7→1} 单向（本头零叶子头 include）。
// MemTag：本叶自有内存（RhiDevice 本体）记 Tag=RAHI（R-ARB-6 方案 A，MEM-R01）。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"

#include <atomic>
#include <thread>

namespace engine::rahi {

// ---- 装配阶段（钩子 stage；依序触发，销毁逆序）-------------------------------
enum class LeafStage : u8 {
  Resource = 0, // RAHI-2：四表/安全队列/账本构造
  FrameSync,    // RAHI-3：帧槽环/fence/semaphore 池
  Command,      // RAHI-4：per-slot 命令池/分派表
  Upload,       // RAHI-5：staging 块池/票据代际器
  Swapchain,    // RAHI-6：初始交换链（SurfaceLost → Result 返回）
  Stats,        // RAHI-7：聚合双缓冲/分桶表预分配
  Count_
};
inline constexpr u32 kLeafStageCount = static_cast<u32>(LeafStage::Count_);

// ---- 装配上下文（AssembleCtx 字段 v1-evolving，internal 档位）----------------
struct AssembleContext {
  GpuCaps caps{};              // 能力只读快照（装配期定稿）
  QueueFamilyMap queueMap{};   // §5.4 退化合并后队列映射
  core::OpaqueHandle window{}; // Core 授权句柄（仅转发，本叶零执行）
  u32 maxInFlightFrames = 2;   // 已校验 ∈ {2,3}
};

// 钩子签名：Init 装配 / Teardown 逆序销毁（子叶实现，本叶触发）
using LeafInitHook = core::ErrorCode (*)(RhiDevice* device, const AssembleContext& ctx);
using LeafTeardownHook = void (*)(RhiDevice* device);

// =============================================================================
// RhiDevice：模块自有不透明接口对象（API-R01；State 定义 internal）
// 本叶仅持：能力快照/队列映射/后端实例/装配参数/叶子状态槽（opaque blob 注册表）
// ——禁止持有任何子叶内部状态指针（详设 §3：本叶只见钩子与 Caps 快照）
// =============================================================================
struct RhiDevice {
  GpuCaps caps{};
  QueueFamilyMap queueMap{};
  IBackend* backend = nullptr; // 归本叶创建/销毁；其余叶子经接缝触达，禁止直接持有
  RhiBackend backendKind = RhiBackend::Null;
  u32 maxInFlightFrames = 2;
  bool debugLabels = false;
  bool assembling = false;   // 装配期标记（CreateDevice 窗口内为 true）
  std::thread::id ownerThread; // CreateDevice 线程（[Game]；FlushIdle 白名单校验用）
  void* leafState[kLeafStageCount] = {}; // opaque blob，归各叶子所有（装配钩子写入）
  std::atomic<u32> frameCounter{0};      // 帧计数（屏障令牌/观测用；FrameBegin 递增）
  u32 currentFrameSlot = 0;              // 当前渲染帧槽（RAHI-3 FrameBegin 维护；
                                         // RAHI-2 安全队列记账只读，时序归 RAHI-3）
};

// ---- 钩子注册（子叶在各自实现 TU 静态注册；[装配期前] 调用，非线程 API）-------
// stage 重复注册 = DEBUG 断言 + 覆盖拒绝（返回 false）；成功返回 true。
[[nodiscard]] bool LeafHook_Register(LeafStage stage, LeafInitHook init, LeafTeardownHook teardown);

// ---- 叶子内部消费面 -----------------------------------------------------------
// 取叶子 opaque 状态槽（子叶各自内部头内联封装，本叶不做类型解释）
[[nodiscard]] inline void* LeafState_Get(RhiDevice* device, LeafStage stage) noexcept {
  return device->leafState[static_cast<u32>(stage)];
}
inline void LeafState_Set(RhiDevice* device, LeafStage stage, void* state) noexcept {
  device->leafState[static_cast<u32>(stage)] = state;
}

} // namespace engine::rahi
