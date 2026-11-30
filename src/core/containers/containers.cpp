// =============================================================================
// Core/containers 叶子实现：String（非模板部分；六容器模板实现内联于
// include/core/containers.hpp——memory.hpp 先例口径）。
// 详设路径：docs/core/containers_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API / §5 失败表（扩容失败原内容不变、不抛异常 API-R04）；
//           rules/engine_rules.yaml（MEM-R01 allocator 绑定 / API-R04 错误不静默）
// SSO 策略：CTR-2 未落定，实现占位 B = 无 SSO 全堆（internal，接口面不变）。
// 线程约束：全部接口 [非并发]（详设 §2）。
// =============================================================================

#include "core/containers.hpp"

#include <cstring>

namespace engine::core {

String::String(MemTag tag, u64 initial_capacity) noexcept : tag_(tag) {
  if (initial_capacity == 0) return; // 合法降级起点：首次 Assign/Append 再扩容
  void* raw = MemAlloc(initial_capacity, ContainerAlign<char>(), tag_);
  if (raw == nullptr) { // §5/API-R04：失败降级 0 容量，不抛异常
    Log(LogLevel::Warn, "core.containers", "String 构造期分配失败 tag={} cap={:#x} code={:#x}（降级 0 容量）", static_cast<u8>(tag_), initial_capacity, kErrorCoreOutOfMemory);
    return;
  }
  buf_ = static_cast<char*>(raw); cap_ = initial_capacity;
  buf_[0] = '\0'; // CStr/View 空态可用性（始终 NUL 结尾契约）
}

String::~String() { MemFree(buf_); }

String::String(const String& other) : tag_(other.tag_) {
  (void)Assign(other.View()); // 分配失败降级空串（Assign 内部已 Warn）
}

String& String::operator=(const String& other) {
  if (this == &other) return *this;
  tag_ = other.tag_;
  (void)Assign(other.View()); // 失败保持原内容不变（§5）
  return *this;
}

String::String(String&& other) noexcept : tag_(other.tag_), buf_(other.buf_), size_(other.size_), cap_(other.cap_) {
  other.buf_ = nullptr; other.size_ = 0; other.cap_ = 0;
}

String& String::operator=(String&& other) noexcept {
  if (this == &other) return *this;
  MemFree(buf_);
  tag_ = other.tag_;
  buf_ = other.buf_; size_ = other.size_; cap_ = other.cap_;
  other.buf_ = nullptr; other.size_ = 0; other.cap_ = 0;
  return *this;
}

bool String::ReserveFor(u64 total) {
  if (total <= cap_) return true;
  const u64 next = cap_ * 2 > total ? cap_ * 2 : total; // 翻倍下限 total
  void* raw = MemAlloc(next, ContainerAlign<char>(), tag_);
  if (raw == nullptr) { // §5：失败保持原缓冲与内容不变
    Log(LogLevel::Warn, "core.containers", "String 扩容失败 tag={} need={:#x} code={:#x}（原内容保持不变）", static_cast<u8>(tag_), total, kErrorCoreOutOfMemory);
    return false;
  }
  char* fresh = static_cast<char*>(raw);
  if (size_ != 0) std::memcpy(fresh, buf_, static_cast<size_t>(size_));
  fresh[size_] = '\0';
  MemFree(buf_); buf_ = fresh; cap_ = next;
  return true;
}

bool String::Assign(StringView s) {
  const u64 len = static_cast<u64>(s.size());
  if (!ReserveFor(len + 1)) return false; // §5：原内容不变
  if (len != 0) std::memcpy(buf_, s.data(), static_cast<size_t>(len));
  size_ = len; buf_[size_] = '\0';
  return true;
}

bool String::Append(StringView s) {
  const u64 len = static_cast<u64>(s.size());
  if (!ReserveFor(size_ + len + 1)) return false; // §5：原内容不变
  if (len != 0) std::memcpy(buf_ + size_, s.data(), static_cast<size_t>(len));
  size_ += len; buf_[size_] = '\0';
  return true;
}

void String::Clear() noexcept {
  size_ = 0;
  if (buf_ != nullptr) buf_[0] = '\0';
}

} // namespace engine::core
