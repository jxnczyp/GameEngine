// =============================================================================
// Core/memory 叶子：L1-2 分配器族（MemAlloc/MemFree/Tag 记账/GeneralHeap/
//                    FrameArena/PoolAllocator）
// 详设路径：docs/core/memory_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API 契约 / §3 所有权模型 / §4.1~§4.4 时序 / §5 失败表；
//           rules/engine_rules.yaml（THR-R01 线程标注 / MEM-R01 new/delete
//           白名单目录 src/core/memory/ / MEM-R02 Arena 跨帧禁令 / DEP-R01）
// 上游依赖：base_types 叶（MemTag 枚举 / Log / Result / KASSERT——已落地实现，
//           include "core/base_types.hpp"）；除此之外仅 C++ 标准库。
// 白名单注记：MEM-R01 规定引擎内 new/delete 直呼仅限 src/core/memory/ 内部——
//           本叶实现文件落于该白名单目录（实现内部使用，对外零泄漏）。
// MEM-3 已放行口径：16MB 应急储备分区于 GeneralHeapInit 期预扣固化，崩溃路径
//           ReserveEmergency = O(1) 指针/配额划拨，零分配零锁（异步信号安全）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"

#include <cstddef>
#include <thread>

namespace engine::core {

// ---- §2 MemStats（v1-evolving 只增）-----------------------------------------
// 值类型快照，不返回内部结构引用（详设 §3.4）。
struct MemStats {
  u64 liveBytes = 0;        // 该 Tag 当前存活字节
  u64 liveCount = 0;        // 该 Tag 当前存活分配次数
  u64 allocRatePerSec = 0;  // 当前 1s 窗口内该 Tag 分配次数（近似速率，详设 §8）
  u64 peakBytes = 0;        // 该 Tag 存活字节历史峰值
};

// ---- §2 ArenaOverflowStats（v1-evolving 只增；diag 打点轮询入口）------------
// 免除 memory→diag 反向边：diag 侧轮询本统计（详设 §1.3/§4.3）。
struct ArenaOverflowStats {
  u64 overflowAllocCount = 0;   // 溢出降级分配累计次数
  u64 overflowTotalBytes = 0;   // 溢出降级分配累计字节
};

// ---- §2 对外公开 API（v1-frozen 分配策略语义）--------------------------------

// [Any] 分配原语：失败返回 nullptr（不抛不 panic，详设 §5.1——调用方转
// Result::OutOfMemory，非 Fatal）；size==0 返回 nullptr；align 须为 2 的幂。
// Tag 记账无旁路（split 特化禁令）：全引擎唯一入口。
[[nodiscard]] void* MemAlloc(u64 size, u64 align, MemTag tag) noexcept;

// [Any] O(1) 释放；nullptr 为合法 no-op；重复释放/野指针 = DEBUG 断言。
void MemFree(void* ptr) noexcept;

// [Any] O(tag 数) 恒定（= kMemTagCount，单 Tag 原子读，无锁遍历）。
[[nodiscard]] MemStats MemQueryStats(MemTag tag) noexcept;

// [Any] 溢出计数/累计字节快照（diag 轮询打点入口，详设 §2）。
[[nodiscard]] ArenaOverflowStats QueryArenaOverflowStats() noexcept;

// ---- §2/§3.1 FrameArena（[Game]；绑定创建线程，单线程约束，DEBUG 断言）--------
// 布局：单个连续块（Init 时 MemAlloc，Tag=PerFrame）+ bump 指针 + SavePoint
// 栈式回滚 + 溢出链表（C-ARB-2 放行落点：容量耗尽降级 GeneralHeap）。
// 所有权：Arena 分配出的内存归 Arena；禁止跨线程共享同一实例（详设 §3.4）；
// 禁止 Arena 内存生命周期超过一帧（MEM-R02，溢出项指针同样 Reset 即失效）。
class FrameArena {
public:
  // 构造线程 = 绑定线程（单线程约束，DEBUG 违规断言，详设 §3.4）。
  FrameArena() noexcept : owner_(std::this_thread::get_id()) {}
  FrameArena(const FrameArena&) = delete;
  FrameArena& operator=(const FrameArena&) = delete;
  ~FrameArena(); // 兜底 Shutdown（前后两端显式契约不变，详设 §2）

  // [创建线程] O(1)（一次 MemAlloc）；失败返回 false（容量耗尽路径见 §5.1）。
  bool Init(u64 capacity_bytes);

  // [创建线程] 前后两端显式（详设 §2）；复位 bump + 回收溢出项 + 释放基础块。
  void Shutdown();

  // [创建线程] O(1) bump 热路径；容量耗尽 → Warn 日志 + 溢出计数 → 经
  // GeneralHeap 分配（Tag=PerFrame，C-ARB-2 放行落点）；彻底失败返回 nullptr。
  [[nodiscard]] void* Alloc(u64 size, u64 align);

  // [创建线程] O(1) + O(溢出项数)：复位 bump 并统一 MemFree 回收溢出项
  // （详设 §2）；溢出项指针自此失效（MEM-R02）。
  void Reset();

  // [创建线程] O(1) 栈式标记。
  struct SavePoint {
    const u8* bump = nullptr;
    void* overflow_head = nullptr;
  };
  [[nodiscard]] SavePoint SavePoint() noexcept;

  // [创建线程] O(1) + O(回滚越过溢出项数)：栈式回滚，回收标记之后的溢出项。
  void RestoreTo(struct SavePoint sp); // elaborated：成员函数名 SavePoint() 遮蔽同名嵌套类型

private:
  struct OverflowNode {
    OverflowNode* next = nullptr;
    void* raw = nullptr; // 底层 MemAlloc 原始指针（含节点头，统一 MemFree 回收）
  };

  void* AllocOverflow(u64 size, u64 align); // 溢出降级路径（详设 §4.3）
  void FreeOverflowUntil(void* stop_head);  // 回收链表至 stop_head（不含）
  void DebugCheckOwner(const char* api) const noexcept;

  u8* base_ = nullptr;      // 连续块基址（Tag=PerFrame，归本 Arena）
  u64 capacity_ = 0;        // 基础块容量
  u8* bump_ = nullptr;      // bump 分配指针（热点，详设 §6）
  OverflowNode* overflow_head_ = nullptr; // 溢出链表头（新项插头部）
  u64 overflow_bytes_ = 0;  // 本帧溢出累计字节（Reset 清零）
  std::thread::id owner_;   // 创建线程（DEBUG 单线程约束断言，详设 §3.4）
};

// ---- §2/§3.3 PoolAllocator<T>（[Game]；固定尺寸对象池）------------------------
// 空闲链 internal；T 必须满足固定尺寸；Free 后对象内存归池（禁止悬挂访问，
// 详设 §3.3）。池仅管理内存，不构造/析构 T（调用方 placement new 自理）。
template <typename T>
class PoolAllocator {
public:
  // tag 参数为块级 Tag 记账口径（详设未约定默认值，实现取 Temp 并允许配置，
  // 非新增接口面——见交付报告偏差说明）。
  explicit PoolAllocator(MemTag tag = MemTag::Temp) noexcept : tag_(tag) {}
  PoolAllocator(const PoolAllocator&) = delete;
  PoolAllocator& operator=(const PoolAllocator&) = delete;
  ~PoolAllocator(); // 释放全部块（调用方须先行保证无存活对象）

  // [Game] O(1)；空闲耗尽 → 内部扩容一轮；扩容失败返回 nullptr（详设 §5）。
  [[nodiscard]] T* Alloc();

  // [Game] O(1)；nullptr 为 no-op；归还后内存归池（详设 §3.3）。
  void Free(T* ptr) noexcept;

private:
  struct FreeNode {
    FreeNode* next = nullptr;
  };
  struct Block {
    Block* next = nullptr;
  };

  bool GrowOneBlock(); // 扩容一轮（详设 §5：池 Alloc 空闲耗尽路径）

  MemTag tag_;
  FreeNode* free_head_ = nullptr;   // 空闲链 internal（详设 §3.3）
  Block* blocks_ = nullptr;         // 块链表（析构统一释放）
  u64 next_block_objects_ = 64;     // 下一个扩容块的对象数（一轮翻倍）
  u64 live_count_ = 0;              // 存活对象数（DEBUG 自检用）
};

// ---- internal（非公共 API，由 runtime/diag 装配调用，详设 §2）-----------------
// kMemTagCount 镜像 base_types MemTag 枚举值数（机读权威 =
// rules/engine_rules.yaml mem_tag_enum，20 值）；新增 Tag 走 ARB-D06，此处须同步。
inline constexpr size_t kMemTagCount = static_cast<size_t>(MemTag::Streaming) + 1;

// 装配参数（详设 §4.1 GeneralHeapInit(profile)；runtime EngineConfig::AllocProfile
// 的 v1-evolving 字段以本结构为准做转换——memory 为 runtime 上游叶）。
struct AllocProfile {
  u64 generalHeapBytes = u64{64} << 20;      // 常规堆容量（含下述应急分区）
  u64 emergencyReserveBytes = u64{16} << 20; // 16MB 应急储备（MEM-3 预扣固化）
};

// 应急储备租借票据（详设 §2）：分区归 heap 所有，租借仅移交使用权；空租借 =
// 未 Init / 已租出（详设 §5：应急储备耗尽 → diag 侧降级最小快照）。
struct EmergencyPool {
  void* base = nullptr;
  u64 capacity = 0;
  [[nodiscard]] bool IsEmpty() const noexcept { return base == nullptr || capacity == 0; }
};

// 自检残留报告（详设 §4.4 GeneralHeapSelfCheck 返回值；v1-evolving 只增）。
struct TagResidualReport {
  u64 liveBytes[kMemTagCount] = {};
  u64 liveCount[kMemTagCount] = {};
  [[nodiscard]] bool HasResidual() const noexcept {
    for (size_t i = 0; i < kMemTagCount; ++i) {
      if (liveCount[i] != 0) {
        return true;
      }
    }
    return false;
  }
};

// [Game，Init 装配期] GeneralHeap 就绪 + 16MB 应急分区预扣固化（MEM-3 已放行
// B 口径）；返回 Result<void>，失败 = 基础设施不可用（runtime 唯一 Fatal 路径）。
// 重复 Init 拒绝。错误码为 internal 占位段值，正式登记须走父详设 §2.2
// guardian 闸门（见交付报告偏差说明）。
[[nodiscard]] Result<void> GeneralHeapInit(const AllocProfile& profile);

// [Game，Shutdown 装配期] MemTag 逐项残留统计；非零残留由调用方 Error 日志
// （不阻塞退出，诊断优先于强校验，详设 §5）。返回后 heap 随即销毁（详设 §4.4）。
[[nodiscard]] TagResidualReport GeneralHeapSelfCheck();

// [Any（含崩溃信号处理器上下文）] O(1) 指针/配额划拨，零分配零锁（异步信号
// 安全，MEM-3 已放行口径）。时序契约（memory↔diag，详设 §4.1）：仅可在
// GeneralHeapInit（预扣固化）→ diag 储备登记 → CrashReporterInstall 完成后的
// 崩溃信号上下文调用；Shutdown 期归还核销（分区随 heap 销毁一并回收）。
// 白名单消费者：base_types Log 后端、diag CrashReporter（名单登记于详设 §2，
// 扩展须评审）。
[[nodiscard]] EmergencyPool ReserveEmergency() noexcept;

} // namespace engine::core

// ---- PoolAllocator<T> 模板实现（头文件内联）-----------------------------------

namespace engine::core {

template <typename T>
PoolAllocator<T>::~PoolAllocator() {
  Block* b = blocks_;
  while (b != nullptr) {
    Block* next = b->next;
    MemFree(b); // 块整体归还（MEM-R01 白名单目录内实现）
    b = next;
  }
  blocks_ = nullptr;
  free_head_ = nullptr;
}

template <typename T>
T* PoolAllocator<T>::Alloc() {
  if (free_head_ == nullptr && !GrowOneBlock()) {
    return nullptr; // 扩容失败返回 nullptr（详设 §5）
  }
  FreeNode* node = free_head_;
  free_head_ = node->next;
  ++live_count_;
  return reinterpret_cast<T*>(node);
}

template <typename T>
void PoolAllocator<T>::Free(T* ptr) noexcept {
  if (ptr == nullptr) {
    return;
  }
  KASSERT(live_count_ > 0, "PoolAllocator 重复释放（无存活对象）");
  if (live_count_ == 0) {
    return; // Off 档防御路径
  }
  FreeNode* node = reinterpret_cast<FreeNode*>(ptr);
  node->next = free_head_;
  free_head_ = node;
  --live_count_;
}

template <typename T>
bool PoolAllocator<T>::GrowOneBlock() {
  // 扩容一轮：对象数翻倍封顶（详设 §5：内部扩容一轮，失败返回 nullptr）。
  const u64 count = next_block_objects_;
  next_block_objects_ = count < 4096 ? count * 2 : count;
  constexpr u64 kHeaderAlign = 64;
  const u64 slot_stride =
      (sizeof(T) > sizeof(FreeNode) ? sizeof(T) : sizeof(FreeNode));
  const u64 stride = (slot_stride + alignof(T) - 1) / alignof(T) * alignof(T);
  const u64 align = alignof(T) > kHeaderAlign ? alignof(T) : kHeaderAlign;
  const u64 header_bytes =
      (sizeof(Block) + align - 1) / align * align; // Block 头后按 align 对齐对象槽
  void* raw = MemAlloc(header_bytes + stride * count, align, tag_);
  if (raw == nullptr) {
    Log(LogLevel::Warn, "core.memory",
        "PoolAllocator 扩容失败（tag={} objects={} stride={}）", static_cast<u8>(tag_),
        count, stride);
    return false;
  }
  Block* block = static_cast<Block*>(raw);
  block->next = blocks_;
  blocks_ = block;
  u8* slot = static_cast<u8*>(raw) + header_bytes;
  for (u64 i = 0; i < count; ++i) { // 空闲链串起全部槽位
    FreeNode* node = reinterpret_cast<FreeNode*>(slot);
    node->next = free_head_;
    free_head_ = node;
    slot += stride;
  }
  return true;
}

} // namespace engine::core
