// =============================================================================
// Scene/codec 叶子：S-5a 双格式纯编解码器（.kscene/.kprefab 文本 ↔ .kbin 二进制）
// 详设路径：docs/scene/codec_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：叶子详设 §2 对外 API 契约 / §3 所有权（NodeTree 归调用方 arena）/
//           §4 编码时序（调用方 S-5b 构建 NodeTree → Encode 单遍写出）/
//           §5 失败表（显式失败，无静默降级）/ §7 序列化规则（schemaId=0x0003、
//           缩进 JSON 超集、Transform 字段名冻结、未知数据透传）；
//           rules/engine_rules.yaml（THR-R01 线程标注 / MEM-R05 近零分配 /
//           API-R01 span/string_view 参数 / API-R04 不抛异常 / DEP-R01/R12）
// 上游依赖：Core base_types（Result/ErrorCode/MemTag）、binser（BinaryWriter/
//           BinaryReader/版本头设施）、containers（Vector）、memory（FrameArena）
//           ——均经 include/core/*.hpp 公开契约；仅此 + C++ 标准库。
// 边界裁剪：不认识实体/组件/关卡语义（节点/键值块/字节块三层均为不透明）；
//           不做版本迁移决策（仅原语读写版本头字段，校验归 S-5b）；
//           不做 Play 快照；不静默截断/修复损坏数据（§5 唯一口径）。
// 权衡落定（详设 §9 放行结论）：S-5a-ARB-1=A 文本 parser 严格（超集外全拒）；
//           ARB-2=B .kbin 不引入 checksum 字段（版本头 v1-frozen 布局不扩张）；
//           ARB-3=A 二进制固定 little-endian（跨平台一致）。
// 线程约束：全部 [Game]；纯函数式无全局态，不同实例可并发使用，同一 NodeTree
//           并发只读 Encode 安全（无共享可变状态）。
// 消费组合口径（§4 时序，v1.1 增补成文）：
//   编码 = WriteSchemaVersionHeader(writer, fields) → EncodeText/EncodeBinary(tree)；
//   解码 = ReadSchemaVersionHeader(reader) → DecodeText/DecodeBinary（DecodeText
//   对流首的完整版本头对象自界定自动跳过；DecodeBinary 严格要求版本头已被调用方
//   消费——字节流无自界定锚点）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/binser.hpp"
#include "core/containers.hpp"
#include "core/memory.hpp"

#include <span>
#include <string_view>

namespace engine::scene {

// ---- §2 FormatKind（v1-frozen ABI 档位，05 §3.2 双格式）-----------------------
enum class FormatKind : core::u8 {
    TextDebug,     // .kscene/.kprefab 缩进 JSON 超集（人可读调试档）
    BinaryRuntime, // .kbin 运行时二进制
};

// ---- §7 序列化规则常量（v1-frozen）--------------------------------------------
// schemaId=0x0003 与 Core §7 登记表共用（binser 叶 kSchemaIdScene 同值镜像）；
// 文本与二进制同 schema 同版本号（05 §3.2）。
inline constexpr core::u16 kSceneSchemaId = 0x0003;
inline constexpr core::u16 kSceneFormatVersion = 1;

// 文本 Transform 字段名（v1-frozen 冻结面，详设 §2 ABI 档位）。
inline constexpr std::string_view kTransformFieldPosition = "position";
inline constexpr std::string_view kTransformFieldRotation = "rotation";
inline constexpr std::string_view kTransformFieldScale = "scale";

// 解析嵌套深度上限（§8 边界用例：超深嵌套 = 显式失败，防解析栈溢出）；
// 文本与二进制共用同一上限。
inline constexpr core::u32 kMaxParseDepth = 64; // 语义（codec #1 修正）：实体嵌套深度上限（详设 §6 :194）；根壳节点免档——文档树深上限 = 本值+1（S-5b BuildLevelTree 根壳占一档为实现细节，不消耗实体嵌套预算）

// ---- §2/§3 Guid 值类型（128-bit，文本引用承载 ASSET-R01）----------------------
// 本叶仅作文本/字节处理，不含任何资源语义（Asset 符号禁依赖，DEP 边界）。
// 文本规范形式 = 8-4-4-4-12 连字符十六进制（36 字符），编码恒小写，解码接受大小写。
struct Guid {
    core::u64 hi = 0;
    core::u64 lo = 0;
};

static_assert(sizeof(Guid) == 16 && alignof(Guid) == 8 && std::is_trivially_copyable_v<Guid>,
              "Guid 契约：128-bit POD（16B/8，trivially copyable，MEM-R08）");

// ---- §2 版本头字段载体（只读写字段本身；校验与迁移决策归 S-5b）-----------------
// 布局镜像 Core binser 叶 VersionedHeader {u16 schemaId, u16 version}（v1-frozen）。
struct SchemaVersionFields {
    core::u16 schema_id = kSceneSchemaId;
    core::u16 version = kSceneFormatVersion;
};

static_assert(sizeof(SchemaVersionFields) == 4, "版本头字段布局 v1-frozen：{u16, u16} = 4B");

// ---- §3 NodeTree（internal：编解码中间形态，结构演进不承诺 ABI）----------------
// 唯一定义点 = 本契约头。三层：节点（实体占位）/ 键值块（组件占位）/ 字节块。
// 一切字符串/数组/子节点指针指向调用方 arena 内存（§3 指针约束：禁止本叶内部
// 分配后外借堆内存）；生命周期 = 调用方 arena（arena 释放即全量回收）。
// 字段级未知键值原样保留在 NodeKVEntry 中（§5 透传：字段只增原则的承载侧）；
// 键值均为不透明文本——本叶不理解任何组件字段语义。

struct NodeKVEntry {
    std::string_view key;   // 不透明键（含冻结 Transform 字段名与未知键透传）
    std::string_view value; // 不透明值（GUID 资源以规范文本形式出现，ASSET-R01）
};

// 键值块 = 组件占位（name + 任意键值对集合）；entries_cap 为构建期容量记账
//（internal，解码产物恒 0——解码产物为只读视图，构建面拒绝变更）。
struct NodeBlock {
    std::string_view name;
    std::span<const NodeKVEntry> entries;
    core::u32 entries_cap = 0;
};

// 字节块 = 不透明二进制载荷（Math POD 块按源布局位精确，MEM-R08）。
// math_pod = true 时字节布局承载 Math POD（Vec2/Vec3/Vec4/Quat/Mat3/Mat4 等），
// arena 分配按 16B 对齐落位；false 时为任意不透明字节（16B 对齐下限统一）。
struct NodeBlob {
    std::string_view name;
    std::span<const core::u8> bytes;
    bool math_pod = false;
};

// 节点 = 实体占位（含任意子树；无实体语义——纯结构壳）。
// children 为子节点指针数组（构建期增量倍增，节点地址 arena 稳定——句柄别名
// 一致，Parent 追加兄弟不使既有子节点句柄失效）。
// 构建面（v1.1 增补，internal：详设 §4「调用方 S-5b 构建 NodeTree」的唯一通道；
// 仅作用于 build_arena 回指本叶创建的节点——解码产物 build_arena=null，构建面
// 调用一律返回 false/nullptr，只读访问面不受限）：
//   Create/AddChild 返回 arena 主节点指针；Set* 为 upsert 语义（同名/同键覆盖）；
//   SetU64 以十进制文本存储于匿名键值块（name 为空，FindU64 严格十进制回读）；
//   SetBlock 字节块按名 upsert（arena 拷贝，math_pod 默认 false）。
// 一切 Set*/AddChild/Create 失败 = false/nullptr（arena 耗尽/非法宿主，透传调用方）。
struct TreeNode {
    std::string_view name;
    std::span<const NodeBlock> kv_blocks;
    std::span<const NodeBlob> blobs;
    std::span<TreeNode* const> children;
    core::FrameArena* build_arena = nullptr; // internal：构建通道回指（解码产物 null）
    core::u32 child_cap = 0;                 // internal：构建期 children 指针数组容量
    core::u32 block_cap = 0;                 // internal：构建期键值块数组容量
    core::u32 blob_cap = 0;                  // internal：构建期字节块数组容量

    // ---- 构建面（[Game]；arena 承载增量构建，无通用堆分配）----
    // [Game] arena 分配根节点（名称 arena 拷贝）；OOM 返回 nullptr。
    static TreeNode* Create(core::FrameArena& arena, std::string_view name);
    // [Game] 追加子节点（名称 arena 拷贝；返回子节点主指针）；失败 nullptr。
    TreeNode* AddChild(core::FrameArena& arena, std::string_view name);
    // [Game] 节点级 u64 键值 upsert（匿名键值块，十进制文本存储）；失败 false。
    bool SetU64(std::string_view key, core::u64 value);
    // [Game] 字节块按名 upsert（data arena 拷贝；math_pod 承载 Math POD 布局标记）；
    // data=null 且 size>0 视为非法返回 false。
    bool SetBlock(std::string_view name, const void* data, core::u64 size, bool math_pod = false);

    // ---- 访问面（[Game]；解码/构建产物通用，只读）----
    [[nodiscard]] std::string_view Name() const noexcept { return name; }
    [[nodiscard]] core::u32 ChildCount() const noexcept { return static_cast<core::u32>(children.size()); }
    // [Game] 越界返回 nullptr。
    [[nodiscard]] const TreeNode* Child(core::u32 index) const noexcept;
    // [Game] 匿名键值块十进制回读（溢出/非法格式 = false，不产出部分值）。
    bool FindU64(std::string_view key, core::u64* out) const;
    // [Game] 字节块按名查找；未找到返回 nullptr（out_size 不回填）。
    [[nodiscard]] const void* FindBlock(std::string_view name, core::u64* out_size) const;
};

// 节点树根视图（root 指针别名 arena 主节点——构建完成后即可取视图编码；
// 空树 = root 非空且各 span 为空；root=nullptr 仅见于默认构造，Encode 入口显式失败）。
struct NodeTree {
    const TreeNode* root = nullptr;
    core::FrameArena* arena = nullptr;
};

// ---- §2 文本写出/读入端（internal 承载类型，唯一定义点 = 本契约头）--------------
// 上游 Core 无文本基元叶，本叶承载最小文本端原语（线程 [Game]，单实例非并发）。

// [Game] 缓冲式文本写出端：字节追加，失败态显式返回（扩容失败不抛，API-R04）；
// 缓冲经引擎 allocator（Vector 绑定 MemTag，MEM-R01），析构自回收（Tag 守恒）。
class TextWriter {
public:
    // [Game] Tag 构造期绑定（默认 Serialization 记账口径）；initial_capacity 可为 0。
    explicit TextWriter(core::MemTag tag = core::MemTag::Serialization,
                        core::u64 initial_capacity = 0) noexcept;
    TextWriter(const TextWriter&) = delete;
    TextWriter& operator=(const TextWriter&) = delete;
    ~TextWriter() = default;

    // [Game] 追加文本；扩容失败 false（已写内容完好，事务性透传 §5）。
    [[nodiscard]] bool Append(std::string_view text);
    [[nodiscard]] bool AppendChar(char c);

    // [Game] 已写出内容视图（当次调用语义，API-R01；写入后即失效）。
    [[nodiscard]] std::string_view View() const noexcept;

private:
    core::Vector<char> buf_;
};

// [Game] 文本读入端：零拷贝绑定调用方文本视图（不持所有权，视图生命周期 ≤ 底层
// 缓冲）；内部维护游标与行列定位（§5 解析失败带行列定位建议信息）。
class TextReader {
public:
    // [Game] 零拷贝绑定。
    explicit TextReader(std::string_view text) noexcept;

    // [Game] 游标原语（DecodeText 消费）。
    [[nodiscard]] char Peek() const noexcept;        // 耗尽返回 '\0'
    void Advance() noexcept;                          // 耗尽为 no-op
    [[nodiscard]] bool Exhausted() const noexcept;
    [[nodiscard]] core::u32 Line() const noexcept;    // 1-based 行号（定位信息）
    [[nodiscard]] core::u32 Col() const noexcept;     // 1-based 列号（定位信息）

private:
    std::string_view text_;
    core::u64 cursor_ = 0;
    core::u32 line_ = 1;
    core::u32 col_ = 1;
};

// ---- §2 对外公开 API（全部 [Game]；签名级契约，v1-frozen 冻结面）----------------

// [Game] 缩进 JSON 超集写出（单遍，O(字节数)）；写出端失败透传 OOM 错误码。
// 前置条件：版本头已由调用方经 WriteSchemaVersionHeader 先行写出（组合口径）；
// root=nullptr 显式失败。缩进 = 2 空格逐层递进；键值/名称文本以最小转义写出。
[[nodiscard]] core::Result<void> EncodeText(const NodeTree& tree, TextWriter& out);

// [Game] 近零分配解析（arena 承载；单遍扫描，无逐节点通用堆分配，MEM-R05）。
// 严格 parser（S-5a-ARB-1=A）：超集外全拒（尾随逗号/注释/未加引号键/结构级未知键
// /重复键一律显式失败）；字段级未知键值原样透传（§5）；嵌套超限显式失败。
// 流首若为完整文本版本头对象（恰含 schema_id/version 两键）自动跳过（自界定）。
// 任何步骤失败即中止，不产出半截 NodeTree（§4 时序）。
[[nodiscard]] core::Result<NodeTree> DecodeText(TextReader& in, core::FrameArena& arena);

// [Game] 二进制写出（固定 little-endian，S-5a-ARB-3=A）；字节块数据段按流绝对
// 偏移 8B 对齐落位（对齐基准含 4B 版本头——前置条件：版本头已由调用方经
// WriteSchemaVersionHeader(core::BinaryWriter&, ...) 先行写出；对齐填充恒 0x00）。
// root=nullptr 显式失败；写出端失败透传 OOM 错误码。
[[nodiscard]] core::Result<void> EncodeBinary(const NodeTree& tree, core::BinaryWriter& out);

// [Game] 二进制解析（arena 承载，近零分配）；前置条件：版本头已由调用方经
// ReadSchemaVersionHeader(core::BinaryReader&) 消费（字节流无自界定锚点，本函数
// 不再读头）。位翻转/截断/对齐违规/字段非法一律显式失败（§5，游标事务性由
// Reader 承载）；不产出半截 NodeTree。
[[nodiscard]] core::Result<NodeTree> DecodeBinary(core::BinaryReader& in, core::FrameArena& arena);

// [Game] Guid → 规范文本（ASSET-R01 口径：资源以 GUID 文本引用，非路径）。
[[nodiscard]] core::Result<void> EncodeGuidRef(Guid guid, TextWriter& out);

// [Game] 规范文本 → Guid；格式非法/空输入显式失败，不产出空 Guid（§5）。
[[nodiscard]] core::Result<Guid> DecodeGuidRef(std::string_view text);

// [Game] Math POD 块拷贝（MEM-R08 位精确）：按节点树同名路径配对（同名节点逐层
// 对齐、子树结构须一致），将 src 中 math_pod 字节块按同名 blob 位精确覆盖写入
// dst 对应块——字节数不等/缺块/路径不齐 = 显式失败；非 math_pod 块不动。
// 原地 memcpy（不新分配，dst 缓冲归调用方 arena 所有权不变）。
[[nodiscard]] core::Result<void> CopyMathPodBlocks(const NodeTree& src, NodeTree& dst);

// [Game] 版本头字段原语（只读写字段本身，校验归 S-5b 判定侧；双载体重载面）。
// 二进制：复用 Core binser 版本头设施（4B little-endian）；失败透传 Core 段错误码。
[[nodiscard]] core::Result<SchemaVersionFields> ReadSchemaVersionHeader(core::BinaryReader& in);
[[nodiscard]] core::Result<void> WriteSchemaVersionHeader(core::BinaryWriter& out,
                                                          SchemaVersionFields fields);
// 文本重载（v1.1 增补，API-R03 允许的新增重载通道）：独立文本版本头对象
// {"schema_id": "<十进制>", "version": "<十进制>"}（严格：恰两键、十进制 u16 域）。
[[nodiscard]] core::Result<SchemaVersionFields> ReadSchemaVersionHeader(TextReader& in);
[[nodiscard]] core::Result<void> WriteSchemaVersionHeader(TextWriter& out,
                                                          SchemaVersionFields fields);

} // namespace engine::scene
