// =============================================================================
// Core/memory 叶子：分配器族实现（GeneralHeap + Tag 记账 + FrameArena 溢出降级）
// 详设路径：docs/core/memory_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 API 契约 / §3 所有权 / §4.1~§4.4 时序 / §5 失败降级表 /
//           §6 性能预算；rules/engine_rules.yaml（THR-R01 / MEM-R01 / DEP-R01）
// 白名单注记：本文件位于 MEM-R01 白名单目录 src/core/memory/——引擎内 new/delete
//           （及 malloc/free 等 OS 分配原语）直呼仅允许本目录，本文件为唯一落点；
//           对外一律经 MemAlloc/MemFree 原语（Tag 记账无旁路，split 特化禁令）。
// GeneralHeap 选型注记：MEM-1 未落定（维持待权衡），internal 布局不承诺 ABI——
//           当前按候选 C（简单分级隔离 freelist + 大块直通）实现，语义冻结面
//           （MemAlloc/FrameArena/Pool v1-frozen）不受影响。
// Tag 记账并发注记：MEM-2 未落定，当前按候选 A（每 Tag 全局原子计数，无锁查询）
//           实现；heap 结构本身互斥锁串行化（分配主要服务加载期，详设 §6）。
// =============================================================================

#include "core/memory.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>

namespace engine::core {

namespace {

// ---- 分配头（internal，不承诺 ABI；MemFree 依赖其定位 Tag/尺寸/回收路径）------
constexpr u32 kAllocMagic = 0x4D454D31u; // "MEM1"：DEBUG 野指针/重复释放探测
constexpr u32 kLargeClass = 0xFFFFu;     // 大块直通路径标记（cls 域）

struct AllocHeader {
  u32 magic = 0;
  u32 tag = 0;      // MemTag 值（记账与自检）
  u64 size = 0;     // 用户请求字节数（记账口径）
  u32 cls = 0;      // 小对象分级索引或 kLargeClass
  u32 pad = 0;
  void* raw = nullptr; // 大块路径的 OS 层原始指针（小对象路径为 nullptr）
};
static_assert(sizeof(AllocHeader) == 32, "分配头 32B：小对象块 32 对齐切分前提");

// ---- 小对象分级表（internal；对齐 MEM-1 候选 C 的简单分级口径）---------------
constexpr u32 kSmallClassCount = 9;
constexpr u64 kClassPayload[kSmallClassCount] = {16, 32, 64, 128, 256, 512,
                                                 1024, 2048, 4096};
constexpr u64 kMinAlign = 16;  // 分配头 32B 对齐口径下的最小用户对齐
constexpr u64 kMaxAlign = 65536;

// ---- heap 全局状态（互斥锁串行化；生命周期由 GeneralHeapInit/SelfCheck 编排）--
std::mutex g_heap_mutex;
u8* g_heap_base = nullptr;   // 常规堆连续块基址（OS 层一次分配，详设 §3.2）
u8* g_heap_bump = nullptr;   // 常规区 bump 指针
u8* g_heap_limit = nullptr;  // 常规区上界（= base + total - emergency，预扣固化）
bool g_heap_init = false;
void* g_class_free[kSmallClassCount] = {}; // 各级空闲链（侵入式，存于块内）

// ---- Tag 记账（MEM-2 候选 A：每 Tag 原子计数；MemQueryStats 无锁 O(1)）--------
std::atomic<u64> g_tag_live_bytes[kMemTagCount] = {};
std::atomic<u64> g_tag_live_count[kMemTagCount] = {};
std::atomic<u64> g_tag_peak_bytes[kMemTagCount] = {};
std::atomic<u64> g_tag_window_count[kMemTagCount] = {};    // 当前 1s 窗口分配数
std::atomic<u64> g_tag_window_start_ms[kMemTagCount] = {}; // 窗口起点（近似速率）

// ---- 溢出统计（diag 轮询入口数据源，详设 §4.3）--------------------------------
std::atomic<u64> g_overflow_alloc_count{0};
std::atomic<u64> g_overflow_total_bytes{0};

// ---- 应急储备（MEM-3 已放行：Init 预扣固化分区；租借 = O(1) 原子划拨）----------
std::atomic<void*> g_emergency_base{nullptr};
std::atomic<u64> g_emergency_capacity{0};
std::atomic<bool> g_emergency_leased{false};
// 异步信号安全契约的编译期证明：ReserveEmergency 仅依赖上述原子量，必须
// 无锁实现（零锁口径，详设 §2 MEM-3 注记）。
static_assert(std::atomic<void*>::is_always_lock_free &&
                  std::atomic<u64>::is_always_lock_free &&
                  std::atomic<bool>::is_always_lock_free,
              "ReserveEmergency 零锁契约：应急储备原子量必须 lock-free");

// ---- internal 占位错误码：GeneralHeapInit 失败路径使用；须登记父详设 §2.2 ------
// （0x0014 = 既有分段 0x000B..0x0013 之后的下一空位；登记走 guardian 闸门，
//  见交付报告偏差说明）
constexpr ErrorCode kErrorMemoryInfra = 0x0014u;

u64 NowMs() noexcept {
  const auto now = std::chrono::steady_clock::now();
  return static_cast<u64>(
      std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch())
          .count());
}

u8* AlignUp(u8* p, u64 align) noexcept {
  return reinterpret_cast<u8*>((reinterpret_cast<uintptr_t>(p) + align - 1) &
                               ~(align - 1));
}

u32 SizeClassIndex(u64 size) noexcept {
  for (u32 i = 0; i < kSmallClassCount; ++i) {
    if (size <= kClassPayload[i]) {
      return i;
    }
  }
  return kLargeClass;
}

// Tag 记账：分配侧（liveBytes/liveCount/peak/速率窗口；峰值经 CAS 收敛）。
void TagAccountAlloc(u32 tag_idx, u64 size) noexcept {
  const u64 live = g_tag_live_bytes[tag_idx].fetch_add(size, std::memory_order_relaxed) +
                   size;
  g_tag_live_count[tag_idx].fetch_add(1, std::memory_order_relaxed);
  u64 peak = g_tag_peak_bytes[tag_idx].load(std::memory_order_relaxed);
  while (live > peak &&
         !g_tag_peak_bytes[tag_idx].compare_exchange_weak(peak, live,
                                                          std::memory_order_relaxed)) {
  }
  // 速率窗口：跨秒重置（有损近似可接受，详设 §8 统计单调性口径）。
  const u64 now = NowMs();
  u64 start = g_tag_window_start_ms[tag_idx].load(std::memory_order_relaxed);
  if (now - start >= 1000 &&
      g_tag_window_start_ms[tag_idx].compare_exchange_weak(start, now,
                                                           std::memory_order_relaxed)) {
    g_tag_window_count[tag_idx].store(0, std::memory_order_relaxed);
  }
  g_tag_window_count[tag_idx].fetch_add(1, std::memory_order_relaxed);
}

void TagAccountFree(u32 tag_idx, u64 size) noexcept {
  g_tag_live_bytes[tag_idx].fetch_sub(size, std::memory_order_relaxed);
  g_tag_live_count[tag_idx].fetch_sub(1, std::memory_order_relaxed);
}

// 大块直通路径：OS 层 malloc + 头部定址（align 松弛空间内放 AllocHeader）。
void* AllocLarge(u64 size, u64 align, MemTag tag) noexcept {
  void* raw = std::malloc(sizeof(AllocHeader) + align + size);
  if (raw == nullptr) {
    Log(LogLevel::Warn, "core.memory",
        "MemAlloc OS 层失败（size={} align={} tag={}）——调用方转 OutOfMemory（详设 §5.1）",
        size, align, static_cast<u8>(tag));
    return nullptr;
  }
  u8* user = AlignUp(static_cast<u8*>(raw) + sizeof(AllocHeader), align);
  AllocHeader* h = reinterpret_cast<AllocHeader*>(user - sizeof(AllocHeader));
  *h = AllocHeader{kAllocMagic, static_cast<u32>(static_cast<u8>(tag)), size,
                   kLargeClass, 0, raw};
  return user;
}

} // namespace

// ---- §2 MemAlloc/MemFree/MemQueryStats/QueryArenaOverflowStats（[Any]）--------

void* MemAlloc(u64 size, u64 align, MemTag tag) noexcept {
  if (size == 0) {
    return nullptr;
  }
  KASSERT(align != 0 && (align & (align - 1)) == 0 && align >= kMinAlign &&
              align <= kMaxAlign,
          "MemAlloc align 非法（{}：须为 2 的幂且 {}..{}）", align, kMinAlign,
          kMaxAlign);
  if (align == 0 || (align & (align - 1)) != 0 || align < kMinAlign ||
      align > kMaxAlign) {
    return nullptr; // Off 档防御路径：非法对齐拒绝服务
  }

  const u32 tag_idx = static_cast<u32>(static_cast<u8>(tag));
  if (tag_idx >= kMemTagCount) [[unlikely]] {
    KASSERT(false, "MemAlloc 非法 MemTag 值（{}）", tag_idx);
    return nullptr;
  }

  const u32 cls = SizeClassIndex(size);
  void* user = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_heap_mutex);
    if (cls != kLargeClass && align <= 32) {
      // 小对象路径：优先分级空闲链（O(1) 摊还，<200ns 预算口径，详设 §6）。
      if (g_class_free[cls] != nullptr) {
        user = g_class_free[cls];
        g_class_free[cls] = *static_cast<void**>(user); // FreeNode 存于块内
      } else if (g_heap_init) {
        // 空闲链耗尽 → 常规区 bump 切块（32 对齐，预扣应急分区不可触碰）。
        u8* chunk = AlignUp(g_heap_bump, 32);
        if (chunk + sizeof(AllocHeader) + kClassPayload[cls] <= g_heap_limit) {
          AllocHeader* h = reinterpret_cast<AllocHeader*>(chunk);
          *h = AllocHeader{kAllocMagic, tag_idx, size, cls, 0, nullptr};
          user = chunk + sizeof(AllocHeader);
          g_heap_bump = chunk + sizeof(AllocHeader) + kClassPayload[cls];
        }
      }
      if (user != nullptr) {
        AllocHeader* rh = reinterpret_cast<AllocHeader*>(
            static_cast<u8*>(user) - sizeof(AllocHeader));
        rh->magic = kAllocMagic; // DEF-2：复用块重写 magic（Free 侧已失效），恢复头部探测有效性
        rh->size = size; // 空闲链复用块按本次请求刷新记账尺寸
        rh->tag = tag_idx;
      }
    }
    if (user == nullptr) {
      // 大块直通（或常规区耗尽降级）：OS 层分配，头部定址，free 路径对称。
      user = AllocLarge(size, align, tag);
    }
  }
  if (user != nullptr) {
    TagAccountAlloc(tag_idx, size);
  }
  return user;
}

void MemFree(void* ptr) noexcept {
  if (ptr == nullptr) {
    return;
  }
  AllocHeader* h = reinterpret_cast<AllocHeader*>(static_cast<u8*>(ptr) -
                                                  sizeof(AllocHeader));
  KASSERT(h->magic == kAllocMagic,
          "MemFree 非本分配器管辖指针或重复释放（magic 错配）");
  if (h->magic != kAllocMagic) {
    return; // Off 档防御路径：不破坏记账账本
  }
  TagAccountFree(h->tag, h->size);
  // DEF-2：记账完成后立即失效 magic（清零），再入空闲链——同一指针二次
  // MemFree 将 magic 错配必触发 DEBUG 断言（memory.hpp §2「重复释放 = DEBUG
  // 断言」契约）；RELEASE 档仍按 Off 防御路径拒服务，语义不变。块复用由
  // MemAlloc 侧重写 magic 恢复探测有效性（见小对象路径）。
  h->magic = 0;
  if (h->cls == kLargeClass) {
    std::free(h->raw);
    return;
  }
  std::lock_guard<std::mutex> lock(g_heap_mutex);
  *static_cast<void**>(ptr) = g_class_free[h->cls]; // 侵入式归还分级空闲链
  g_class_free[h->cls] = ptr;
}

MemStats MemQueryStats(MemTag tag) noexcept {
  const u32 idx = static_cast<u32>(static_cast<u8>(tag));
  MemStats s;
  s.liveBytes = g_tag_live_bytes[idx].load(std::memory_order_relaxed);
  s.liveCount = g_tag_live_count[idx].load(std::memory_order_relaxed);
  s.allocRatePerSec = g_tag_window_count[idx].load(std::memory_order_relaxed);
  s.peakBytes = g_tag_peak_bytes[idx].load(std::memory_order_relaxed);
  return s; // 值类型快照，不暴露内部结构引用（详设 §3.4）
}

ArenaOverflowStats QueryArenaOverflowStats() noexcept {
  ArenaOverflowStats s;
  s.overflowAllocCount = g_overflow_alloc_count.load(std::memory_order_relaxed);
  s.overflowTotalBytes = g_overflow_total_bytes.load(std::memory_order_relaxed);
  return s;
}

// ---- internal：GeneralHeapInit / GeneralHeapSelfCheck / ReserveEmergency ------

Result<void> GeneralHeapInit(const AllocProfile& profile) {
  std::lock_guard<std::mutex> lock(g_heap_mutex);
  if (g_heap_init) {
    Log(LogLevel::Error, "core.memory", "GeneralHeapInit 重复调用拒绝（详设 §4.1）");
    return Result<void>{kErrorMemoryInfra};
  }
  Verify(profile.emergencyReserveBytes < profile.generalHeapBytes);
  // OS 层一次分配：常规区 + 预扣固化应急分区（MEM-3 已放行 B 口径）。
  u8* base = static_cast<u8*>(std::malloc(profile.generalHeapBytes));
  if (base == nullptr) {
    Log(LogLevel::Error, "core.memory",
        "GeneralHeap 基础块分配失败（{} bytes）——基础设施不可用（详设 §4.1）",
        profile.generalHeapBytes);
    return Result<void>{kErrorMemoryInfra};
  }
  // DEF-1：重启周期语义（详设 §4.1「随 Core::Init 就绪」/§4.4「GeneralHeap 销毁」）
  // ——建堆前清零全部分级空闲链，禁止残留指向前一轮已销毁堆块的悬挂链头
  // （否则重启后首个小对象分配弹出悬挂指针：use-after-free + 空闲链被旧堆数据破坏）。
  for (u32 i = 0; i < kSmallClassCount; ++i) {
    g_class_free[i] = nullptr;
  }
  g_heap_base = base;
  g_heap_bump = base;
  // 常规区上界 = 尾部扣减应急分区：常态分配永不触碰固化区间（详设 §3.2）。
  g_heap_limit = base + profile.generalHeapBytes - profile.emergencyReserveBytes;
  g_emergency_base.store(g_heap_limit, std::memory_order_relaxed);
  g_emergency_capacity.store(profile.emergencyReserveBytes,
                             std::memory_order_relaxed);
  g_emergency_leased.store(false, std::memory_order_relaxed);
  g_heap_init = true;
  Log(LogLevel::Info, "core.memory",
      "GeneralHeap 就绪（{} bytes，应急分区预扣固化 {} bytes——MEM-3 B 口径）",
      profile.generalHeapBytes, profile.emergencyReserveBytes);
  return MakeOk();
}

TagResidualReport GeneralHeapSelfCheck() {
  TagResidualReport report;
  bool has_residual = false;
  for (size_t i = 0; i < kMemTagCount; ++i) {
    report.liveBytes[i] = g_tag_live_bytes[i].load(std::memory_order_relaxed);
    report.liveCount[i] = g_tag_live_count[i].load(std::memory_order_relaxed);
    if (report.liveCount[i] != 0) {
      has_residual = true;
      Log(LogLevel::Error, "core.memory",
          "GeneralHeapSelfCheck 残留：tag={} liveCount={} liveBytes={}（不阻塞退出，详设 §4.4）",
          i, report.liveCount[i], report.liveBytes[i]);
    }
  }
  {
    std::lock_guard<std::mutex> lock(g_heap_mutex);
    if (!g_heap_init) {
      Log(LogLevel::Warn, "core.memory", "GeneralHeapSelfCheck 于未 Init 状态调用");
      return report;
    }
    // 应急储备归还核销：预扣固化分区随 heap 销毁一并回收（两叶时序契约关停侧）。
    g_emergency_base.store(nullptr, std::memory_order_relaxed);
    g_emergency_capacity.store(0, std::memory_order_relaxed);
    g_emergency_leased.store(false, std::memory_order_relaxed);
    std::free(g_heap_base);
    // DEF-1：销毁路径同步清零分级空闲链——链头存于已释放堆内，不清零则
    // 重启周期后残留悬挂指针（与 Init 侧清零配对，构成完备重置）。
    for (u32 i = 0; i < kSmallClassCount; ++i) {
      g_class_free[i] = nullptr;
    }
    g_heap_base = g_heap_bump = g_heap_limit = nullptr;
    g_heap_init = false;
  }
  Log(LogLevel::Info, "core.memory",
      "GeneralHeap 销毁（残留={}）——应急储备核销完成（详设 §4.4）",
      has_residual ? "非零（见 Error 行）" : "零");
  return report;
}

EmergencyPool ReserveEmergency() noexcept {
  // 崩溃信号处理器上下文契约：仅原子操作，零分配零锁，不调用 Log（详设 §2）。
  void* base = g_emergency_base.load(std::memory_order_relaxed);
  if (base == nullptr) {
    return EmergencyPool{}; // 未 Init / 已核销 → 空租借（diag 侧降级，详设 §5）
  }
  if (g_emergency_leased.exchange(true, std::memory_order_relaxed)) {
    return EmergencyPool{}; // 已租出 → 空租借（使用权仅移交一次）
  }
  EmergencyPool pool;
  pool.base = base;
  pool.capacity = g_emergency_capacity.load(std::memory_order_relaxed);
  return pool;
}

// ---- §3.1 FrameArena（[创建线程]；bump 热路径 + 溢出降级 C-ARB-2 落点）--------

void FrameArena::DebugCheckOwner(const char* api) const noexcept {
#ifndef NDEBUG
  if (std::this_thread::get_id() != owner_) {
    detail::AssertFail(LogLevel::Error, "FrameArena", "owner-thread", __FILE__,
                       __LINE__, "{} 必须在创建线程调用（单线程约束，详设 §3.4）",
                       api);
  }
#else
  (void)api;
#endif
}

bool FrameArena::Init(u64 capacity_bytes) {
  DebugCheckOwner("Init");
  if (base_ != nullptr) {
    KASSERT(false, "FrameArena 重复 Init（前后两端显式契约，详设 §2）");
    return false;
  }
  if (capacity_bytes == 0) {
    Log(LogLevel::Warn, "core.memory", "FrameArena::Init 容量为 0，拒绝");
    return false;
  }
  base_ = static_cast<u8*>(MemAlloc(capacity_bytes, 64, MemTag::PerFrame));
  if (base_ == nullptr) {
    Log(LogLevel::Error, "core.memory",
        "FrameArena 基础块分配失败（{} bytes）——调用方降级（详设 §5.1）",
        capacity_bytes);
    return false;
  }
  capacity_ = capacity_bytes;
  bump_ = base_;
  overflow_head_ = nullptr;
  overflow_bytes_ = 0;
  return true;
}

void* FrameArena::AllocOverflow(u64 size, u64 align) {
  // 溢出降级（C-ARB-2 放行落点）：Warn + 溢出计数 → 经 GeneralHeap 分配
  // （Tag=PerFrame）→ 登记溢出链表（详设 §4.3）。
  void* raw = MemAlloc(sizeof(OverflowNode) + align + size, kMinAlign,
                       MemTag::PerFrame);
  if (raw == nullptr) {
    Log(LogLevel::Warn, "core.memory",
        "FrameArena 溢出降级分配失败（size={} align={}）——返回 nullptr（详设 §5）",
        size, align);
    return nullptr;
  }
  auto* node = static_cast<OverflowNode*>(raw);
  node->raw = raw;
  node->next = overflow_head_;
  overflow_head_ = node;
  overflow_bytes_ += size;
  g_overflow_alloc_count.fetch_add(1, std::memory_order_relaxed);
  g_overflow_total_bytes.fetch_add(size, std::memory_order_relaxed);
  Log(LogLevel::Warn, "core.memory",
      "FrameArena 容量耗尽溢出降级（size={}，本帧累计 {} bytes）——连续 3 帧溢出=配置错误信号（详设 §4.2）",
      size, overflow_bytes_);
  return AlignUp(static_cast<u8*>(raw) + sizeof(OverflowNode), align);
}

void* FrameArena::Alloc(u64 size, u64 align) {
  DebugCheckOwner("Alloc");
  if (base_ == nullptr) [[unlikely]] {
    KASSERT(false, "FrameArena::Alloc 于未 Init 实例调用（详设 §4.1 惰性创建由装配方负责）");
    return nullptr;
  }
  KASSERT(align != 0 && (align & (align - 1)) == 0, "FrameArena::Alloc align 须为 2 的幂");
  if (align == 0 || (align & (align - 1)) != 0) {
    return nullptr; // Off 档防御路径
  }
  // O(1) bump 热路径（全引擎每帧热点，详设 §6）：容量可容则直推指针。
  u8* aligned = AlignUp(bump_, align);
  if (size != 0 && size <= capacity_ && aligned + size <= base_ + capacity_) {
    bump_ = aligned + size;
    return aligned;
  }
  return AllocOverflow(size, align); // 容量耗尽 → 溢出降级链表路径
}

void FrameArena::FreeOverflowUntil(void* stop_head) {
  while (overflow_head_ != stop_head) {
    OverflowNode* node = overflow_head_;
    overflow_head_ = node->next;
    MemFree(node->raw); // 溢出项统一 MemFree 回收（Tag=PerFrame，详设 §2）
  }
}

void FrameArena::Reset() {
  DebugCheckOwner("Reset");
  // O(1) 复位 bump + O(溢出项数) 统一回收（详设 §2）；溢出项指针自此失效
  // （MEM-R02：禁止跨帧持有）。
  FreeOverflowUntil(nullptr);
  bump_ = base_;
  overflow_bytes_ = 0;
}

struct FrameArena::SavePoint FrameArena::SavePoint() noexcept { // elaborated：成员函数名遮蔽嵌套类型名
  DebugCheckOwner("SavePoint");
  return {bump_, overflow_head_}; // 函数名遮蔽嵌套类型名，直接用列表初始化
}

void FrameArena::RestoreTo(struct SavePoint sp) { // elaborated：成员函数名遮蔽嵌套类型名
  DebugCheckOwner("RestoreTo");
  // 栈式回滚：复位 bump 至标记，回收标记之后的溢出项（O(回滚越过项数)）。
  bump_ = const_cast<u8*>(sp.bump);
  FreeOverflowUntil(static_cast<OverflowNode*>(sp.overflow_head));
}

void FrameArena::Shutdown() {
  DebugCheckOwner("Shutdown");
  if (base_ == nullptr) {
    return; // 幂等（未 Init / 已关停）
  }
  Reset(); // 溢出项统一回收；Reset 后 Arena 内存全部失效（MEM-R02）
  MemFree(base_);
  base_ = nullptr;
  capacity_ = 0;
  bump_ = nullptr;
}

FrameArena::~FrameArena() {
  Shutdown(); // 兜底关停（显式 Shutdown 契约不变，详设 §2）
}

} // namespace engine::core
