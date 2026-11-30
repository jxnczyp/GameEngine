// =============================================================================
// Core/containers 叶子：L1-3 非并发顺序容器族
//   （Vector / HashMap / String / StringView / SparseSet / RingBuffer）
// 详设路径：docs/core/containers_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API / §3 所有权与指针失效 / §5 失败表；rules/
//           engine_rules.yaml（THR-R01 / MEM-R01 / MEM-R02 / API-R01 / API-R04）
// 上游依赖：memory 叶（MemAlloc/MemFree，include "core/memory.hpp"）、base_types 叶
//           （u8/u32/u64/ErrorCode/Log/KASSERT）；仅此 + C++ 标准库。
// 边界裁剪：不含 MPSC/SPSC（归 chan，本叶禁 include chan）；不含分配器实现；
//           不含线程安全包装（THR-R03：跨线程共享必须经 chan 载体）；不含序列化。
// 失败语义：扩容失败保持原缓冲与内容不变、返回失败态，不抛异常（API-R04/§5）；
//           错误码 Core 段 0x0001_0001 OutOfMemory（经 Warn 日志携带，登记走
//           父详设 §2.2 guardian 闸门——memory 叶 internal 占位先例同口径）。
// 实现规避：MEM-R01 符号扫描禁 "new "，元素构造/析构一律 std::construct_at /
//           std::destroy_at；缓冲一律 MemAlloc/MemFree（Tag 记账无旁路）。
// =============================================================================

#pragma once

#include "core/memory.hpp"

#include <cstring>
#include <functional>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>

namespace engine::core {

// 分段登记宿主 = base_types 叶（父详设 §2.2）；Core 段正式登记须走 guardian 闸门。
inline constexpr ErrorCode kErrorCoreOutOfMemory = 0x0001'0001;

// 非所有权视图包装：当次调用语义（API-R01），禁止跨帧持有（详设 §3）。
using StringView = std::string_view;

// ---- internal（非公共 API）----------------------------------------------------

// 迭代失效守卫（详设 §3/§8「迭代器失效 DEBUG 断言」）：创建时捕获宿主变更计数，
// 解引用时 DEBUG 断言未失效（KASSERT 内存安全类，Minimal 档仍生效）。
template <typename T>
class DenseIterator {
public:
  DenseIterator(T* ptr, const u64* mutations) noexcept : ptr_(ptr), mutations_(mutations), epoch_(*mutations) {}
  [[nodiscard]] T& operator*() const noexcept {
    KASSERT(*mutations_ == epoch_, "迭代器失效：创建后容器发生扩容/结构变更（详设 §3）");
    return *ptr_;
  }
  DenseIterator& operator++() noexcept { ++ptr_; return *this; }
  [[nodiscard]] bool operator!=(const DenseIterator& rhs) const noexcept { return ptr_ != rhs.ptr_; }

private:
  T* ptr_;
  const u64* mutations_; // 指向宿主容器变更计数（[非并发]，无同步设施）
  u64 epoch_;
};

// 缓冲对齐口径：≥ kMinAlign=16（MemAlloc 契约：2 的幂且 16..65536）。
template <typename T>
constexpr u64 ContainerAlign() noexcept { return alignof(T) < 16 ? 16 : alignof(T); }

// ---- §2 Vector<T>（[非并发]；密集连续；引擎 allocator 绑定 MEM-R01；扩容后旧
//      指针/迭代器全部失效，调用方不得缓存——§3）---------------------------------
template <typename T>
class Vector {
public:
  explicit Vector(MemTag tag, u64 initial_capacity) noexcept; // Tag 调用方指定（§4）；容量构造期必填；分配失败降级 0 容量（Warn，API-R04）
  Vector(const Vector&) = delete;
  Vector& operator=(const Vector&) = delete;
  ~Vector();
  bool Push(T value);     // [非并发] 摊还 O(1)（§6）；扩容失败 false，原内容不变（§5）
  bool Pop();             // [非并发] 空容器 false（§8）；移除尾元素
  bool Reserve(u64 n);    // [非并发] 精确容量预留（§8）；内容保留；失败 false 原缓冲不变
  void Clear() noexcept;  // [非并发] 析构全部元素，保留缓冲
  [[nodiscard]] u64 Size() const noexcept { return size_; }
  [[nodiscard]] bool Empty() const noexcept { return size_ == 0; }
  [[nodiscard]] T* Data() noexcept { return buf_; } // 当次调用语义（API-R01），扩容即失效
  [[nodiscard]] T& operator[](u64 index); // [非并发] 非法索引 DEBUG 断言；RELEASE 越界=未定义（§5）
  [[nodiscard]] DenseIterator<T> begin() noexcept { return {buf_, &mutations_}; }
  [[nodiscard]] DenseIterator<T> end() noexcept { return {buf_ != nullptr ? buf_ + size_ : nullptr, &mutations_}; }

private:
  bool Grow(u64 min_cap); // 扩容一轮（翻倍下限 min_cap）；失败 false 原缓冲不变

  MemTag tag_;
  T* buf_ = nullptr;
  u64 size_ = 0, cap_ = 0;
  u64 mutations_ = 0; // 扩容/清空计数（DEBUG 迭代失效守卫，§3）
};

// ---- §2 HashMap<K,V>（[非并发]；开放寻址族）------------------------------------
// 探测策略 CTR-1 未落定，实现占位 = 线性探测 + 墓碑（internal，不承诺布局）；
// K 须 std::hash 可哈希、可比等；V 可移动构造。Find 指针仅在下次 Insert/Remove/
// Rehash 前有效（§3，调用方不得缓存——失效拦截面说明见交付报告）。
template <typename K, typename V>
class HashMap {
public:
  explicit HashMap(MemTag tag, u64 initial_capacity) noexcept; // 容量构造期必填，向上取 2 的幂；失败降级 0 容量（Warn），首次 Insert 建表
  HashMap(const HashMap&) = delete;
  HashMap& operator=(const HashMap&) = delete;
  ~HashMap();
  bool Insert(K key, V value);         // [非并发] O(1) 摊还（§6）；已存在 false（不覆盖）；装载因子 3/4 触发内部 Rehash，扩容失败 false 原表不变（§5）
  [[nodiscard]] V* Find(const K& key); // [非并发] O(1)；未找到 nullptr（§2）
  bool Remove(const K& key);           // [非并发] O(1)；不存在 false
  bool Rehash(u64 capacity);           // [非并发] 先分配新表再迁移（§5：失败原表完好）；容量下限=现存量向上取幂
  void Clear() noexcept;               // [非并发] 析构全部元素，槽位归 Empty，保留缓冲
  [[nodiscard]] u64 Size() const noexcept { return occupied_; }

private:
  enum class SlotState : u8 { kEmpty = 0, kOccupied, kTombstone };
  struct Slot { K key; V value; SlotState state; };
  static constexpr u64 kNoSlot = ~u64{0};

  void* AllocTable(u64 next); // 分配+memset 新表（kEmpty=0），不动成员（两阶段迁移）
  u64 ProbeFind(const K& key, bool& found) const;
  u64 ProbeInsert(const K& key, bool& exists, u64& tombstone);

  MemTag tag_;
  void* raw_ = nullptr; // 表缓冲原始指针（MemFree 统一回收）
  Slot* slots_ = nullptr;
  u64 cap_ = 0; // 槽位数（2 的幂）
  u64 occupied_ = 0, tombstones_ = 0;
};

// ---- §2 String / StringView（[非并发]；SSO 策略 CTR-2 未落定，实现占位 B =
//      无 SSO 全堆，internal 不承诺布局）-----------------------------------------
class String {
public:
  explicit String(MemTag tag, u64 initial_capacity) noexcept; // Tag 构造期绑定；容量构造期必填（含 NUL 槽）；失败降级 0 容量（Warn）
  String(const String& other);  // 深拷贝值语义；分配失败降级空串（Warn）
  String& operator=(const String& other);
  String(String&& other) noexcept;
  String& operator=(String&& other) noexcept;
  ~String();
  bool Assign(StringView s); // [非并发] 覆盖赋值；扩容失败 false 原内容不变（§5）
  bool Append(StringView s); // [非并发] 尾部追加；扩容失败 false 原内容不变（§5）
  void Clear() noexcept;     // [非并发] 清空（保留缓冲，置 NUL）
  [[nodiscard]] const char* CStr() const noexcept { return buf_ != nullptr ? buf_ : ""; } // 始终 NUL 结尾；当次调用语义（API-R01）
  [[nodiscard]] StringView View() const noexcept { return StringView(buf_ != nullptr ? buf_ : "", static_cast<size_t>(size_)); }
  [[nodiscard]] u64 Size() const noexcept { return size_; } // 不含 NUL
  [[nodiscard]] bool Empty() const noexcept { return size_ == 0; }

private:
  bool ReserveFor(u64 total); // total 含 NUL 槽；失败 false 原缓冲不变（§5）

  MemTag tag_;
  char* buf_ = nullptr;
  u64 size_ = 0, cap_ = 0; // cap_ 含 NUL 槽
};

// ---- §2 SparseSet<T>（[非并发]；契约 v1-frozen）--------------------------------
// 布局（internal，§3）：sparse（键→密集位）+ dense（连续对象）+ reverse（密集位→
// 键，swap-remove 修正）。Add/Remove/Contains 全 O(1)（§6 ECS 热点）；T 兼作稀疏
// 键：须可转换 u64（键域 < 2^32-1）、可移动构造/赋值（swap-remove 口径）。
template <typename T>
class SparseSet {
  static_assert(std::is_convertible_v<T, u64>, "SparseSet<T>：T 须可转换为 u64 稀疏键（§3）");
  static_assert(std::is_move_constructible_v<T> && std::is_move_assignable_v<T>,
                "SparseSet<T>：T 须可移动构造/赋值（swap-remove，CTR-4 占位 A）");

public:
  explicit SparseSet(MemTag tag, u64 initial_dense_capacity) noexcept; // 容量构造期必填（dense 初始）；失败降级 0 容量（Warn）
  SparseSet(const SparseSet&) = delete;
  SparseSet& operator=(const SparseSet&) = delete;
  ~SparseSet();
  bool Add(T item);      // [非并发] O(1)；已含 false；扩容失败 false 原状态不变（§5）
  bool Remove(T item);   // [非并发] O(1) swap-remove（CTR-4 未落定，占位 A：破坏 dense 顺序）；不存在 false
  [[nodiscard]] bool Contains(T item) const; // [非并发] O(1)
  void Clear() noexcept; // [非并发] 析构全部 dense 元素，sparse 归空，保留缓冲
  [[nodiscard]] u64 Size() const noexcept { return dense_size_; }
  [[nodiscard]] DenseIterator<T> begin() noexcept { return {dense_, &mutations_}; } // 密集连续迭代（§2/§6）
  [[nodiscard]] DenseIterator<T> end() noexcept { return {dense_ != nullptr ? dense_ + dense_size_ : nullptr, &mutations_}; }

private:
  static constexpr u32 kSparseNull = 0xFFFFFFFFu; // 稀疏空标记（键域上限口径）
  bool GrowDense(u64 next);  // dense+reverse 同轮扩容；失败 false 原缓冲不变
  bool GrowSparse(u64 keys); // sparse 扩容（新键域全量 kSparseNull）；失败 false

  MemTag tag_;
  u32* sparse_ = nullptr; // 键→密集位，按需增长
  u64 sparse_cap_ = 0;
  T* dense_ = nullptr;    // 连续对象（ECS 复用与缓存友好迭代，§2/§6）
  u32* reverse_ = nullptr; // 密集位→键（swap-remove 修正，§3）
  u64 dense_cap_ = 0, dense_size_ = 0;
  u64 mutations_ = 0; // 扩容/结构变更计数（DEBUG 迭代失效守卫，§3）
};

// ---- §2 RingBuffer<T>（[非并发]；有界环形）-------------------------------------
// 满载默认拒绝（CTR-3 已放行落定 A）；覆盖为显式命名变体 PushOverwrite（与 chan
// CHN-3 同构统一）；容量构造期必填、策略调用方显式（UE TQueue 显式口径）。
// T 须可默认构造（PushOverwrite 未满返回 T{}）与可移动赋值。
template <typename T>
class RingBuffer {
public:
  RingBuffer(MemTag tag, u64 capacity) noexcept; // capacity ≥1（非法 DEBUG 断言）；分配失败降级 0 容量（Warn）
  RingBuffer(const RingBuffer&) = delete;
  RingBuffer& operator=(const RingBuffer&) = delete;
  ~RingBuffer();
  bool Push(T value);       // [非并发] O(1)；满载默认拒绝 false（CTR-3 落定 A，§2/§5）
  T PushOverwrite(T value); // [非并发] O(1) 显式覆盖：满载驱逐最旧并返回被驱逐元素（CTR-3 已放行）；未满返回 T{}
  bool Pop();               // [非并发] O(1)；空容器 false（§8）；弹出最旧（取值经 Peek，§2）
  [[nodiscard]] T* Peek() noexcept; // 当次调用语义（API-R01）：空 nullptr；下次 Push/Pop/PushOverwrite 失效
  void Clear() noexcept;    // [非并发] 析构全部元素，下标复位，保留缓冲
  [[nodiscard]] u64 Size() const noexcept { return count_; }
  [[nodiscard]] u64 Capacity() const noexcept { return capacity_; }

private:
  MemTag tag_;
  T* buf_ = nullptr; // 单块连续槽位（head 起环绕回卷，§8 用例）
  u64 capacity_ = 0, head_ = 0, count_ = 0;
};

// ==== 模板实现（头文件内联，memory.hpp 先例）====================================

template <typename T>
Vector<T>::Vector(MemTag tag, u64 initial_capacity) noexcept : tag_(tag) {
  if (initial_capacity == 0) return;
  void* raw = MemAlloc(initial_capacity * sizeof(T), ContainerAlign<T>(), tag_);
  if (raw == nullptr) {
    Log(LogLevel::Warn, "core.containers", "Vector 构造期容量预留失败 tag={} cap={:#x} code={:#x}（降级 0 容量）", static_cast<u8>(tag_), initial_capacity, kErrorCoreOutOfMemory);
    return; // API-R04：降级 0 容量，首次 Push 再扩容
  }
  buf_ = static_cast<T*>(raw);
  cap_ = initial_capacity;
}

template <typename T>
Vector<T>::~Vector() { Clear(); MemFree(buf_); }

template <typename T>
bool Vector<T>::Grow(u64 min_cap) {
  const u64 next = cap_ == 0 ? (min_cap > 16 ? min_cap : 16) : (cap_ * 2 > min_cap ? cap_ * 2 : min_cap);
  void* raw = MemAlloc(next * sizeof(T), ContainerAlign<T>(), tag_);
  if (raw == nullptr) { // §5：失败保持原缓冲与内容不变
    Log(LogLevel::Warn, "core.containers", "Vector 扩容失败 tag={} cap={:#x} code={:#x}（原内容保持不变）", static_cast<u8>(tag_), min_cap, kErrorCoreOutOfMemory);
    return false;
  }
  T* fresh = static_cast<T*>(raw);
  if constexpr (std::is_trivially_copyable_v<T>) {
    if (size_ != 0) std::memcpy(fresh, buf_, static_cast<size_t>(size_) * sizeof(T));
  } else { // §4 扩容路径：移动构造迁移 + 析构旧
    for (u64 i = 0; i < size_; ++i) {
      std::construct_at(fresh + i, std::move(buf_[i])); std::destroy_at(buf_ + i);
    }
  }
  MemFree(buf_); buf_ = fresh; cap_ = next;
  ++mutations_; // §3：扩容后旧指针/迭代器全部失效
  return true;
}

template <typename T>
bool Vector<T>::Push(T value) {
  if (size_ == cap_ && !Grow(size_ + 1)) return false; // §5：失败态
  std::construct_at(buf_ + size_, std::move(value)); ++size_;
  return true;
}

template <typename T>
bool Vector<T>::Pop() {
  if (size_ == 0) return false; // 空容器（§8）
  std::destroy_at(buf_ + size_ - 1); --size_;
  return true;
}

template <typename T>
bool Vector<T>::Reserve(u64 n) { return n <= cap_ ? true : Grow(n); }

template <typename T>
void Vector<T>::Clear() noexcept {
  for (u64 i = 0; i < size_; ++i) std::destroy_at(buf_ + i);
  size_ = 0; ++mutations_; // 迭代器失效
}

template <typename T>
T& Vector<T>::operator[](u64 index) {
  KASSERT(index < size_, "Vector 非法索引 {}（size={}，RELEASE 越界=未定义，§5）", index, size_);
  return buf_[index];
}

template <typename K, typename V>
HashMap<K, V>::HashMap(MemTag tag, u64 initial_capacity) noexcept : tag_(tag) {
  if (initial_capacity == 0) return; // 合法降级起点：首次 Insert 建表（Rehash 下限 16）
  u64 cap = 16; // 契约：容量构造期必填，向上取 2 的幂（下限 16，mask 全槽位可达）
  while (cap < initial_capacity) cap <<= 1;
  void* fresh = AllocTable(cap); // 失败已 Warn，降级 0 容量
  if (fresh != nullptr) { raw_ = fresh; slots_ = static_cast<Slot*>(fresh); cap_ = cap; }
}

template <typename K, typename V>
HashMap<K, V>::~HashMap() { Clear(); MemFree(raw_); }

template <typename K, typename V>
void* HashMap<K, V>::AllocTable(u64 next) {
  void* raw = MemAlloc(next * sizeof(Slot), ContainerAlign<Slot>(), tag_);
  if (raw == nullptr) { // §5：失败原表不变
    Log(LogLevel::Warn, "core.containers", "HashMap 建表/扩容失败 tag={} slots={:#x} code={:#x}（原表保持不变）", static_cast<u8>(tag_), next, kErrorCoreOutOfMemory);
    return nullptr;
  }
  std::memset(raw, 0, static_cast<size_t>(next) * sizeof(Slot)); // kEmpty=0
  return raw;
}

template <typename K, typename V>
u64 HashMap<K, V>::ProbeFind(const K& key, bool& found) const {
  found = false;
  if (cap_ == 0) return 0;
  const u64 mask = cap_ - 1;
  u64 idx = static_cast<u64>(std::hash<K>{}(key)) & mask;
  for (u64 probes = 0; probes < cap_; ++probes) { // 线性探测（CTR-1 占位，internal）
    const Slot& s = slots_[idx];
    if (s.state == SlotState::kEmpty) break;
    if (s.state == SlotState::kOccupied && s.key == key) { found = true; break; }
    idx = (idx + 1) & mask;
  }
  return idx;
}

template <typename K, typename V>
u64 HashMap<K, V>::ProbeInsert(const K& key, bool& exists, u64& tombstone) {
  exists = false;
  tombstone = kNoSlot;
  const u64 mask = cap_ - 1;
  u64 idx = static_cast<u64>(std::hash<K>{}(key)) & mask;
  for (;;) { // 装载因子不变量（occ+tombs < 3/4 cap）保证 kEmpty 必可达
    Slot& s = slots_[idx];
    if (s.state == SlotState::kEmpty) break;
    if (s.state == SlotState::kTombstone) { if (tombstone == kNoSlot) tombstone = idx; }
    else if (s.key == key) { exists = true; break; }
    idx = (idx + 1) & mask;
  }
  return idx;
}

template <typename K, typename V>
bool HashMap<K, V>::Rehash(u64 capacity) {
  u64 next = 16;
  while (next < capacity || next < occupied_ + 1) next <<= 1; // 向上取 2 的幂（下限=现存量）
  void* old_raw = raw_; // §5 两阶段：先分配新表，迁移期间旧表完好
  Slot* old_slots = slots_;
  const u64 old_cap = cap_;
  void* fresh = AllocTable(next);
  if (fresh == nullptr) return false;
  raw_ = fresh; // §5 两阶段：迁移期间旧表由 old_raw 持有；新表落 raw_ 防重复释放
  slots_ = static_cast<Slot*>(fresh); cap_ = next;
  for (u64 i = 0; i < old_cap; ++i) {
    Slot& s = old_slots[i];
    if (s.state != SlotState::kOccupied) continue;
    u64 idx = static_cast<u64>(std::hash<K>{}(s.key)) & (cap_ - 1);
    while (slots_[idx].state != SlotState::kEmpty) idx = (idx + 1) & (cap_ - 1);
    Slot& d = slots_[idx];
    std::construct_at(&d.key, std::move(s.key)); std::construct_at(&d.value, std::move(s.value));
    d.state = SlotState::kOccupied;
    std::destroy_at(&s.key); std::destroy_at(&s.value);
  }
  MemFree(old_raw);
  tombstones_ = 0; // 新表无墓碑
  return true;
}

template <typename K, typename V>
bool HashMap<K, V>::Insert(K key, V value) {
  if (cap_ == 0 && !Rehash(16)) return false; // 构造期预留失败的首次建表路径
  if ((occupied_ + tombstones_ + 1) * 4 > cap_ * 3 && !Rehash(cap_ * 2)) {
    return false; // 装载因子 3/4 触发 Rehash（§8）；扩容失败原表不变（§5）
  }
  bool exists = false;
  u64 tombstone = kNoSlot;
  const u64 idx = ProbeInsert(key, exists, tombstone);
  if (exists) return false; // 已存在，不覆盖（§2）
  Slot& s = slots_[tombstone != kNoSlot ? tombstone : idx];
  if (s.state == SlotState::kTombstone) --tombstones_;
  std::construct_at(&s.key, std::move(key)); std::construct_at(&s.value, std::move(value));
  s.state = SlotState::kOccupied; ++occupied_;
  return true;
}

template <typename K, typename V>
V* HashMap<K, V>::Find(const K& key) {
  bool found = false;
  const u64 idx = ProbeFind(key, found);
  return found ? &slots_[idx].value : nullptr; // §2：未找到 nullptr
}

template <typename K, typename V>
bool HashMap<K, V>::Remove(const K& key) {
  bool found = false;
  const u64 idx = ProbeFind(key, found);
  if (!found) return false;
  Slot& s = slots_[idx];
  std::destroy_at(&s.key); std::destroy_at(&s.value);
  s.state = SlotState::kTombstone; // 墓碑法：不断链后续探测簇
  --occupied_; ++tombstones_;
  return true;
}

template <typename K, typename V>
void HashMap<K, V>::Clear() noexcept {
  for (u64 i = 0; i < cap_; ++i) {
    Slot& s = slots_[i];
    if (s.state == SlotState::kOccupied) { std::destroy_at(&s.key); std::destroy_at(&s.value); }
    s.state = SlotState::kEmpty;
  }
  occupied_ = 0; tombstones_ = 0;
}

template <typename T>
SparseSet<T>::SparseSet(MemTag tag, u64 initial_dense_capacity) noexcept : tag_(tag) {
  if (initial_dense_capacity != 0) GrowDense(initial_dense_capacity); // 失败已 Warn，降级 0 容量（懒扩容兜底）
}

template <typename T>
SparseSet<T>::~SparseSet() { Clear(); MemFree(dense_); MemFree(reverse_); MemFree(sparse_); }

template <typename T>
bool SparseSet<T>::GrowDense(u64 next) {
  void* rd = MemAlloc(next * sizeof(T), ContainerAlign<T>(), tag_);
  if (rd == nullptr) {
    Log(LogLevel::Warn, "core.containers", "SparseSet dense 扩容失败 tag={} cap={:#x} code={:#x}（原状态不变）", static_cast<u8>(tag_), next, kErrorCoreOutOfMemory);
    return false;
  }
  void* rr = MemAlloc(next * sizeof(u32), ContainerAlign<u32>(), tag_);
  if (rr == nullptr) { // §5：dense 新块一并放弃，原缓冲不变
    MemFree(rd);
    Log(LogLevel::Warn, "core.containers", "SparseSet reverse 扩容失败 tag={} cap={:#x} code={:#x}（原状态不变）", static_cast<u8>(tag_), next, kErrorCoreOutOfMemory);
    return false;
  }
  T* nd = static_cast<T*>(rd);
  u32* nr = static_cast<u32*>(rr);
  if constexpr (std::is_trivially_copyable_v<T>) {
    if (dense_size_ != 0) std::memcpy(nd, dense_, static_cast<size_t>(dense_size_) * sizeof(T));
  } else { // §4 迁移路径：移动构造 + 析构旧
    for (u64 i = 0; i < dense_size_; ++i) {
      std::construct_at(nd + i, std::move(dense_[i])); std::destroy_at(dense_ + i);
    }
  }
  if (dense_size_ != 0) std::memcpy(nr, reverse_, static_cast<size_t>(dense_size_) * sizeof(u32));
  MemFree(dense_); MemFree(reverse_);
  dense_ = nd; reverse_ = nr; dense_cap_ = next;
  ++mutations_; // 扩容后迭代器失效（§3）
  return true;
}

template <typename T>
bool SparseSet<T>::GrowSparse(u64 keys) {
  void* rs = MemAlloc(keys * sizeof(u32), ContainerAlign<u32>(), tag_);
  if (rs == nullptr) {
    Log(LogLevel::Warn, "core.containers", "SparseSet sparse 扩容失败 tag={} keys={:#x} code={:#x}（原状态不变）", static_cast<u8>(tag_), keys, kErrorCoreOutOfMemory);
    return false;
  }
  u32* ns = static_cast<u32*>(rs);
  std::memset(ns, 0xFF, static_cast<size_t>(keys) * sizeof(u32)); // 全量 kSparseNull
  if (sparse_cap_ != 0) std::memcpy(ns, sparse_, static_cast<size_t>(sparse_cap_) * sizeof(u32));
  MemFree(sparse_); sparse_ = ns; sparse_cap_ = keys;
  return true;
}

template <typename T>
bool SparseSet<T>::Add(T item) {
  const u64 key = static_cast<u64>(item);
  KASSERT(key < static_cast<u64>(kSparseNull), "SparseSet 键域越界（≥2^32-1，§3 布局上限）");
  if (key >= static_cast<u64>(kSparseNull)) return false; // Off 档防御路径
  if (key >= sparse_cap_ && !GrowSparse(key + 1)) return false;
  if (sparse_[key] != kSparseNull) return false; // 已含
  if (dense_size_ == dense_cap_ && !GrowDense(dense_cap_ == 0 ? 16 : dense_cap_ * 2)) return false; // §5：失败态
  sparse_[key] = static_cast<u32>(dense_size_);
  std::construct_at(dense_ + dense_size_, item);
  reverse_[dense_size_] = static_cast<u32>(key); ++dense_size_;
  return true;
}

template <typename T>
bool SparseSet<T>::Remove(T item) {
  const u64 key = static_cast<u64>(item);
  if (key >= sparse_cap_ || sparse_[key] == kSparseNull) return false;
  const u32 pos = sparse_[key];
  const u32 last = static_cast<u32>(dense_size_ - 1);
  sparse_[key] = kSparseNull;
  if (pos != last) { // swap-remove：尾元素补位 + 双向索引修正（§3）
    const u32 last_key = reverse_[last];
    dense_[pos] = std::move(dense_[last]);
    reverse_[pos] = last_key;
    sparse_[last_key] = pos;
  }
  std::destroy_at(dense_ + last); --dense_size_;
  ++mutations_; // 结构变更：迭代器失效（§3）
  return true;
}

template <typename T>
bool SparseSet<T>::Contains(T item) const {
  const u64 key = static_cast<u64>(item);
  return key < sparse_cap_ && sparse_[key] != kSparseNull;
}

template <typename T>
void SparseSet<T>::Clear() noexcept {
  for (u64 i = 0; i < dense_size_; ++i) std::destroy_at(dense_ + i);
  dense_size_ = 0;
  if (sparse_cap_ != 0) std::memset(sparse_, 0xFF, static_cast<size_t>(sparse_cap_) * sizeof(u32));
  ++mutations_;
}

template <typename T>
RingBuffer<T>::RingBuffer(MemTag tag, u64 capacity) noexcept : tag_(tag) {
  KASSERT(capacity >= 1, "RingBuffer 容量构造期必填且 ≥1（CTR-3/CHN-3 显式口径）");
  if (capacity == 0) return; // Off 档防御路径
  void* raw = MemAlloc(capacity * sizeof(T), ContainerAlign<T>(), tag_);
  if (raw == nullptr) {
    Log(LogLevel::Warn, "core.containers", "RingBuffer 构造期分配失败 tag={} cap={:#x} code={:#x}（降级 0 容量）", static_cast<u8>(tag_), capacity, kErrorCoreOutOfMemory);
    return;
  }
  buf_ = static_cast<T*>(raw); capacity_ = capacity;
}

template <typename T>
RingBuffer<T>::~RingBuffer() { Clear(); MemFree(buf_); }

template <typename T>
bool RingBuffer<T>::Push(T value) {
  if (count_ == capacity_) return false; // 满载默认拒绝（CTR-3 落定 A）
  std::construct_at(buf_ + ((head_ + count_) % capacity_), std::move(value)); ++count_;
  return true;
}

template <typename T>
T RingBuffer<T>::PushOverwrite(T value) {
  T evicted{}; // 未满时无驱逐语义，返回 T{}
  if (capacity_ == 0) return evicted; // 构造期分配失败降级：入队路径恒失败态
  if (count_ == capacity_) { // 满载：驱逐最旧（CTR-3 显式覆盖变体）
    evicted = std::move(buf_[head_]);
    std::destroy_at(buf_ + head_); head_ = (head_ + 1) % capacity_; --count_;
  }
  (void)Push(std::move(value)); // 刚腾出槽位，必成功
  return evicted;
}

template <typename T>
bool RingBuffer<T>::Pop() {
  if (count_ == 0) return false; // 空容器（§8）
  std::destroy_at(buf_ + head_); head_ = (head_ + 1) % capacity_; --count_; // 环绕回卷
  return true;
}

template <typename T>
T* RingBuffer<T>::Peek() noexcept { return count_ == 0 ? nullptr : buf_ + head_; }

template <typename T>
void RingBuffer<T>::Clear() noexcept {
  for (u64 i = 0; i < count_; ++i) std::destroy_at(buf_ + ((head_ + i) % capacity_));
  count_ = 0; head_ = 0;
}

} // namespace engine::core
