// =============================================================================
// Core/binser 叶子：L1-9 二进制序列化基元（BinaryWriter / BinaryReader /
//                    版本头设施 {u16 schemaId, u16 version}）
// 详设路径：docs/core/binser_detailed_design.md（v1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API 契约 / §3 数据模型与所有权 / §5 失败表 /
//           §7 序列化规则（little-endian 固定 / 字段只增 / schemaId 登记表）；
//           rules/engine_rules.yaml（THR-R01 线程标注 / MEM-R01 allocator 绑定 /
//           MEM-R08 非 trivially-copyable 拒绝编译 / API-R04 不抛异常 / DEP-R01）
// 上游依赖：base_types（Result/ErrorCode/Log/KASSERT/MemTag）、memory
//           （MemAlloc/MemFree）、containers（Vector<u8> 缓冲复用）——均经
//           各叶冻结详设公开头文件契约（include/core/*.hpp），仅此 + C++ 标准库。
// 边界裁剪：不定义任何业务格式 schema（格式归 Asset/Scene/Renderer，本叶仅承载
//           版本头设施与 little-endian 基元）；不实现迁移器；不做文本格式；
//           禁止写出非 little-endian 标量（§7）。
// 线程约束：Writer/Reader 单实例 [非并发]（[Any]：各线程可独立持有各自实例，
//           跨线程共享须外部同步）；无全局状态（§2）。
// 权衡注记：BS-1 取口径 A（复用 Core 通用段 0x0001_0002 InvalidParam，不新增
//           专用码）；BS-4 取口径 A（Vector 倍增扩容）；BS-5 取口径 A（仅 DEBUG
//           断言 schemaId 登记）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/containers.hpp"
#include "core/memory.hpp"

#include <bit>
#include <cstring>
#include <span>
#include <type_traits>

namespace engine::core {

// ---- §7 schemaId 登记表快照（登记权威 = 父详设 §7 + guardian 闸门；本叶为登记表
//      宿主承载面。0x0001 = 本叶自测块保留；新增条目须先登记父详设 §7 再同步此处，
//      流程约束非运行时校验——DEBUG 断言仅提示，见 WriteVersionedHeader）--------
inline constexpr u16 kSchemaIdCoreSelfTest = 0x0001;
inline constexpr u16 kSchemaIdAsset = 0x0002;
inline constexpr u16 kSchemaIdScene = 0x0003;
inline constexpr u16 kSchemaIdRenderer = 0x0004; // 待 ARB-D11

// ---- 错误码（BS-1 口径 A：复用 Core 通用段，父详设 §2.2 已登记 0x0001_0002
//      InvalidParam；不新增专用码——B 路线须走错误码登记流程，本叶不私设）--------
// 常量定义宿主与 containers 叶 kErrorCoreOutOfMemory 先例同口径（分段登记表唯一
// 宿主 = base_types 叶；DEF-3 类偏差已在 containers 测试登记，此处沿用同一先例）。
inline constexpr ErrorCode kErrorCoreInvalidParam = 0x0001'0002;

// ---- §2/§3 BinaryBuffer（TakeBuffer 所有权移交载体，值类型 RAII）--------------
// 详设原命名 OwnedBuffer；因 platform 叶（DAG 无依赖关系）已以同名登记
// 「可拷贝值语义 + tag」的 OwnedBuffer（ReadFileBlocking 等载体），同命名空间
// 同名类型编译冲突，本叶机械改名 BinaryBuffer（语义/布局不变，CLD-DEF-1
// 偏差登记待 guardian 工单）。
// 所有权归调用方，析构经 allocator 释放（Tag 守恒，联测 memory 叶）；所有权唯一：
// 禁拷贝防双重释放，移动即移交。
struct BinaryBuffer {
  u8* data = nullptr;
  u64 size = 0;

  BinaryBuffer() noexcept = default;
  BinaryBuffer(u8* ptr, u64 bytes) noexcept : data(ptr), size(bytes) {}
  BinaryBuffer(const BinaryBuffer&) = delete;
  BinaryBuffer& operator=(const BinaryBuffer&) = delete;
  BinaryBuffer(BinaryBuffer&& other) noexcept : data(other.data), size(other.size) {
    other.data = nullptr;
    other.size = 0;
  }
  BinaryBuffer& operator=(BinaryBuffer&& other) noexcept {
    if (this != &other) {
      MemFree(data); // MemFree(nullptr) = no-op（memory 叶契约）
      data = other.data;
      size = other.size;
      other.data = nullptr;
      other.size = 0;
    }
    return *this;
  }
  ~BinaryBuffer() { MemFree(data); }

  [[nodiscard]] bool IsEmpty() const noexcept { return data == nullptr || size == 0; }
};

// ---- §7 版本头（值类型，§3 指针/引用约束）------------------------------------
struct VersionedHeader {
  u16 schemaId = 0;
  u16 version = 0;
};

// 契约锚点（v1-frozen 布局）。
static_assert(sizeof(bool) == 1, "bool 位宽固定 1 字节契约（§8 边界用例）");
static_assert(sizeof(VersionedHeader) == 4, "版本头布局 {u16 schemaId, u16 version} = 4 字节（§7）");

// ---- internal（非对外契约）：little-endian 字节序承载 ------------------------
// 端序无关实现：LSB 先行逐字节写读，大端/小端平台输出比特一致（§6/§8 契约用例）；
// 浮点经 std::bit_cast 定型到同宽无符号整型（IEEE-754 位型直写，无格式转换）。
namespace detail {

template <typename T>
using LeUIntT = std::conditional_t<sizeof(T) == 1, u8,
                   std::conditional_t<sizeof(T) == 2, u16,
                   std::conditional_t<sizeof(T) == 4, u32, u64>>>;

template <typename T>
inline void StoreLE(u8* dst, T value) noexcept {
  const LeUIntT<T> u = std::bit_cast<LeUIntT<T>>(value);
  for (u64 i = 0; i < sizeof(T); ++i) {
    dst[i] = static_cast<u8>(u >> (8 * i)); // LSB 先行 = little-endian（§7）
  }
}

template <typename T>
inline T LoadLE(const u8* src) noexcept {
  LeUIntT<T> u = 0;
  for (u64 i = 0; i < sizeof(T); ++i) {
    u |= static_cast<LeUIntT<T>>(src[i]) << (8 * i);
  }
  return std::bit_cast<T>(u);
}

// §2 标量域：u8..u64 / i8..i64（含 bool，C++ 中 bool 为整型）/ f32 / f64。
template <typename T>
inline constexpr bool kIsScalarV =
    (std::is_integral_v<T> || std::is_floating_point_v<T>) && sizeof(T) <= 8;

// §7 登记表快照镜像（登记权威 = 上述 kSchemaId* 常量；仅 DEBUG 断言消费）。
inline constexpr u16 kRegisteredSchemaIds[] = {
    kSchemaIdCoreSelfTest, kSchemaIdAsset, kSchemaIdScene, kSchemaIdRenderer};

inline bool IsRegisteredSchemaId(u16 schema_id) noexcept {
  for (const u16 registered : kRegisteredSchemaIds) {
    if (registered == schema_id) {
      return true;
    }
  }
  return false;
}

} // namespace detail

// ---- §2 BinaryWriter（[Any]；绑定引擎 allocator，MEM-R01）--------------------
// 单实例非并发：跨线程共享须外部同步（§2 线程约束）；构造即用（§4 无全局初始化）。
class BinaryWriter {
public:
  // [Any] Tag 构造期绑定（Tag 记账口径，MEM-R01）；initial_capacity 可为 0
  //（首次写入按 Vector 倍增扩容，BS-4 口径 A）。
  explicit BinaryWriter(MemTag tag = MemTag::Serialization, u64 initial_capacity = 0) noexcept;
  BinaryWriter(const BinaryWriter&) = delete;
  BinaryWriter& operator=(const BinaryWriter&) = delete;
  ~BinaryWriter() = default; // 缓冲经 containers::Vector（MemAlloc/MemFree）释放，Tag 守恒

  // [Any] little-endian 固定写出标量（MEM-R08 契约）；bool = 1 字节契约；
  // 扩容失败返回 false（失败态透传，已写内容完好，§5；不抛异常 API-R04）。
  template <typename T>
  bool WriteScalar(T value);

  // [Any] POD 块写出；T 须 trivially-copyable（否则拒绝编译，MEM-R08）。
  template <typename T>
  bool WritePodBlock(std::span<const T> block);

  // [Any] 版本头 {u16 schemaId, u16 version}（§7）；DEBUG 校验 schemaId 已登记
  //（BS-5 口径 A：断言提示登记表缺失；RELEASE 不校验，登记表为流程约束）。
  bool WriteVersionedHeader(u16 schemaId, u16 version);

  // [Any] 所有权移交调用方（经 allocator 新块拷出 + Writer 缓冲复位复用，§3）；
  // 交接分配失败返回空 BinaryBuffer 且缓冲内容保留（事务性，可重试）。
  [[nodiscard]] BinaryBuffer TakeBuffer();

private:
  bool WriteBytes(const void* src, u64 bytes); // 追加字节；扩容失败透传（§5）

  MemTag tag_;       // Tag 记账口径（TakeBuffer 交接块同 Tag，§8 守恒联测）
  Vector<u8> buf_;   // §3：allocator 绑定，倍增复用
};

// ---- §2 BinaryReader（[Any]；span 零拷贝绑定 或 owned buffer 双模式）---------
// 单实例非并发（§2）；span 模式不持所有权——视图生命周期 ≤ 底层 buffer（§3），
// 悬挂检测无运行时手段，以「无指针逃逸 + 拷贝出语义」承载（见交付报告注记）。
class BinaryReader {
public:
  // [Any] 空缓冲构造（§8 边界用例：Remaining()=0，读路径失败态）。
  BinaryReader() noexcept = default;

  // [Any] span 零拷贝绑定（不持所有权，§3）。
  explicit BinaryReader(std::span<const u8> bytes) noexcept;

  // [Any] owned buffer 模式：接管所有权（析构经 allocator 释放，Tag 守恒）。
  explicit BinaryReader(BinaryBuffer owned) noexcept;

  BinaryReader(const BinaryReader&) = delete;
  BinaryReader& operator=(const BinaryReader&) = delete;
  BinaryReader(BinaryReader&& other) noexcept;
  BinaryReader& operator=(BinaryReader&& other) noexcept;
  ~BinaryReader();

  // [Any] 读取标量（little-endian 固定，MEM-R08 契约）；越界返回失败态且游标
  // 不动（事务性 §5：失败不留半读态）；bool = 1 字节契约。
  template <typename T>
  [[nodiscard]] Result<T> ReadScalar();

  // [Any] POD 块读出到调用方 span（无内部指针逃逸，§3）；T 须 trivially-copyable
  //（MEM-R08）；越界返回失败码且游标不动（事务性 §5）。
  template <typename T>
  [[nodiscard]] ErrorCode ReadPodBlock(std::span<T> out);

  // [Any] 读取版本头 {schemaId, version}（§7）；成功游标前进，失败游标不动；
  // schemaId/version 与登记表/期望值的比对归调用方（§4 读路径，本叶不做版本
  // 转换，§5 迁移器决策归归属模块）。
  [[nodiscard]] Result<VersionedHeader> ReadVersionedHeader();

  // [Any] 剩余未读字节数。
  [[nodiscard]] u64 Remaining() const noexcept { return size_ - cursor_; }

private:
  const u8* data_ = nullptr;
  u64 size_ = 0;
  u64 cursor_ = 0; // 游标 internal（§3）
  bool owns_ = false; // owned 模式持 allocator 所有权
  u8* owned_ = nullptr; // owned 模式可变块指针（MemFree 契约收 void*；CLD-DEF-2）
};

// ---- 模板实现（头文件内联，memory/containers 叶先例）=========================

template <typename T>
bool BinaryWriter::WriteScalar(T value) {
  static_assert(detail::kIsScalarV<T>,
                "WriteScalar 仅接受 ≤8 字节标量（u8..u64/i8..i64/f32/f64/bool，详设 §2）");
  u8 tmp[sizeof(T)];
  detail::StoreLE(tmp, value); // little-endian 固定（MEM-R08/§7）；bool=1 字节契约
  return WriteBytes(tmp, sizeof(T));
}

template <typename T>
bool BinaryWriter::WritePodBlock(std::span<const T> block) {
  static_assert(std::is_trivially_copyable_v<T>,
                "WritePodBlock 仅接受 trivially-copyable POD 块（MEM-R08，详设 §1.2/§5）");
  return WriteBytes(block.data(), block.size_bytes());
}

template <typename T>
Result<T> BinaryReader::ReadScalar() {
  static_assert(detail::kIsScalarV<T>,
                "ReadScalar 仅接受 ≤8 字节标量（u8..u64/i8..i64/f32/f64/bool，详设 §2）");
  if (sizeof(T) > Remaining()) {
    return MakeErr<T>(kErrorCoreInvalidParam, "binser ReadScalar 越界（游标不动，详设 §5 事务性）");
  }
  const T value = detail::LoadLE<T>(data_ + cursor_);
  cursor_ += sizeof(T); // 成功才前进（事务性）
  return MakeOk(value);
}

template <typename T>
ErrorCode BinaryReader::ReadPodBlock(std::span<T> out) {
  static_assert(std::is_trivially_copyable_v<T>,
                "ReadPodBlock 仅接受 trivially-copyable POD 块（MEM-R08，详设 §1.2/§5）");
  const u64 bytes = out.size_bytes();
  if (bytes == 0) {
    return kErrorOk;
  }
  if (bytes > Remaining()) {
    return kErrorCoreInvalidParam; // 越界：游标不动（§5 事务性，失败不留半读态）
  }
  std::memcpy(out.data(), data_ + cursor_, bytes); // O(块长) memcpy 量级（§6）
  cursor_ += bytes; // 成功才前进（事务性）
  return kErrorOk;
}

} // namespace engine::core
