// ============================================================================
// profiler/collection.cpp — PF-B 收集层与线程槽管理实现（Profiler 模块）
//
// 硬红线合规（详设 §1.5/§8）：零 std::thread（THR-R06）；零业务模块符号
// （DEP-R01，调用方仅以 ZoneId 值语义进入）；零直接 new/delete（MEM-R01，
// 一律 MemAlloc/MemFree + Tag=Profiler 记账）；运行期堆分配零出现（仅
// CollectPrealloc Init 期预分配，MEM-R05）；零 FileSystem/IO 通道符号
//（PF-ARB-9 方案②）；平台条件编译零出现（DEP-R03）。
//
// 并发设计（详设 §3/§6/§8）：全部收集结构无锁 —— 写侧 [Any] 仅原子推进自身槽
// SPSC head；读侧 [Profiler] 采样线程单飞行推进 tail；计数器表 [Any] fetch_add；
// cache line 对齐隔离（head/tail 分行、per-thread 缓冲独立 64 对齐分配）防伪共享。
// ============================================================================

#include "profiler/collection.hpp"

#include "core/containers.hpp"  // kErrorCoreOutOfMemory（Core 通用段官方宿主常量）
#include "core/memory.hpp"    // MemAlloc/MemFree（Tag 记账无旁路，MEM-R01）
#include "core/platform.hpp"  // CpuTick（Core §2.6 单调时钟契约）

#include <atomic>
#include <new>

namespace engine::profiler {
namespace {

constexpr core::u64 kCacheLine = 64;  // cache line 对齐隔离（防伪共享，详设 §6 风险③）

// Core 通用段 InvalidParam（0x0001_0002；分段登记唯一宿主 = base_types 叶，binser
// 叶先例同口径叶内常量，不私设新段）；OutOfMemory（0x0001_0001）经
// core/containers.hpp 消费 Core 官方宿主常量，不在本叶重复定义
constexpr core::ErrorCode kErrorCoreInvalidParam = 0x0001'0002;

// 计数器表容量：ProfilerConfig.zoneTableCapacity 默认值 256（PF-A 契约
// v1-evolving）；CollectPrealloc 冻结签名未携带该参数，按默认容量落定
//（偏差注记见交付报告）。
constexpr core::u32 kCounterTableCapacity = 256;

// per-thread SPSC 环（详设 §3）：预分配环形数组；写侧单生产者推进 head、读侧
//（采样线程）单消费者推进 tail；head/tail 各占独立 cache line 防读写伪共享。
// 内存布局：sizeof(SpscRing) 头部 + 紧随的 records 环形数组（一次 MemAlloc）。
struct SpscRing {
    alignas(kCacheLine) std::atomic<core::u64> head{0};
    alignas(kCacheLine) std::atomic<core::u64> tail{0};
    core::u32 capacity = 0;
    Record* records = nullptr;
};

// 槽表槽项（详设 §3）：原子占用位 + 环指针 + per-slot droppedSamples
//（PFB-T2 方案 A：per-thread 记账粒度，诊断能力强、打点热路径零额外原子操作）。
struct Slot {
    std::atomic<core::u32> occupied{0};   // CAS 注册位（双线程同帧竞态兜底）
    SpscRing* ring = nullptr;
    std::atomic<core::u32> drainBusy{0};  // 排空单飞行/同槽重入禁令
    alignas(kCacheLine) std::atomic<core::u64> droppedSamples{0};
};

// ---- 收集面状态（生命周期：CollectPrealloc 一次成型 → 进程期稳定不回收，详设 §3）----
Slot* g_slots = nullptr;
core::u32 g_slotCapacity = 0;
std::atomic<core::u64>* g_counters = nullptr;
std::atomic<bool> g_initialized{false};
std::atomic<core::u64> g_slotFullDrops{0};  // 槽满线程打点静默丢弃计数（详设 §5）
std::atomic<core::u64> g_counterSkips{0};   // 未登记 id 计数器静默跳过计数（详设 §2）

// thread_local 槽句柄（仅指向槽表项，不携带业务侧任何指针/引用——详设 §3）。
struct ThreadSlotCache {
    SlotIndex index = kInvalidSlotIndex;
    bool attempted = false;
};
thread_local ThreadSlotCache t_slot;

// 丢样本计数入账：有槽记入槽内 droppedSamples（PFB-T2 方案 A），无槽（含槽满
// 线程）记入全局。写侧热路径仅在溢出时递增（打点路径零额外原子操作）。
void AccountDrop(SlotIndex idx) {
    if (idx < g_slotCapacity) {
        g_slots[idx].droppedSamples.fetch_add(1, std::memory_order_relaxed);
    } else {
        g_slotFullDrops.fetch_add(1, std::memory_order_relaxed);
    }
}

}  // namespace

// ---- 预分配与自检（PF-E 编排调用）----------------------------------------------

core::Result<void> CollectPrealloc(core::u32 frameRecordCapacity, core::u32 threadSlotCapacity) {
    if (g_initialized.load(std::memory_order_acquire)) {
        KASSERT(false, "CollectPrealloc 重复调用（Init 编排一次性契约）");
        return core::MakeErr<void>(kErrorCoreInvalidParam,
                                   "profiler.collection: duplicate prealloc");
    }
    if (frameRecordCapacity == 0 || threadSlotCapacity == 0) {
        KASSERT(false, "CollectPrealloc 容量参数非法（frameRecordCapacity={} threadSlotCapacity={})",
                frameRecordCapacity, threadSlotCapacity);
        return core::MakeErr<void>(kErrorCoreInvalidParam,
                                   "profiler.collection: invalid capacity");
    }

    // 槽表预分配（Tag=Profiler，PF-ARB-1 方案 A；OOM → Core 通用段错误码，§5）
    void* slotMem = core::MemAlloc(core::u64(threadSlotCapacity) * sizeof(Slot),
                                   alignof(Slot), core::MemTag::Profiler);
    if (slotMem == nullptr) {
        return core::MakeErr<void>(core::kErrorCoreOutOfMemory,
                                   "profiler.collection: slot table OOM");
    }
    Slot* slots = static_cast<Slot*>(slotMem);
    for (core::u32 i = 0; i < threadSlotCapacity; ++i) {
        std::construct_at(slots + i);  // construct_at 返回指针，仅落位不直接当对象用（陷阱③）
    }

    // 计数器累加表预分配（cache line 对齐扩展）
    void* counterMem = core::MemAlloc(core::u64(kCounterTableCapacity) * sizeof(std::atomic<core::u64>),
                                      kCacheLine, core::MemTag::Profiler);
    if (counterMem == nullptr) {
        core::MemFree(slots);
        return core::MakeErr<void>(core::kErrorCoreOutOfMemory,
                                   "profiler.collection: counter table OOM");
    }
    auto* counters = static_cast<std::atomic<core::u64>*>(counterMem);
    for (core::u32 i = 0; i < kCounterTableCapacity; ++i) {
        std::construct_at(counters + i);
    }

    // per-thread 缓冲池预分配：每槽一个独立 64 对齐块（线程间结构性隔离防伪共享）
    const core::u64 blockBytes = sizeof(SpscRing) + core::u64(frameRecordCapacity) * sizeof(Record);
    for (core::u32 i = 0; i < threadSlotCapacity; ++i) {
        void* mem = core::MemAlloc(blockBytes, kCacheLine, core::MemTag::Profiler);
        if (mem == nullptr) {
            for (core::u32 j = 0; j < i; ++j) {
                core::MemFree(slots[j].ring);
            }
            core::MemFree(counters);
            core::MemFree(slots);
            return core::MakeErr<void>(core::kErrorCoreOutOfMemory,
                                       "profiler.collection: ring pool OOM");
        }
        SpscRing* ring = std::construct_at(static_cast<SpscRing*>(mem));
        ring->capacity = frameRecordCapacity;
        ring->records = reinterpret_cast<Record*>(ring + 1);
        slots[i].ring = ring;
    }

    // 一次成型发布（release 与打点/排空侧 acquire 配对——稳态零分配前提建立）
    g_slots = slots;
    g_slotCapacity = threadSlotCapacity;
    g_counters = counters;
    g_initialized.store(true, std::memory_order_release);
    return core::MakeOk();
}

ResidueStats CollectResidueStats() {
    ResidueStats stats;
    for (core::u32 i = 0; i < g_slotCapacity; ++i) {
        const Slot& s = g_slots[i];
        if (s.occupied.load(std::memory_order_relaxed) != 0) {
            ++stats.slotUsed;
            const SpscRing* ring = s.ring;
            stats.bufferResidue += ring->head.load(std::memory_order_relaxed) -
                                   ring->tail.load(std::memory_order_relaxed);
        }
        stats.droppedTotal += s.droppedSamples.load(std::memory_order_relaxed);
    }
    stats.droppedTotal += g_slotFullDrops.load(std::memory_order_relaxed);
    if (g_counters != nullptr) {
        for (core::u32 i = 0; i < kCounterTableCapacity; ++i) {
            stats.counterResidue += g_counters[i].load(std::memory_order_relaxed);
        }
    }
    return stats;
}

core::u32 CollectSlotCapacity() {
    // [Any] O(1) 纯读零锁：容量经 CollectPrealloc release 发布、本处 acquire 读侧配对（Init 期写定后只读）；未预分配 = 0（PF-C 扫描上界自然退化为空）
    if (!g_initialized.load(std::memory_order_acquire)) {
        return 0;
    }
    return g_slotCapacity;
}

// ---- 写侧内联入口（PF-A 三态① 聚合内联路径落点）--------------------------------

core::u64 ZoneTickBegin(ZoneId /*id*/) {
    const core::u64 startTick = core::CpuTick();
    // thread_local 惰性注册检查（每线程仅首次打点触发；已注册短路——显式
    // ThreadSelfRegister 后打点不再重复注册，详设 §4「thread_local 惰性注册检查」
    // + 每线程一槽口径）
    if (!t_slot.attempted) {
        if (g_initialized.load(std::memory_order_acquire) &&
            t_slot.index == kInvalidSlotIndex) {
            t_slot.index = ThreadSelfRegister();
        }
        t_slot.attempted = true;
    }
    return startTick;
}

void ZoneTickEnd(ZoneId id, core::u64 startTick) {
    const core::u64 endTick = core::CpuTick();
    if (endTick < startTick) {
        // CpuTick 回退：记录丢弃 + 计数，不崩溃（详设 §5 时钟异常行，写侧执行面；
        // 依赖 Core §2.6 单调时钟契约）
        AccountDrop(t_slot.index);
        return;
    }
    const SlotIndex idx = t_slot.index;
    if (idx >= g_slotCapacity) {  // 含 kInvalidSlotIndex：槽满线程静默丢弃（§5）
        g_slotFullDrops.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    SpscRing* ring = g_slots[idx].ring;
    const core::u64 head = ring->head.load(std::memory_order_relaxed);
    const core::u64 tail = ring->tail.load(std::memory_order_acquire);
    if (head - tail >= core::u64(ring->capacity)) {
        // 缓冲满硬顶：丢样本 + droppedSamples 单调计数（绝不阻塞业务、绝不分配）
        AccountDrop(idx);
        return;
    }
    Record rec;
    rec.zoneId = id;
    rec.startTick = startTick;
    rec.endTick = endTick;
    ring->records[head % ring->capacity] = rec;
    ring->head.store(head + 1, std::memory_order_release);
}

void CounterAdd(ZoneId id, std::int64_t delta) {
    if (id == 0 || id >= kCounterTableCapacity) {
        // ZoneId 0 = 无效 id（PF-A 契约）；越界 = 未登记 id → 静默跳过 + 计数
        g_counterSkips.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_counters[id].fetch_add(static_cast<core::u64>(delta), std::memory_order_relaxed);
}

// ---- 线程槽注册（thread_local 惰性 + 槽表 CAS）----------------------------------

SlotIndex ThreadSelfRegister() {
    if (t_slot.index != kInvalidSlotIndex) {
        // 幂等防护：本线程已注册 → 直接返回已占槽，禁止二次 CAS 占槽
        //（显式+惰性双入口防重复占槽——每线程一槽，详设 §4 thread_local 惰性
        // 注册语义；违者同线程占双槽且旧槽泄漏不可归还）
        return t_slot.index;
    }
    if (!g_initialized.load(std::memory_order_acquire)) {
        return kInvalidSlotIndex;
    }
    // 槽表 CAS 注册：双线程同帧竞态由 CAS 兜底，失败方重试一次 → 仍满静默丢弃（§5）
    for (core::u32 attempt = 0; attempt < 2; ++attempt) {
        for (core::u32 i = 0; i < g_slotCapacity; ++i) {
            core::u32 expected = 0;
            if (g_slots[i].occupied.compare_exchange_strong(
                    expected, 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                const SlotIndex idx = static_cast<SlotIndex>(i);
                t_slot.index = idx;
                return idx;
            }
        }
    }
    return kInvalidSlotIndex;  // 槽满：该线程打点静默丢弃 + 计数（§5）
}

// ---- 读侧排空接口（PF-C 交换点序列消费；执行面 = [Profiler] 采样线程）------------

DrainView SlotDrainOpen(core::u32 slotIndex) {
    DrainView view;
    if (g_slots == nullptr || slotIndex >= g_slotCapacity) {
        // 真非法索引：DEBUG 拦截（capacity 之外的越界访问无合法读法）
        KASSERT(false, "SlotDrainOpen 非法槽位（slot={} capacity={})", slotIndex, g_slotCapacity);
        return view;
    }
    if (g_slots[slotIndex].occupied.load(std::memory_order_acquire) == 0) {
        // 未注册/未占用槽 = 合法空态（open=false 空视图，零断言）——裁决锚点：
        // PF-C 详设 §1.2「交换点排空 = 逐槽 SlotDrainOpen→Pop→Close」+ PF-B 详设
        // §4「线程动态注册（IO/Physics 首次打点才注册）」→ 未注册槽为运行常态，
        // PF-C 全槽扫描必然扫到空槽，必须按空态处理而非断言
        return view;
    }
    Slot& s = g_slots[slotIndex];
    core::u32 expected = 0;
    if (!s.drainBusy.compare_exchange_strong(expected, 1,
                                             std::memory_order_acq_rel,
                                             std::memory_order_relaxed)) {
        // 同槽重入/并发排空违例（单飞行由采样线程序列保证，PF-ARB-2 方案 B）
        KASSERT(false, "SlotDrainOpen 同槽重入违例（slot={})", slotIndex);
        return view;
    }
    SpscRing* ring = s.ring;
    view.slotIndex = static_cast<SlotIndex>(slotIndex);
    view.headSnapshot = ring->head.load(std::memory_order_acquire);
    view.tail = ring->tail.load(std::memory_order_relaxed);
    view.open = true;
    return view;
}

std::optional<Record> SlotDrainPop(DrainView& view) {
    if (!view.open) {
        // open=false 空视图（未注册槽/已关闭）：合法空态防御，零断言——PF-C 全槽
        // 扫描下 Pop 可能触达空态视图，返回空可选值即可（同槽重入禁止由 Open 的
        // drainBusy 单飞行机制保证，非由本断言承担）
        return std::nullopt;
    }
    if (view.tail >= view.headSnapshot) {
        return std::nullopt;  // 空视图（0 记录帧排空）
    }
    SpscRing* ring = g_slots[view.slotIndex].ring;  // 非 const：Pop 需推进 tail（release 释放容量回写侧）
    const Record rec = ring->records[view.tail % ring->capacity];
    ++view.tail;
    ring->tail.store(view.tail, std::memory_order_release);  // 释放容量回写侧
    return rec;
}

void SlotDrainClose(DrainView& view) {
    if (!view.open) {
        // open=false 空视图：幂等关闭防御，零断言（合法空态，见 SlotDrainOpen 空槽裁决）
        return;
    }
    Slot& s = g_slots[view.slotIndex];
    s.ring->tail.store(view.tail, std::memory_order_release);
    view.open = false;
    s.drainBusy.store(0, std::memory_order_release);
}

core::u32 CounterTableDrain(std::span<CounterEntry> out) {
    if (g_counters == nullptr) {
        return 0;
    }
    core::u32 written = 0;
    for (core::u32 i = 0; i < kCounterTableCapacity; ++i) {
        const core::u64 value = g_counters[i].exchange(0, std::memory_order_acq_rel);  // 读后清零
        if (value == 0) {
            continue;
        }
        if (written < static_cast<core::u32>(out.size())) {
            out[written] = CounterEntry{static_cast<ZoneId>(i), value};
            ++written;
        } else {
            // 出参容量不足 = 调用方契约违约（out 容量须 ≥ 计数器表容量）；表项已
            // 清零，超出部分不可恢复——排空窗口外增量落入下一帧的守恒语义依赖该契约
            KASSERT(false, "CounterTableDrain 出参容量不足（容量={} 需≥{})", out.size(),
                    kCounterTableCapacity);
        }
    }
    return written;
}

core::u64 DroppedSamplesRead(core::u32 slotIndex) {
    if (g_slots == nullptr || slotIndex >= g_slotCapacity) {
        KASSERT(false, "DroppedSamplesRead 非法槽位（slot={} capacity={})", slotIndex, g_slotCapacity);
        return 0;
    }
    return g_slots[slotIndex].droppedSamples.load(std::memory_order_relaxed);  // 单调计数读
}

}  // namespace engine::profiler
