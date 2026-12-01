// =============================================================================
// Core/diag 叶子实现：崩溃隔离（CrashReporter，internal）+ CPU 打点（v1-frozen）
// 详设路径：docs/core/diag_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2（API 契约）/ §3（数据模型与所有权）/ §4（关键时序）/
//           §5（失败表）；rules/engine_rules.yaml（THR-R01 线程标注 / THR-R06
//           本叶零线程创建 / MEM-R01 容器绑定引擎 allocator：本文件零裸
//           malloc/free/new/delete 直呼，全部缓冲经 MemAlloc/MemFree，Tag=Temp
//           口径（父 §6 Core 总驻留记账））
// 上游 include（include 根=项目根，一律 "core/xxx.hpp" 形式）：
//           core/base_types.hpp（MemTag/Log/KASSERT）/ core/memory.hpp
//           （ReserveEmergency/MemQueryStats/QueryArenaOverflowStats）/
//           core/platform.hpp（CpuTick）/ core/eventbus.hpp
//           （EventQueueSnapshot——diag 专用 internal 白名单访问器）
// 信号安全口径（详设 §5）：处理器内仅 open/write/close + 白名单操作集 +
//           受限分配器（应急储备 O(1) 划拨，DG-5 预扣固化零分配零锁）；
//           名字池分块字节发布后不可变（无锁读侧安全）。
// =============================================================================

#include "core/diag.hpp"

#include "core/base_types.hpp"
#include "core/eventbus.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

namespace engine::core {
namespace {

// ---- internal 常量（详设 §3/§9 DG-2 候选 B 口径）-----------------------------
constexpr u64 kAllocAlign = 16;          // MemAlloc 对齐口径（2 的幂且 16..65536）
constexpr u64 kPageRecords = 4096;       // 每页记录容量（换页结构）
constexpr u64 kSealedPageCap = 8;        // 每线程封存页软上限（环形裁剪）
constexpr u64 kSealedPageHardCap = 256;  // 读侧在途推迟裁剪时的兜底硬上限
constexpr u32 kNameCacheSlots = 16;      // 线程内名字缓存（热路径零查池，<100ns）
constexpr u64 kNameChunkBytes = 4096;    // 名字池分块容量（块内字节发布后不可变）
constexpr u32 kCrashZoneTail = 16;       // 崩溃报告打点尾部截断（详设 §8 边界）

// ---- 数据结构（详设 §3：Zone 记录 POD；缓冲内存 Tag=Temp）---------------------
// 注：ZonePage/ZoneBuffer/NameChunk 经 MemAlloc 裸内存使用（引擎 allocator 绑定
// 口径），创建点逐字段显式初始化（无 NSDMI 依赖）。

struct ZonePage {
  ZoneRecord* records;
  u64 capacity;
  std::atomic<u64> count;  // 发布计数：记录写全后 release 自增，读侧 acquire
  u64 sealedEpoch;         // 封存时的换页代（诊断用途）
  ZonePage* next;          // 封存链（属主线程独写，头插 = 最新在前）
};

struct OpenZone {
  ZoneRecord* rec;  // BeginZone 已发布、EndZone 待回填 endTick
  ZonePage* page;   // 裁剪保护：含未闭合记录的页不回收
};

struct ZoneBuffer {
  ZonePage* current;           // 当前写入页（属主线程独占写）
  ZonePage* sealedHead;        // 封存页链头（最新在前）
  u64 sealedCount;
  u64 lastFlipEpoch;
  u32 depth;                   // 嵌套栈深度（≤ kZoneMaxDepth）
  u32 threadIndex;
  u32 registryGen = 0;         // 创建期装配代际快照（TLS 失效协议，见 g_registryGen）
  bool disabled;               // 分配失败禁用（详设 §5：Zone 变 no-op）
  OpenZone opens[kZoneMaxDepth];
  ZoneBuffer* next;            // 全局注册链（append-only，关停期统一回收）
  char threadName[64];
  u64 threadKey;               // pthread_self 值（诊断标识）
};

struct NameRef {
  u32 offset = 0;
  u32 length = 0;
};

struct NameChunk {
  NameChunk* next;
  u64 baseOffset;  // 块首字节的全局逻辑偏移
  u64 used;
  u64 cap;
  char* bytes;  // MemAlloc；发布后内容不可变（崩溃读侧无锁安全）
};

// ---- TLS（打点缓冲惰性创建，详设 §4 初始化时序；零跨线程同步）----------------

struct TlsSlot {
  ZoneBuffer* buffer = nullptr;
  u32 cacheGen = 0;  // 名称缓存所属装配代际（≠ g_registryGen 即整表失效）
  struct {
    const char* data = nullptr;
    u32 length = 0;
    u32 offset = 0;
  } names[kNameCacheSlots];
};
thread_local TlsSlot t_tls;

// ---- 全局状态 ------------------------------------------------------------------
std::atomic<ZoneBuffer*> g_registryHead{nullptr};
std::atomic<u32> g_registryGen{0}; // 装配代际（关停 +1）：thread_local buffer/名称
                                   // 缓存悬挂失效判据——关停释放全部 ZoneBuffer
                                   // 与名称池，但 t_tls（属主线程私有）无法被他线程
                                   // 复位；重装配周期属主线程凭代际失配自检丢弃
                                   // （core-F testing 首跑 core/runtime 重 Init 用例
                                   // EXC_BAD_ACCESS 根因：EnsureBuffer 见非空悬挂
                                   // 指针直接返回已释放缓冲）
std::atomic<u32> g_threadIndexNext{0};
std::atomic<u64> g_flipEpoch{1};
std::atomic<u64> g_readerDepth{0};  // 快照读侧深度（页裁剪护栏）
std::atomic<bool> g_zonesAlive{false};
u64 g_overflowLastCount = 0;  // DiagPollOverflowStats 增量游标（关停复位，DEF-2）
u64 g_overflowLastBytes = 0;
std::atomic<bool> g_reserveRegistered{false};
std::atomic<bool> g_installed{false};
std::atomic<bool> g_inCrashHandler{false};

std::mutex g_nameAppendMutex;          // 仅名字登记追加路径（冷路径）
NameChunk* g_nameChunkHead = nullptr;  // 链首（最旧块）；链接先于 len release 发布
NameChunk* g_nameChunkTail = nullptr;
std::atomic<u64> g_namePoolLen{0};     // 全局逻辑长度（release 发布）

struct sigaction g_prevActions[4] = {};  // 安装前旧处置（Shutdown 恢复）

// 快照暂存区（ReadZones 冷路径互斥保护；视图失效点，详设 §3 指针约束）
std::mutex g_snapshotMutex;
ZoneRecord* g_snapRecords = nullptr;
u64 g_snapRecordCount = 0;
char* g_snapPool = nullptr;
u64 g_snapPoolBytes = 0;

// ---- 名字池（登记制；逻辑偏移稳定；分块字节发布后不可变）----------------------

NameRef InternName(std::string_view name) noexcept {
  // 热路径缓存（契约假设：同名打点传入同一静态字面量地址——ZoneScoped/字面量口径）
  auto& cache = t_tls.names;
  if (t_tls.cacheGen != g_registryGen.load(std::memory_order_acquire)) {
    // 装配代际失配 = 旧周期缓存（offset 指向已释放名称池，重装配后错位）
    // ——整表作废（TLS 失效协议，见 g_registryGen 注记）
    for (u32 i = 0; i < kNameCacheSlots; ++i) {
      cache[i] = {};
    }
    t_tls.cacheGen = g_registryGen.load(std::memory_order_acquire);
  }
  for (u32 i = 0; i < kNameCacheSlots; ++i) {
    if (cache[i].length == name.size() && cache[i].data == name.data()) {
      return NameRef{cache[i].offset, cache[i].length};
    }
  }
  // 冷路径：全局查池 + 追加（互斥；块内字节发布后不可变，崩溃读侧无锁安全）
  std::lock_guard<std::mutex> lock(g_nameAppendMutex);
  const u64 total = g_namePoolLen.load(std::memory_order_acquire);
  for (NameChunk* c = g_nameChunkHead; c != nullptr && c->baseOffset < total; c = c->next) {
    u64 pos = 0;
    while (pos + 4 <= c->used && c->baseOffset + pos < total) {
      u32 len = 0;
      std::memcpy(&len, c->bytes + pos, 4);  // 条目布局：[u32 len][bytes]
      if (c->baseOffset + pos + 4 + len > total) {
        break;
      }
      if (len == name.size() && (len == 0 || std::memcmp(c->bytes + pos + 4, name.data(), len) == 0)) {
        return NameRef{static_cast<u32>(c->baseOffset + pos + 4), len};
      }
      pos += 4 + len;
    }
  }
  // 追加新条目（单块内完整存放，禁止跨块）
  const u64 need = 4 + name.size();
  if (need > (u64{1} << 30)) {
    return NameRef{0, 0};  // 异常超长名：降级空名（详设 §5 口径）
  }
  NameChunk* c = g_nameChunkTail;
  const u64 chunkCap = need > kNameChunkBytes ? need : kNameChunkBytes;
  if (c == nullptr || c->used + need > c->cap) {
    void* chunkMem = MemAlloc(sizeof(NameChunk), kAllocAlign, MemTag::Temp);
    void* byteMem = MemAlloc(chunkCap, kAllocAlign, MemTag::Temp);
    if (chunkMem == nullptr || byteMem == nullptr) {
      if (chunkMem != nullptr) {
        MemFree(chunkMem);
      }
      if (byteMem != nullptr) {
        MemFree(byteMem);
      }
      return NameRef{0, 0};  // 登记失败：降级空名（详设 §5 单项缺失不阻断）
    }
    NameChunk* nc = static_cast<NameChunk*>(chunkMem);
    nc->next = nullptr;
    nc->baseOffset = g_namePoolLen.load(std::memory_order_relaxed);
    nc->used = 0;
    nc->cap = chunkCap;
    nc->bytes = static_cast<char*>(byteMem);
    if (g_nameChunkTail == nullptr) {
      g_nameChunkHead = nc;
    } else {
      g_nameChunkTail->next = nc;
    }
    g_nameChunkTail = nc;
    c = nc;
  }
  const u32 len32 = static_cast<u32>(name.size());
  std::memcpy(c->bytes + c->used, &len32, 4);
  std::memcpy(c->bytes + c->used + 4, name.data(), name.size());
  const u32 offset = static_cast<u32>(c->baseOffset + c->used + 4);
  c->used += need;
  g_namePoolLen.store(c->baseOffset + c->used, std::memory_order_release);  // 发布
  return NameRef{offset, len32};
}

// ---- 每线程缓冲与换页（DG-2 候选 B：每线程分页 + 换页归并）--------------------

ZonePage* AllocPage() noexcept {
  void* mem = MemAlloc(sizeof(ZonePage) + kPageRecords * sizeof(ZoneRecord), kAllocAlign,
                       MemTag::Temp);
  if (mem == nullptr) {
    return nullptr;
  }
  ZonePage* page = static_cast<ZonePage*>(mem);
  page->records = reinterpret_cast<ZoneRecord*>(static_cast<char*>(mem) + sizeof(ZonePage));
  page->capacity = kPageRecords;
  page->count.store(0, std::memory_order_relaxed);
  page->sealedEpoch = 0;
  page->next = nullptr;
  return page;
}

ZoneBuffer* EnsureBuffer() noexcept {
  ZoneBuffer* buf = t_tls.buffer;
  if (buf != nullptr) {
    if (buf->registryGen == g_registryGen.load(std::memory_order_acquire)) {
      return buf;
    }
    // 代际失配 = 旧装配周期悬挂缓冲（关停已回收）——自检丢弃后按新建走
    //（TLS 失效协议，见 g_registryGen 注记；core-F 重 Init 用例崩溃根因修复）
    t_tls.buffer = nullptr;
    buf = nullptr;
  }
  if (!g_zonesAlive.load(std::memory_order_acquire)) {
    return nullptr;  // 关停后 no-op（诊断降级）
  }
  void* mem = MemAlloc(sizeof(ZoneBuffer), kAllocAlign, MemTag::Temp);
  if (mem == nullptr) {
    return nullptr;
  }
  buf = static_cast<ZoneBuffer*>(mem);
  std::memset(buf, 0, sizeof(ZoneBuffer));  // 裸内存逐字段零初始化（opens/depth 等）
  buf->threadIndex = g_threadIndexNext.fetch_add(1, std::memory_order_relaxed);
  buf->registryGen = g_registryGen.load(std::memory_order_acquire);
  buf->threadKey = static_cast<u64>(reinterpret_cast<uintptr_t>(pthread_self()));
  pthread_getname_np(pthread_self(), buf->threadName, sizeof(buf->threadName));
  buf->next = g_registryHead.load(std::memory_order_relaxed);
  while (!g_registryHead.compare_exchange_weak(buf->next, buf, std::memory_order_release,
                                               std::memory_order_relaxed)) {
  }
  t_tls.buffer = buf;
  return buf;
}

void TrimSealed(ZoneBuffer& buf) noexcept {
  while (buf.sealedCount > kSealedPageCap) {
    // 裁剪护栏：读侧在途时推迟（快照拷贝期间页必须存活，详设 §3 视图安全）；
    // 硬上限兜底防无界增长（诊断产物降级口径）
    if (buf.sealedCount <= kSealedPageHardCap &&
        g_readerDepth.load(std::memory_order_acquire) != 0) {
      return;
    }
    ZonePage* prev = nullptr;
    ZonePage* p = buf.sealedHead;
    while (p->next != nullptr) {
      prev = p;
      p = p->next;
    }
    for (u32 i = 0; i < buf.depth; ++i) {
      if (buf.opens[i].page == p) {
        return;  // 未闭合记录引用该页：推迟回收（EndZone 跨换页回填安全，详设 §3）
      }
    }
    if (prev != nullptr) {
      prev->next = nullptr;
    } else {
      buf.sealedHead = nullptr;
    }
    MemFree(p);  // 页结构 + 记录数组同块分配，单次回收
    --buf.sealedCount;
  }
}

void SealCurrent(ZoneBuffer& buf) noexcept {
  if (buf.current == nullptr || buf.current->count.load(std::memory_order_relaxed) == 0) {
    return;  // 空页不封存（换页后记录连续性：记录原地接续）
  }
  buf.current->sealedEpoch = g_flipEpoch.load(std::memory_order_relaxed);
  buf.current->next = buf.sealedHead;
  buf.sealedHead = buf.current;
  buf.current = nullptr;
  ++buf.sealedCount;
  TrimSealed(buf);
}

// 记录追加（属主线程独占写；count release 发布，读侧 acquire 可见完整记录）
ZoneRecord* AppendRecord(ZoneBuffer& buf, const NameRef& name, u8 kind, u64 delta) noexcept {
  if (buf.current == nullptr ||
      buf.current->count.load(std::memory_order_relaxed) >= buf.current->capacity) {
    SealCurrent(buf);  // 页满 → 封存换页
    ZonePage* page = AllocPage();
    if (page == nullptr) {
      buf.disabled = true;  // 详设 §5：分配失败 → 该线程打点禁用 + Warn（业务无感）
      Log(LogLevel::Warn, "core.diag", "打点缓冲页分配失败，该线程打点禁用（Zone 变 no-op）");
      return nullptr;
    }
    buf.current = page;
  }
  ZonePage* page = buf.current;
  const u64 idx = page->count.load(std::memory_order_relaxed);
  ZoneRecord* rec = page->records + idx;
  rec->nameOffset = name.offset;
  rec->nameLength = name.length;
  rec->threadIndex = buf.threadIndex;
  rec->reserved = 0;
  rec->beginTick = (kind == 0) ? CpuTick() : 0;
  rec->endTick = 0;
  rec->delta = delta;
  rec->kind = kind;
  page->count.store(idx + 1, std::memory_order_release);  // 发布
  return rec;
}

// ---- 崩溃报告（internal 简化文本格式；DG-1 待权衡 → 自有格式候选 B 口径）-------

struct CrashWriter {
  char* data = nullptr;
  u64 capacity = 0;
  u64 length = 0;
  bool truncated = false;

  void Put(char c) noexcept {
    if (length < capacity) {
      data[length++] = c;
    } else {
      truncated = true;
    }
  }
  void Str(const char* s) noexcept {
    for (; *s != '\0'; ++s) {
      Put(*s);
    }
  }
  void Sv(std::string_view s) noexcept {
    for (char c : s) {
      Put(c);
    }
  }
  void Num(u64 v) noexcept {
    char tmp[24];
    u32 n = 0;
    do {
      tmp[n++] = static_cast<char>('0' + (v % 10));
      v /= 10;
    } while (v != 0);
    while (n > 0) {
      Put(tmp[--n]);
    }
  }
};

void AppendReportName(CrashWriter& w, u32 offset, u32 length) noexcept {
  const u64 poolLen = g_namePoolLen.load(std::memory_order_acquire);
  for (NameChunk* c = g_nameChunkHead; c != nullptr; c = c->next) {
    if (offset >= c->baseOffset && offset + length <= c->baseOffset + c->used &&
        offset + length <= poolLen) {
      w.Sv(std::string_view(c->bytes + (offset - c->baseOffset), length));
      return;
    }
  }
  w.Str("<name-unavailable>");  // 快照单项缺失降级（详设 §5）
}

void AppendMemTagStats(CrashWriter& w) noexcept {
  w.Str("== memtag stats ==\n");
  for (size_t i = 0; i < kMemTagCount; ++i) {
    const MemStats st = MemQueryStats(static_cast<MemTag>(i));
    w.Str("tag ");
    w.Num(static_cast<u64>(i));
    w.Str(": liveBytes=");
    w.Num(st.liveBytes);
    w.Str(" liveCount=");
    w.Num(st.liveCount);
    w.Str(" allocRatePerSec=");
    w.Num(st.allocRatePerSec);
    w.Str(" peakBytes=");
    w.Num(st.peakBytes);
    w.Put('\n');
  }
}

void AppendRecordLine(CrashWriter& w, const ZoneRecord& rec) noexcept {
  AppendReportName(w, rec.nameOffset, rec.nameLength);
  w.Str(" begin=");
  w.Num(rec.beginTick);
  w.Str(" end=");
  w.Num(rec.endTick);
  w.Str(" kind=");
  w.Num(rec.kind);
  w.Str(" delta=");
  w.Num(rec.delta);
  w.Put('\n');
}

void AppendZoneTail(CrashWriter& w) noexcept {
  w.Str("== zone tail ==\n");
  for (ZoneBuffer* b = g_registryHead.load(std::memory_order_acquire); b != nullptr; b = b->next) {
    w.Str("[thread ");
    w.Num(b->threadIndex);
    w.Str(" ");
    w.Str(b->threadName);
    w.Str("]\n");
    ZonePage* ordered[kSealedPageHardCap];
    u32 np = 0;
    for (ZonePage* p = b->sealedHead; p != nullptr && np < kSealedPageHardCap; p = p->next) {
      ordered[np++] = p;
    }
    u64 printed = 0;
    for (u32 i = np; i-- > 0 && printed < kCrashZoneTail;) {  // 尾→头 = 时间序
      const ZonePage* p = ordered[i];
      const u64 n = p->count.load(std::memory_order_acquire);
      for (u64 j = 0; j < n && printed < kCrashZoneTail; ++j, ++printed) {
        AppendRecordLine(w, p->records[j]);
      }
    }
    if (b->current != nullptr) {
      const u64 n = b->current->count.load(std::memory_order_acquire);
      for (u64 j = 0; j < n && printed < kCrashZoneTail; ++j, ++printed) {
        AppendRecordLine(w, b->current->records[j]);
      }
    }
  }
}

void AppendEventSnapshot(CrashWriter& w) noexcept {
  w.Str("== event queue snapshot ==\n");
  // 【diag 专用 internal 访问器，白名单登记 diag 叶（eventbus 详设 §2.3）】
  // 总线已销毁时访问器返回空快照（详设 §5：单项缺失不阻断）；DG-3 候选 B：
  // 访问器全量，报告按应急储备池容量截断（w.truncated）。
  const std::vector<Event> events = EventQueueSnapshot();
  for (const Event& e : events) {
    w.Str("event id=");
    w.Num(e.id);
    w.Str(" typeTag=");
    w.Num(e.typeTag);
    w.Str(" payloadBytes=");
    w.Num(static_cast<u64>(e.payload.size()));
    w.Put('\n');
  }
}

void AppendLogSnapshot(CrashWriter& w) noexcept {
  w.Str("== log snapshot ==\n");
  // base_types BT-1 开放项 = 同步串行后端：日志逐条 flush 落盘/控制台，契约面无
  // 日志尾部缓冲访问器（base_types 详设 §2.4）——落盘日志文件即日志快照持久形态；
  // 本段记录降级说明（详设 §5：单项缺失不阻断）。
  w.Str("log-tail accessor unavailable (base_types BT-1 synchronous backend); "
        "durable log = file/console sink\n");
}

const char* SignalName(int sig) noexcept {
  switch (sig) {
    case SIGSEGV:
      return "SIGSEGV";
    case SIGBUS:
      return "SIGBUS";
    case SIGABRT:
      return "SIGABRT";
    case SIGFPE:
      return "SIGFPE";
    default:
      return "UNKNOWN";
  }
}

void WriteReportFile(const char* path, const char* data, u64 len) noexcept {
  // minidump 通道 internal（详设 §1.2 禁令：不暴露公共 API）；open/write/close
  // 为白名单操作集（详设 §5）；报告缺失优于无终止。
  const int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    return;
  }
  while (len > 0) {
    const ssize_t n = ::write(fd, data, static_cast<size_t>(len));
    if (n <= 0) {
      break;
    }
    data += n;
    len -= static_cast<u64>(n);
  }
  ::close(fd);
}

void WriteCrashReport(int sig, const EmergencyPool& pool) noexcept {
  char path[64];
  CrashWriter pw;
  pw.data = path;
  pw.capacity = sizeof(path);
  pw.Str("crash_report_");
  pw.Num(static_cast<u64>(getpid()));
  pw.Str(".dmp");

  if (pool.IsEmpty()) {
    // 详设 §5：应急储备耗尽 → 最小快照（栈缓冲，零受限分配）→ 仍落盘 → 直接终止
    char stackBuf[512];
    CrashWriter w;
    w.data = stackBuf;
    w.capacity = sizeof(stackBuf);
    w.Str("KESTREL crash report (minimal: emergency reserve exhausted)\nsignal=");
    w.Str(SignalName(sig));
    w.Str(" pid=");
    w.Num(static_cast<u64>(getpid()));
    w.Str(" threadKey=");
    w.Num(static_cast<u64>(reinterpret_cast<uintptr_t>(pthread_self())));
    w.Put('\n');
    WriteReportFile(path, w.data, w.length);
    return;
  }
  // 受限分配器写入口径：报告缓冲 = 应急储备租借分区（DG-5 预扣固化，零分配）
  CrashWriter w;
  w.data = static_cast<char*>(pool.base);
  w.capacity = pool.capacity;
  w.Str("KESTREL crash report (internal simplified format; DG-1 pending)\nsignal=");
  w.Str(SignalName(sig));
  w.Str(" pid=");
  w.Num(static_cast<u64>(getpid()));
  w.Str(" threadKey=");
  w.Num(static_cast<u64>(reinterpret_cast<uintptr_t>(pthread_self())));
  {
    char tname[64] = {};
    pthread_getname_np(pthread_self(), tname, sizeof(tname));
    w.Str(" threadName=");
    w.Str(tname);
  }
  w.Put('\n');
  AppendMemTagStats(w);    // MemTag 统计（详设 §2.2 快照聚合）
  AppendZoneTail(w);       // 打点尾部（截断 kCrashZoneTail/线程，详设 §8 边界）
  AppendEventSnapshot(w);  // 事件队列快照（eventbus internal 访问器）
  AppendLogSnapshot(w);    // 日志快照（BT-1 无访问器 → 降级说明）
  if (w.truncated) {
    w.Str("\n[report truncated: emergency pool capacity]\n");
  }
  WriteReportFile(path, w.data, w.length);
}

void CrashSignalHandler(int sig, siginfo_t* info, void* ucontext) noexcept {
  (void)info;
  (void)ucontext;
  if (g_inCrashHandler.exchange(true, std::memory_order_acq_rel)) {
    // 详设 §5：快照生成中二次信号 → 恢复默认处置后直接终止（放弃报告，防递归）
    ::signal(sig, SIG_DFL);
    std::abort();
  }
  // 受限分配器：ReserveEmergency O(1) 划拨（DG-5/MEM-3 已放行：预扣固化分区，
  // 零分配零锁，异步信号安全）；储备耗尽返回空租借 → 最小快照降级（§5）
  const EmergencyPool pool = ReserveEmergency();
  WriteCrashReport(sig, pool);
  std::abort();  // 详设 §1.1：崩溃隔离终点
}

// ---- 快照页序收集（封存链尾→头 = 时间序；换页后记录连续性，详设 §8）-----------

u32 GatherPagesChrono(ZoneBuffer& buf, ZonePage** out, u32 cap) noexcept {
  u32 n = 0;
  for (ZonePage* p = buf.sealedHead; p != nullptr && n < cap; p = p->next) {
    out[n++] = p;
  }
  for (u32 i = 0; i < n / 2; ++i) {  // 头插链反转为时间序
    ZonePage* tmp = out[i];
    out[i] = out[n - 1 - i];
    out[n - 1 - i] = tmp;
  }
  if (buf.current != nullptr && n < cap) {
    out[n++] = buf.current;
  }
  return n;
}

} // namespace

// ---- §2.1 CPU 打点（v1-frozen）------------------------------------------------

void BeginZone(std::string_view name) noexcept {
  g_zonesAlive.store(true, std::memory_order_release); // 惰性使能：首次打点置活（DEF-1）
  ZoneBuffer* buf = EnsureBuffer();
  if (buf == nullptr || buf->disabled) {
    return;  // 诊断降级：Zone 变 no-op（详设 §5）
  }
  if (buf->lastFlipEpoch != g_flipEpoch.load(std::memory_order_relaxed)) {
    SealCurrent(*buf);  // EndFrame 换页触发（runtime 原语置代，属主线程自行封存）
    buf->lastFlipEpoch = g_flipEpoch.load(std::memory_order_relaxed);
  }
  if (buf->depth >= kZoneMaxDepth) {
#ifndef NDEBUG
    KASSERT(false, "Zone 嵌套超过上限 32（详设 §5：DEBUG 断言；RELEASE 静默丢弃）");
#endif
    return;  // RELEASE 静默丢弃深层记录
  }
  const NameRef nm = InternName(name);
  ZoneRecord* rec = AppendRecord(*buf, nm, 0, 0);
  if (rec == nullptr) {
    return;
  }
  buf->opens[buf->depth].rec = rec;
  buf->opens[buf->depth].page = buf->current;
  ++buf->depth;
}

void EndZone() noexcept {
  ZoneBuffer* buf = t_tls.buffer;
  if (buf != nullptr &&
      buf->registryGen != g_registryGen.load(std::memory_order_acquire)) {
    t_tls.buffer = nullptr; // 旧装配周期悬挂缓冲（TLS 失效协议）——no-op 降级
    buf = nullptr;
  }
  if (buf == nullptr || buf->disabled || buf->depth == 0) {
    return;  // 未配对 no-op
  }
  --buf->depth;
  OpenZone& open = buf->opens[buf->depth];
  open.rec->endTick = CpuTick();  // 页可能已封存——页存活保证（裁剪跳过在开记录页）
}

void ZoneCounter(std::string_view name, u64 delta) noexcept {
  g_zonesAlive.store(true, std::memory_order_release); // 惰性使能：首次打点置活（DEF-1）
  ZoneBuffer* buf = EnsureBuffer();
  if (buf == nullptr || buf->disabled) {
    return;
  }
  if (buf->lastFlipEpoch != g_flipEpoch.load(std::memory_order_relaxed)) {
    SealCurrent(*buf);
    buf->lastFlipEpoch = g_flipEpoch.load(std::memory_order_relaxed);
  }
  AppendRecord(*buf, InternName(name), 1, delta);
}

ZoneSnapshotView ReadZones() noexcept {
  std::lock_guard<std::mutex> lock(g_snapshotMutex);
  ZoneSnapshotView view{};  // 空视图 = 单项缺失降级口径（详设 §5）
  if (!g_zonesAlive.load(std::memory_order_acquire)) {
    return view;
  }
  // 上一次暂存释放 = 视图失效点（详设 §3：禁止调用方缓存跨换页周期，契约文档化）
  if (g_snapRecords != nullptr) {
    MemFree(g_snapRecords);
    g_snapRecords = nullptr;
  }
  if (g_snapPool != nullptr) {
    MemFree(g_snapPool);
    g_snapPool = nullptr;
  }
  g_snapRecordCount = 0;
  g_snapPoolBytes = 0;

  const u64 poolLen = g_namePoolLen.load(std::memory_order_acquire);
  g_readerDepth.fetch_add(1, std::memory_order_acq_rel);  // 页裁剪护栏
  u64 total = 0;
  for (ZoneBuffer* b = g_registryHead.load(std::memory_order_acquire); b != nullptr; b = b->next) {
    for (ZonePage* p = b->sealedHead; p != nullptr; p = p->next) {
      total += p->count.load(std::memory_order_acquire);
    }
    if (b->current != nullptr) {
      total += b->current->count.load(std::memory_order_acquire);
    }
  }
  if (total > 0) {
    g_snapRecords = static_cast<ZoneRecord*>(
        MemAlloc(total * sizeof(ZoneRecord), kAllocAlign, MemTag::Temp));
    if (g_snapRecords == nullptr) {
      g_readerDepth.fetch_sub(1, std::memory_order_acq_rel);
      return view;  // 暂存分配失败 → 空视图（详设 §5 降级，业务无感）
    }
    u64 written = 0;
    ZonePage* ordered[kSealedPageHardCap];
    for (ZoneBuffer* b = g_registryHead.load(std::memory_order_acquire); b != nullptr;
         b = b->next) {
      const u32 np = GatherPagesChrono(*b, ordered, static_cast<u32>(kSealedPageHardCap));
      for (u32 i = 0; i < np && written < total; ++i) {
        u64 n = ordered[i]->count.load(std::memory_order_acquire);
        if (written + n > total) {
          n = total - written;  // 计数/拷贝两遍间新增记录：按预算截断（诊断口径）
        }
        std::memcpy(g_snapRecords + written, ordered[i]->records,
                    static_cast<size_t>(n) * sizeof(ZoneRecord));
        written += n;
      }
    }
    g_snapRecordCount = written;
    if (poolLen > 0) {
      g_snapPool = static_cast<char*>(MemAlloc(poolLen, kAllocAlign, MemTag::Temp));
      if (g_snapPool != nullptr) {
        for (NameChunk* c = g_nameChunkHead; c != nullptr && c->baseOffset < poolLen;
             c = c->next) {
          const u64 n = c->used < poolLen - c->baseOffset ? c->used : poolLen - c->baseOffset;
          std::memcpy(g_snapPool + c->baseOffset, c->bytes, static_cast<size_t>(n));
        }
        g_snapPoolBytes = poolLen;
      }  // 名字池暂存失败：记录仍在（名字渲染缺省，详设 §5 单项缺失不阻断）
    }
    view.records = g_snapRecords;
    view.recordCount = g_snapRecordCount;
    view.namePool = g_snapPool;
    view.namePoolBytes = g_snapPoolBytes;
  }
  g_readerDepth.fetch_sub(1, std::memory_order_acq_rel);
  return view;
}

// ---- internal（runtime 编排原语，详设 §2.2 / §4）------------------------------

void CrashReserveRegister() noexcept {
  // 详设 §4 初始化时序（memory↔diag，DG-5+MEM-3 已放行）：GeneralHeapInit
  // （memory 侧预扣固化分区）→ 本登记（配额票据登记，无运行时分配动作）→
  // CrashReporterInstall → jobs 启动。
  g_reserveRegistered.store(true, std::memory_order_release);
}

void CrashReporterInstall() noexcept {
#ifndef NDEBUG
  KASSERT(g_reserveRegistered.load(std::memory_order_acquire),
          "CrashReporterInstall 须在储备登记之后调用（memory↔diag 时序契约，详设 §4）");
#endif
  bool expected = false;
  if (!g_installed.compare_exchange_strong(expected, true, std::memory_order_acq_rel,
                                           std::memory_order_acquire)) {
    return;  // 幂等：重复安装 no-op
  }
  struct sigaction sa {};
  sa.sa_sigaction = &CrashSignalHandler;
  sa.sa_flags = SA_SIGINFO;  // 处置不复位；再入由 g_inCrashHandler 防护（详设 §5）
  sigemptyset(&sa.sa_mask);
  const int sigs[4] = {SIGSEGV, SIGBUS, SIGABRT, SIGFPE};
  for (u32 i = 0; i < 4; ++i) {
    ::sigaction(sigs[i], &sa, &g_prevActions[i]);  // 保存旧处置供 Shutdown 恢复
  }
}

void CrashReporterShutdown() noexcept {
  bool expected = true;
  if (g_installed.compare_exchange_strong(expected, false, std::memory_order_acq_rel,
                                          std::memory_order_acquire)) {
    const int sigs[4] = {SIGSEGV, SIGBUS, SIGABRT, SIGFPE};
    for (u32 i = 0; i < 4; ++i) {
      ::sigaction(sigs[i], &g_prevActions[i], nullptr);  // 恢复安装前处置
    }
  }
  if (!g_zonesAlive.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  // 打点缓冲统一回收（详设 §4 销毁时序：runtime 编排须先行 join 全部线程；
  // DG-4 待权衡：打点落盘导出未启用，仅内存回收）+ 应急储备归还核销归 memory 侧
  // （随 GeneralHeap 销毁一并回收预扣分区，本叶无归还动作）。
  ZoneBuffer* b = g_registryHead.exchange(nullptr, std::memory_order_acq_rel);
  while (b != nullptr) {
    ZonePage* p = b->sealedHead;
    while (p != nullptr) {
      ZonePage* nx = p->next;
      MemFree(p);
      p = nx;
    }
    if (b->current != nullptr) {
      MemFree(b->current);
    }
    ZoneBuffer* nx = b->next;
    MemFree(b);
    b = nx;
  }
  {
    std::lock_guard<std::mutex> lock(g_snapshotMutex);
    if (g_snapRecords != nullptr) {
      MemFree(g_snapRecords);
      g_snapRecords = nullptr;
    }
    if (g_snapPool != nullptr) {
      MemFree(g_snapPool);
      g_snapPool = nullptr;
    }
    g_snapRecordCount = 0;
    g_snapPoolBytes = 0;
  }
  while (g_nameChunkHead != nullptr) {
    NameChunk* nx = g_nameChunkHead->next;
    MemFree(g_nameChunkHead->bytes);
    MemFree(g_nameChunkHead);
    g_nameChunkHead = nx;
  }
  g_nameChunkTail = nullptr;
  g_namePoolLen.store(0, std::memory_order_release);
  g_flipEpoch.store(1, std::memory_order_relaxed);
  g_readerDepth.store(0, std::memory_order_relaxed);
  g_threadIndexNext.store(0, std::memory_order_relaxed);
  g_reserveRegistered.store(false, std::memory_order_release);
  g_overflowLastCount = 0;  // DEF-2：关停复位增量游标（重装配周期首轮不漏计）
  g_overflowLastBytes = 0;
  g_registryGen.fetch_add(1, std::memory_order_release); // 装配代际 +1：全部
  // thread_local buffer/名称缓存于属主线程下次触达时凭失配自检丢弃（TLS 失效
  // 协议；释放侧无法触碰他线程 TLS）
}

void ZonesEndFramePageFlip() noexcept {
  // EndFrame 换页触发（详设 §4）：置代即可——各属主线程于下次写入前自行封存
  // （无跨线程同步，DG-2 候选 B 口径）；换页开销 O(缓冲页数)，常态 ≈0（详设 §6）。
  g_flipEpoch.fetch_add(1, std::memory_order_relaxed);
}

void DiagPollOverflowStats() noexcept {
  // [Game]（详设 §4 异步段）；memory::QueryArenaOverflowStats 累计值 → 增量并入
  // ZoneCounter 流（供性能面板，消费方在下游模块，经 ReadZones 只读面输出）。
  // 注：GeneralHeapInit 重置统计后 runtime 编排在 Init 后调用本原语即口径一致。
  const ArenaOverflowStats stats = QueryArenaOverflowStats();
  ZoneCounter("Memory/ArenaOverflowCount", stats.overflowAllocCount - g_overflowLastCount);
  ZoneCounter("Memory/ArenaOverflowBytes", stats.overflowTotalBytes - g_overflowLastBytes);
  g_overflowLastCount = stats.overflowAllocCount;
  g_overflowLastBytes = stats.overflowTotalBytes;
}

} // namespace engine::core
