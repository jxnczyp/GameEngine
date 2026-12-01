// =============================================================================
// Core/binser 叶子实现：L1-9 二进制序列化基元（非模板方法）
// 详设路径：docs/core/binser_detailed_design.md（v1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API / §3 数据模型与所有权 / §4 时序 / §5 失败表
// 模板方法（WriteScalar/WritePodBlock/ReadScalar/ReadPodBlock）内联于头文件。
// =============================================================================

#include "core/binser.hpp"

namespace engine::core {

namespace {
// 交接块对齐口径：memory 叶 MemAlloc 契约（2 的幂且 16..65536），取下限 16
//（containers 叶 ContainerAlign 同口径）。
constexpr u64 kBufferAlign = 16;
} // namespace

// ---- BinaryWriter（[Any]）----------------------------------------------------

BinaryWriter::BinaryWriter(MemTag tag, u64 initial_capacity) noexcept
    : tag_(tag), buf_(tag, initial_capacity) {
  // Vector 构造期预留失败降级 0 容量（containers 叶契约，Warn 已记），
  // 首次写入按需倍增扩容兜底（BS-4 口径 A）。
}

// [Any] 追加 bytes 字节；扩容失败透传失败态（§5：已写内容完好，不抛异常 API-R04）。
bool BinaryWriter::WriteBytes(const void* src, u64 bytes) {
  if (bytes == 0) {
    return true;
  }
  const u64 old = buf_.Size();
  if (!buf_.Reserve(old + bytes)) {
    return false; // §5：扩容失败透传，原内容不变
  }
  const u8* p = static_cast<const u8*>(src);
  for (u64 i = 0; i < bytes; ++i) {
    (void)buf_.Push(p[i]); // Reserve 已保证容量，Push 必成功（逐字节承载见交付报告注记）
  }
  return true;
}

// [Any] 版本头（§7 布局次序：schemaId 先、version 后）。
bool BinaryWriter::WriteVersionedHeader(u16 schemaId, u16 version) {
#ifndef NDEBUG
  KASSERT(detail::IsRegisteredSchemaId(schemaId),
          "schemaId {:#x} 未登记（登记权威=父详设 §7；DEBUG 断言提示，RELEASE 不校验，BS-5 口径 A）",
          schemaId);
#endif
  if (!WriteScalar<u16>(schemaId)) {
    return false;
  }
  return WriteScalar<u16>(version);
}

// [Any] 所有权移交调用方（§3：经 allocator 新块拷出 + 缓冲复位）。
BinaryBuffer BinaryWriter::TakeBuffer() {
  const u64 bytes = buf_.Size();
  if (bytes == 0) {
    buf_.Clear(); // 幂等复位（缓冲保留复用）
    return BinaryBuffer{};
  }
  void* raw = MemAlloc(bytes, kBufferAlign, tag_);
  if (raw == nullptr) {
    Log(LogLevel::Warn, "core.binser",
        "TakeBuffer 交接分配失败 bytes={:#x} tag={} code={:#x}（缓冲内容保留，可重试）",
        bytes, static_cast<u8>(tag_), kErrorCoreOutOfMemory);
    return BinaryBuffer{}; // 事务性：失败不复位、不丢内容（§5）
  }
  std::memcpy(raw, buf_.Data(), bytes);
  buf_.Clear(); // §3：TakeBuffer 后 Writer 缓冲复位（保留缓冲倍增复用）
  return BinaryBuffer{static_cast<u8*>(raw), bytes};
}

// ---- BinaryReader（[Any]）----------------------------------------------------

BinaryReader::BinaryReader(std::span<const u8> bytes) noexcept
    : data_(bytes.data()), size_(static_cast<u64>(bytes.size())), owns_(false) {}

BinaryReader::BinaryReader(BinaryBuffer owned) noexcept
    : data_(owned.data), size_(owned.size), owns_(true), owned_(owned.data) {
  owned.data = nullptr; // 所有权移入 Reader（析构统一经 allocator 释放）
  owned.size = 0;
}

BinaryReader::BinaryReader(BinaryReader&& other) noexcept
    : data_(other.data_), size_(other.size_), cursor_(other.cursor_), owns_(other.owns_),
      owned_(other.owned_) {
  other.data_ = nullptr;
  other.size_ = 0;
  other.cursor_ = 0;
  other.owns_ = false;
  other.owned_ = nullptr;
}

BinaryReader& BinaryReader::operator=(BinaryReader&& other) noexcept {
  if (this != &other) {
    if (owns_) {
      MemFree(owned_); // 先释放自身 owned 资源（MemFree(nullptr) = no-op）
    }
    data_ = other.data_;
    size_ = other.size_;
    cursor_ = other.cursor_;
    owns_ = other.owns_;
    owned_ = other.owned_;
    other.data_ = nullptr;
    other.size_ = 0;
    other.cursor_ = 0;
    other.owns_ = false;
    other.owned_ = nullptr;
  }
  return *this;
}

BinaryReader::~BinaryReader() {
  if (owns_) {
    MemFree(owned_); // owned 模式经 allocator 释放（Tag 守恒）；span 模式无所有权
  }
}

// [Any] 版本头读取（§4 读路径入口；成功游标前进，失败游标不动）。
Result<VersionedHeader> BinaryReader::ReadVersionedHeader() {
  if (Remaining() < sizeof(VersionedHeader)) {
    return MakeErr<VersionedHeader>(kErrorCoreInvalidParam,
                                    "binser 版本头读越界（游标不动，详设 §5 事务性）");
  }
  VersionedHeader header{};
  header.schemaId = detail::LoadLE<u16>(data_ + cursor_);
  header.version = detail::LoadLE<u16>(data_ + cursor_ + 2);
  cursor_ += sizeof(VersionedHeader);
  return MakeOk(header); // schemaId/version 比对归调用方（§4；本叶不做版本转换）
}

} // namespace engine::core
