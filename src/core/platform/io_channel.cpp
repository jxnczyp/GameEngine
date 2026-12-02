// =============================================================================
// Core/platform 叶实现 —— §2.9 统一 IO 投递通道（PF-9 ② 落定增补回灌，2026-11-29）
// 详设路径：docs/core_module_detailed_design.md §2.9 统一 IO 投递通道（跨模块
//           签名级增补，工单包 ⑪~⑲，2026-11-29 归档；split_L1.md L1-8 platform
//           叶职责映射 =「§2.9 全部」；本 TU = 增补回灌落位，v1-evolving 只增）
// 契约锚点：core_module_detailed_design.md §2.9（通道契约原文）/ §4.4 失败表
//           （IO 投递队列满载 → 0x0001_0008 Busy 不静默丢弃，调用方下帧重试）/
//           §6（IoSubmitWrite O(1) 入队 <1µs）；rules/engine_rules.yaml（THR-R01
//           线程标注 / THR-R04 IO 线程边界 / C-ARB-6 Core 不自建线程 / API-R01
//           值语义 / API-R04 错误不静默 / MEM-R04 代际）
// 设计要点：
//   - Core 不自建线程（C-ARB-6）：消费面 = internal 泵 platform_detail::
//     IoChannelPump（有界步进），由 Asset IO 线程（资源模块自建）周期驱动；
//     写盘执行面复用本叶 FileSystem::WriteFileBlocking 阻塞原语（THR-R04，
//     其内部自带违规断言，泵的非 IO 线程误用在该断言处暴露）。
//   - 零堆分配：队列深度 + 缓冲池全部静态预分配（BSS 常驻，惰性簿记初始化在
//     互斥内完成，无动态初始化序依赖），投递/轮询/泵路径零 malloc/MemAlloc；
//     预分配常量为内部调整项（v1 取 16 槽 × 1 MiB ≈ 16 MiB 静态驻留，登记
//     交付报告；静态存储故无 MemTag 记账项——MemTag=Temp 记账口径先例见
//     core_module_detailed_design.md §6 Core 总驻留行）。
//   - 错误码：0x0001_0008 = Core 通用段 Busy（详设 §2.9/§4.4；Core 段无具名
//     宿主，字面量 + 锚点注释；v1 该值兼承载 Pending——PF-F 4A 回执契约，
//     消费先例 = profiler/export_chain kIoSubmitPending）；0x0001_0002 =
//     InvalidParam（父详设 §2.2 通用段，超限投递路径）。
//   - PF-F（4A）回执契约：Pending 含取消请求已发出未停止的状态（v1 通道无
//     取消 API，该态由 Busy 承载语义覆盖，预留语义位）；Done/终态 Err 只在
//     后台访问已结束时发布（含文件提交或撤销清理）；未获票据的投递失败不
//     产生后台工作（两处 MakeErr 均先于任何入队动作返回）。
// =============================================================================

#include "core/platform.hpp"

#include <atomic>
#include <cstring>
#include <mutex>
#include <span>
#include <string_view>
#include <utility>

namespace engine::core {
namespace {

// ---- 通道容量（内部常量，v1-evolving 调整项；预分配驻留随深度线性增长）--------
constexpr size_t kChannelQueueDepth = 16;             // 队列深度（有界；满载 → Busy）
constexpr size_t kChannelMaxBytes = size_t{1} << 20;  // 单块峰值 1 MiB（超限 → InvalidParam）
constexpr size_t kChannelPathBytes = 1024;            // 单路径存储上限（与 profiler kPathBytes 同口径）

// ---- Core 段错误码（登记权威 = 父详设 §2.2 分段表 0x0001_xxxx；本 TU 不私增编号）----
// Core 通用段 Busy，详设 §2.9/§4.4；v1 兼承载 Pending（PF-F 4A 回执契约，
// 消费先例 = profiler/export_chain kIoSubmitPending）。
constexpr ErrorCode kErrChannelBusy = 0x0001'0008u;
constexpr ErrorCode kErrInvalidParam = 0x0001'0002u; // 父详设 §2.2 通用段（超限投递）

// ---- 槽位状态机（发布点见各 store 注记；终态发布 = PF-F「后台访问已结束」）----
// Claimed = 已认领（互斥内发布）未入队——并发 submitter 回收扫描不可见态；
// 对 Poll 的有效票据不可达（新代际票据于入队后才签发，旧票据被代际校验拦截）。
enum class ChanState : u8 { Free = 0, Claimed, Queued, Writing, Done, ErrDone };

struct ChanSlot {
    std::atomic<u8> state{static_cast<u8>(ChanState::Free)}; // 发布点原子（Poll 免锁读）
    std::atomic<u32> generation{0};    // 代际（0 保留 Null 语义，MEM-R04 同构）
    ErrorCode terminalCode = kErrorOk; // 终态错误码（ErrDone 发布后经 acquire 读透传）
    u32 size = 0;                      // 本次写盘字节数
    char path[kChannelPathBytes] = {}; // 投递时拷贝（含 NUL，零调用方生命周期依赖）
    alignas(16) u8 data[kChannelMaxBytes] = {}; // 写盘内容固定容量缓冲（拷贝入池）
};

// 静态预分配池（零堆分配口径：BSS 常驻；std::mutex 常量初始化，无动态初始化序）
ChanSlot g_slots[kChannelQueueDepth];
std::mutex g_channelMutex; // 细锁：仅票据簿记（free 链 / FIFO / 代际推进）；memcpy 在锁外
u32 g_freeList[kChannelQueueDepth];
u32 g_freeCount = 0;
bool g_poolInit = false;
u32 g_fifo[kChannelQueueDepth];
u32 g_fifoHead = 0;
u32 g_fifoCount = 0;

constexpr u32 kChanMaxGeneration = 0xFFFFFFFFu; // 代际回绕界（0 保留 Null 语义）

// 代际推进（互斥内调用；回绕重置 1 + Warn 不中断，HandleTable 先例同口径）
void SlotRecycle(ChanSlot& s) noexcept {
    const u32 g = s.generation.load(std::memory_order_relaxed);
    if (g == kChanMaxGeneration) {
        s.generation.store(1u, std::memory_order_relaxed);
        Log(LogLevel::Warn, "core.platform",
            "IO 投递通道票据代际回绕（≥2^32 次回收）——告警不中断");
    } else {
        s.generation.store(g + 1u, std::memory_order_relaxed);
    }
}

} // namespace

// ======== §2.9 IoSubmitWrite（[Any]；O(1) 入队，投递点零阻塞，详设 §6）=========

Result<IoSubmitToken> IoSubmitWrite(std::string_view path, std::span<const u8> bytes) {
    // 容量前置校验：超限投递 = 调用方契约违规（单块峰值可控口径）→ InvalidParam；
    // 未获票据的投递失败不产生后台工作（PF-F 回执契约末句：先于任何入队动作返回）。
    if (path.size() >= kChannelPathBytes || bytes.size() > kChannelMaxBytes) {
        return MakeErr<IoSubmitToken>(kErrInvalidParam,
            "IoSubmitWrite: path/bytes 超出通道预分配容量（单块峰值可控口径）");
    }

    u32 idx = 0;
    {
        std::lock_guard<std::mutex> lock(g_channelMutex);
        if (!g_poolInit) { // 惰性簿记初始化（互斥内完成，[Any] 首投线程安全）
            for (u32 i = 0; i < kChannelQueueDepth; ++i) {
                g_freeList[i] = kChannelQueueDepth - 1u - i; // 栈式 LIFO 复用
            }
            g_freeCount = kChannelQueueDepth;
            g_poolInit = true;
        }
        // 取槽：free 栈 O(1)；耗尽 → 终态槽回收扫描（仅 Done/ErrDone——后台访问
        // 已结束，PF-F 终态发布后槽位可再利用；扫描界 = 编译期常量深度，仍 O(1)）。
        // Pending 态槽不回收 = v1 契约口径：§2.9 通道无取消/超时回收 API（仅
        // IoSubmitWrite/IoSubmitPoll 两 fn），终态发布（PF-F「后台访问已结束」）
        // 是唯一回收前提——消费面（Asset IO 线程泵驱动）负责前进性，未驱动泵的
        // 票据占位不构成通道缺陷（占用上限 = 深度常量，满载走 Busy 有界拒绝）。
        if (g_freeCount > 0) {
            idx = g_freeList[--g_freeCount];
        } else {
            bool reclaimed = false;
            for (u32 i = 0; i < kChannelQueueDepth; ++i) {
                const u8 st = g_slots[i].state.load(std::memory_order_acquire);
                if (st == static_cast<u8>(ChanState::Done) ||
                    st == static_cast<u8>(ChanState::ErrDone)) {
                    idx = i;
                    reclaimed = true;
                    break;
                }
            }
            if (!reclaimed) {
                // 满载 → Busy 不静默（详设 §4.4：调用方下帧重试投递，已入队票据
                // 不受影响；未获票据 → 零后台工作，PF-F 回执契约末句）。
                Log(LogLevel::Warn, "core.platform",
                    "IO 投递通道满载（depth={}），投递拒绝 Busy（0x0001_0008）",
                    kChannelQueueDepth);
                return MakeErr<IoSubmitToken>(kErrChannelBusy,
                    "IoSubmitWrite: 通道满载（Core 通用段 Busy 0x0001_0008，详设 §2.9/§4.4）");
            }
        }
        SlotRecycle(g_slots[idx]); // 代际推进（首投 0→1；终态槽复用递增——旧票据失效）
        // claim 置位在本临界区内即时发布：自本解锁至锁外 memcpy 后 Queued 发布
        // 的窗口内，槽态 = Claimed——并发 submitter 的回收扫描（仅认 Done/ErrDone）
        // 不可见，封死「同槽双 claim」竞态（返修单 #2 核查发现，2026-12-02）。
        g_slots[idx].state.store(static_cast<u8>(ChanState::Claimed),
                                 std::memory_order_release);
    }

    // 槽位独占期（自 claim 至 Queued 发布）：内容拷贝在簿记锁外（细锁口径：
    // 临界区仅簿记常数操作）；拷贝受单块峰值常量上限约束。
    ChanSlot& s = g_slots[idx];
    if (!path.empty()) {
        std::memcpy(s.path, path.data(), path.size());
    }
    s.path[path.size()] = '\0';
    if (!bytes.empty()) {
        std::memcpy(s.data, bytes.data(), bytes.size());
    }
    s.size = static_cast<u32>(bytes.size());

    {
        std::lock_guard<std::mutex> lock(g_channelMutex);
        g_fifo[(g_fifoHead + g_fifoCount) % kChannelQueueDepth] = idx;
        ++g_fifoCount;
        // Queued 发布（release）：先 FIFO 后状态——泵取（互斥内 pop）必然可见
        // Queued；Poll 免锁 acquire 读同序可见。
        s.state.store(static_cast<u8>(ChanState::Queued), std::memory_order_release);
    }
    // O(1) 论证：两次临界区均为簿记常数操作（free 栈弹栈 / FIFO 单位入队），
    // 拷贝字节受 kChannelMaxBytes 编译期常量上限约束；无 IO/系统调用/堆分配
    // ——投递点立即返回零阻塞（<1µs 口径，详设 §6）。
    return Result<IoSubmitToken>{kErrorOk,
                                 IoSubmitToken{idx, s.generation.load(std::memory_order_acquire)}};
}

// ======== §2.9 IoSubmitPoll（[Any]；三态透传，免锁读发布点）====================

ErrorCode IoSubmitPoll(IoSubmitToken token) {
    // 票据校验：失效/越界票据回退 Busy 承载值（防复用误轮询 + 不静默丢弃；
    // 消费侧经 THR-R08 截止时间有界兜底）。
    if (!token.IsValid() || token.index >= kChannelQueueDepth) {
        return kErrChannelBusy; // Core 通用段 Busy，详设 §2.9/§4.4
    }
    const ChanSlot& s = g_slots[token.index];
    // 代际校验：已被复用的旧票据不误读新投递状态（自查项：防复用误轮询）。
    if (s.generation.load(std::memory_order_acquire) != token.generation) {
        return kErrChannelBusy;
    }
    switch (static_cast<ChanState>(s.state.load(std::memory_order_acquire))) {
        case ChanState::Claimed: // 认领未入队（防御态：有效票据不可达，见状态机注记）
        case ChanState::Queued:  // 已接单未取走
        case ChanState::Writing: // IO 线程写盘中
        case ChanState::Free:    // 防御态（有效票据存续期槽位非 Free，理论不可达）
            return kErrChannelBusy; // Pending（PF-F 4A：含取消请求已发出未停止）
        case ChanState::Done:
            return kErrorOk; // Done（后台访问已结束，含文件提交）
        case ChanState::ErrDone:
            return s.terminalCode; // Err（错误码透传，含失败清理完成后的终态）
    }
    return kErrChannelBusy; // 不可达兜底（u8 越界表示违约，回退 Pending 语义）
}

// ======== internal 泵（C-ARB-6 消费面接缝；由 Asset IO 线程周期驱动）===========

namespace platform_detail {

u32 IoChannelPump(u32 max_entries) {
    u32 consumed = 0;
    while (consumed < max_entries) { // 有界步进：至多消费 max_entries 条
        u32 idx = 0;
        {
            std::lock_guard<std::mutex> lock(g_channelMutex);
            if (g_fifoCount == 0) {
                break; // 队列空：零阻塞立即返回（无自旋/睡眠等待）
            }
            idx = g_fifo[g_fifoHead];
            g_fifoHead = (g_fifoHead + 1u) % kChannelQueueDepth;
            --g_fifoCount;
        }
        ChanSlot& s = g_slots[idx];
        KASSERT(s.state.load(std::memory_order_acquire) ==
                    static_cast<u8>(ChanState::Queued),
                "IoChannelPump 取得非 Queued 槽位（簿记状态机违约，index={}）", idx);
        s.state.store(static_cast<u8>(ChanState::Writing), std::memory_order_release);
        // 写盘执行面 = 本叶 FileSystem 阻塞原语（THR-R04 边界：泵须由 Asset IO
        // 线程驱动；误用在其内部 DEBUG 违规断言处暴露）。
        const ErrorCode ec = FileSystem::WriteFileBlocking(
            std::string_view{s.path}, std::span<const u8>{s.data, s.size});
        s.terminalCode = ec;
        if (ec != kErrorOk) {
            Log(LogLevel::Warn, "core.platform",
                "IoChannelPump 写盘失败（path={} code={:#x}）", std::string_view{s.path}, ec);
            s.state.store(static_cast<u8>(ChanState::ErrDone), std::memory_order_release);
            // 终态发布（含失败清理完成——PF-F：Err 只在后台访问已结束时发布）
        } else {
            s.state.store(static_cast<u8>(ChanState::Done), std::memory_order_release);
            // 文件提交完成（PF-F：Done 只在后台访问已结束时发布）
        }
        ++consumed;
    }
    return consumed;
}

} // namespace platform_detail

} // namespace engine::core
