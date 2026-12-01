// =============================================================================
// RAHI 模块 · 公共 ABI 唯一定义点（rahi_abi.h，非叶子，不计行数）
// 详设路径：docs/rahi_module_detailed_design.md v1.1 §2（父详设唯一权威）
//           + docs/rahi/split_L1.md §2（模块级契约头归属与档位）
// 契约锚点：父详设 §2.1~§2.7 签名摘录逐字承接；§2.8 ABI 稳定性总表；
//           Core 详设 §2.2 错误码分段（0x0003_xxxx RAHI 段 0001~0006 冻结码）
// 档位：句柄类型/枚举/录制签名（绑定类组除外）v1-frozen；Desc 字段/GpuCaps/
//       GpuStats/绑定类组 v1-evolving（只增）；绑定类组挂 R-ARB-3。
// 禁令：任何叶子/后端禁止重复定义本头公共 ABI 类型；本头零 Vulkan 符号
//       （DEP-R04）；零 Profiler 符号（RAHI-7 专属出口，TW-DEV-2 勘误）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/platform.hpp" // OpaqueHandle（授权通道值类型，详设 §2.1 DeviceDesc）

#include <cstdint>
#include <span>
#include <string_view>

namespace engine::rahi {

// ---- 整型别名与公共原语（复用 Core 冻结面，禁止复刻）--------------------------
using core::ErrorCode;
using core::Handle;
using core::MemTag;
using core::Result;
using core::u8;
using core::u16;
using core::u32;
using core::u64;
using s32 = std::int32_t;
using f64 = double;

struct RhiDevice; // 模块自有不透明接口对象（API-R01 定性；State 承载 internal）
                  // 关键字与 rahi_device_internal.h 定义体一致（struct，成员 public 语义）

// =============================================================================
// §2.2 错误码：RAHI 段 0x0003_xxxx（0001~0006 为父详设冻结码；0007~000F 为
// 叶子详设具名登记码——command/upload/vk_* 详设 §2/§5 已签名登记，值序顺延只增；
// 0010 = M6-ARB-20261201 决议 A 登记级增补：上传排队满 backpressure 具名上报）
// =============================================================================
inline constexpr ErrorCode kErrorRhiDeviceLost = 0x0003'0001;        // 设备丢失
inline constexpr ErrorCode kErrorRhiOutOfDeviceMemory = 0x0003'0002; // 显存分配失败
inline constexpr ErrorCode kErrorRhiShaderCompileFailed = 0x0003'0003; // 管线创建失败（含日志）
inline constexpr ErrorCode kErrorRhiSurfaceLost = 0x0003'0004;        // 交换链表面丢失
inline constexpr ErrorCode kErrorRhiUnsupportedFeature = 0x0003'0005; // 能力缺失
inline constexpr ErrorCode kErrorRhiInvalidHandle = 0x0003'0006;      // 非法/失效句柄
inline constexpr ErrorCode kErrorRhiInvalidFence = 0x0003'0007;       // GPU-R04 fence 校验失败
inline constexpr ErrorCode kErrorRhiBarrierUnauthorized = 0x0003'0008; // GPU-R03 名单外屏障
inline constexpr ErrorCode kErrorRhiExtensionMissing = 0x0003'0009;   // 扩展缺失（vk_device §2）
inline constexpr ErrorCode kErrorRhiNotImplemented = 0x0003'000A;     // 分发表未登记（vk_device §5）
inline constexpr ErrorCode kErrorRhiStagingExhausted = 0x0003'000B;   // staging 池耗尽（vk_upload §2）
inline constexpr ErrorCode kErrorRhiMappingFailed = 0x0003'000C;      // host-visible 映射失败
inline constexpr ErrorCode kErrorRhiInvalidBytecode = 0x0003'000D;    // 非法字节码（vk_pipeline §2）
inline constexpr ErrorCode kErrorRhiFormatUnsupported = 0x0003'000E;  // 格式不支持（vk_resource §2）
inline constexpr ErrorCode kErrorRhiInternalUnexpected = 0x0003'000F; // 结构性违约（防御断言登记）
inline constexpr ErrorCode kErrorRhiUploadQueueFull = 0x0003'0010;    // 上传排队满（backpressure，M6-ARB-20261201 方案 A）
// 通用段镜像（ECS 段先例同口径：复用 Core 0x0001 通用码，权威定义归 Core 详设）
inline constexpr ErrorCode kErrorRhiInvalidParam = 0x0001'0002; // 参数越界（通用段镜像）
inline constexpr ErrorCode kErrorRhiNotSupported = 0x0001'0007; // 不支持（required 缺失具名上报）

// =============================================================================
// §2.1/§2.3 枚举（全部 v1-frozen）
// =============================================================================
enum class RhiBackend : u8 { Vulkan, Null }; // Metal = R-ARB-1 预留，不设残桩（DEV-4）

enum class QueueType : u8 { Graphics, Transfer, Compute }; // GPU-R02 队列分族

enum class QueueAccess : u8 { Exclusive, Shared }; // §5.4 移动端退化合并

enum class GpuFeature : u8 { // v1-frozen（父 §2.1；RayTracingQuery 预留）
  AsyncCompute,
  Timestamps,
  BC7,
  ASTC,
  RayTracingQuery, // 预留
  Count_
};
inline constexpr u32 kGpuFeatureCount = static_cast<u32>(GpuFeature::Count_);

enum class MemoryClass : u8 { // v1-frozen（父 §2.2，绑 04 §1.3 三堆策略）
  DeviceLocal,
  UploadHostVisible,
  ReadbackHostVisible,
  Count_
};
inline constexpr u32 kMemoryClassCount = static_cast<u32>(MemoryClass::Count_);

enum class IndexFormat : u8 { UInt16, UInt32 };

enum class TextureFormat : u8 { // 保守格式表（v1-evolving 只增；能力探测真值归 GpuCaps 位表）
  RGBA8Unorm,
  BGRA8Unorm,
  D24S8,
  D32,
  Count_
};

enum class PresentRaw : u8 { // Present 原始结果（GPU-R06：RAHI-6 处置，本枚举仅透传）
  Ok,
  OutOfDate,
  SurfaceLost,
  DeviceLost
};

// =============================================================================
// §3.1 句柄类型（8B {index, gen}，Core Handle 冻结面语义同构，MEM-R04）
// =============================================================================
struct TextureTag;
struct BufferTag;
struct PipelineTag;
struct SamplerTag;
using TexHandle = Handle<TextureTag>;
using BufHandle = Handle<BufferTag>;
using PipeHandle = Handle<PipelineTag>;
using SamplerHandle = Handle<SamplerTag>;

// =============================================================================
// §2.3/§2.5 同步引用（opaque 数值引用；fence/semaphore 生命周期归 RAHI 内部，
// 不出 RAHI 边界——父 §3.3；字段 v1-evolving）
// =============================================================================
struct GpuFenceRef {
  u64 id = 0;
  [[nodiscard]] bool IsValid() const noexcept { return id != 0; }
};
struct GpuSemaphoreRef {
  u64 id = 0;
  [[nodiscard]] bool IsValid() const noexcept { return id != 0; }
};
// GPU-R03 显式屏障授权令牌（当帧有效；帧末作废。机读授权名单登记点：
// allowed_callers=[RAHI.internal, Renderer.FrameGraph]——ARB-D07 联动）
struct BarrierAuthToken {
  u64 value = 0;
  [[nodiscard]] bool IsValid() const noexcept { return value != 0; }
};

// =============================================================================
// §2.1~§2.4 Desc 结构（字段 v1-evolving 只增）
// =============================================================================
struct BufferDesc {
  u64 size = 0;                        // 字节数（>0）
  u32 usage = 0;                       // BufferUsage 位标志（internal 编码，v1-evolving）
  MemoryClass memClass = MemoryClass::DeviceLocal;
};

struct TextureDesc {
  u32 width = 0;
  u32 height = 0;
  u32 depth = 1;
  TextureFormat format = TextureFormat::RGBA8Unorm;
  u32 usage = 0;                       // TextureUsage 位标志（internal 编码，v1-evolving）
  u32 mips = 1;
  u32 samples = 1;
  MemoryClass memClass = MemoryClass::DeviceLocal;
};

struct SamplerDesc {
  u32 minFilter = 0;                   // internal 编码（v1-evolving：0=最近点 1=线性）
  u32 magFilter = 0;
  u32 wrap = 0;                        // 0=重复 1=钳制 2=镜像
  float maxAnisotropy = 1.0f;
};

// 绑定类资源（v1-evolving【R-ARB-3 例外注记】：本组签名不冻结，落定后统一升档）
struct ResourceBinding {
  u32 slot = 0;
  u32 kind = 0;          // 0=uniform buffer 1=storage buffer 2=采样纹理 3=只读纹理
  BufHandle buffer{};
  TexHandle texture{};
  SamplerHandle sampler{};
  u64 offset = 0;
  u64 range = 0;
};

struct PipelineDesc { // 绑定类组随 R-ARB-3；其余字段 v1-evolving 只增
  std::span<const u8> shaderBytecode{};  // SPIR-V 字节码（只消费不编译，父 §1.2）
  std::span<const TextureFormat> colorFormats{}; // renderPass 兼容格式表
  TextureFormat depthFormat = TextureFormat::D32;
  u32 blend = 0;        // 0=关 1=alpha（internal 编码）
  u32 depth = 0;        // 0=关 1=开无写 2=开写（internal 编码）
  u32 topology = 0;     // 0=triList 1=triStrip 2=lineList（internal 编码）
  std::span<const ResourceBinding> bindings{}; // v1-evolving【R-ARB-3】
};

struct BarrierDesc { // 字段 v1-evolving（GPU-R03 显式屏障载体；语义归 RAHI-4/VK-3）
  u32 srcStage = 0;
  u32 dstStage = 0;
  u32 srcAccess = 0;
  u32 dstAccess = 0;
  TexHandle image{};    // 可选：涉及纹理时携带（无效句柄 = 全局内存屏障）
  u32 oldLayout = 0;
  u32 newLayout = 0;
};

struct Rect {
  s32 x = 0;
  s32 y = 0;
  u32 width = 0;
  u32 height = 0;
};

// =============================================================================
// §2.1 DeviceDesc（字段 v1-evolving 只增）
// =============================================================================
struct DeviceDesc {
  RhiBackend backend = RhiBackend::Null;
  core::OpaqueHandle platformWindow{}; // Core 授权 OpaqueHandle（仅转发，执行归后端）
  u32 maxInFlightFrames = 2;           // GPU-R01：允许 {2,3}，越界 → InvalidParam
  bool enableDebugLabels = false;      // CmdSetDebugLabel 生效开关（DEBUG 构建强制开）
  std::span<const GpuFeature> requiredFeatures{};
  std::span<const GpuFeature> optionalFeatures{};
};

// =============================================================================
// §2.1 GpuCaps / §2.7 GpuStats（字段 v1-evolving 只增；枚举值 v1-frozen）
// =============================================================================
struct QueueFamilyMap { // §5.4 退化合并后定稿（执行映射归后端）
  u32 family[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu}; // 按 QueueType 索引
  QueueAccess access = QueueAccess::Exclusive;
};

struct VramPerClass { // 按 memoryClass 分列（MEM-R07 上报唯一口径）
  u64 bytes[kMemoryClassCount] = {};
};

struct GpuCaps {
  u32 maxTextureSize = 0;
  u32 maxPushConstantsSize = 0;      // CmdPushConstants 上限（超限拒绝）
  u32 texelRowAlignment = 4;         // 上传行距对齐（MoltenVK 非 4 对齐契约，§3.2）
  u32 minUniformOffsetAlignment = 256;
  f64 timestampPeriod = 0.0;         // 纳秒/计数（Timestamps=false 时无意义）
  bool features[kGpuFeatureCount] = {}; // 能力位（false = 保守路径）
  u64 supportedFormatsMask = 0;      // TextureFormat 位表（bit i = format i）
  QueueFamilyMap queueMap{};
};

struct GpuStats { // v1-evolving（父 §2.8）
  u64 vramUsedBytes[kMemoryClassCount] = {}; // 按 memoryClass 分列
  u32 liveHandles = 0;
  f64 lastFrameGpuMs = 0.0; // CmdTimestamp 汇总（能力缺失 = 0）
  u32 uploadQueueDepth = 0;
};

struct FrameBeginResult { // 字段 v1-evolving（framesync 详设 §2）
  ErrorCode error = core::kErrorOk;
  bool frameFailed = false;      // DeviceLost 隔离帧标记
  float gpuBackpressureMs = 0.0; // 本帧等待时长（观测面）
};

// =============================================================================
// §2.4 上传契约（v1-frozen 语义；UploadDesc 可选字段 v1-evolving 只增）
// =============================================================================
struct UploadTicket { // 代际票据（batchId 单调递增不复用——代际防重放）
  u64 batchId = 0;
  [[nodiscard]] bool IsValid() const noexcept { return batchId != 0; }
};

using UploadCallback = void (*)(UploadTicket ticket, ErrorCode result, void* userData);

struct UploadDesc {
  BufHandle dstBuffer{};   // 二选一：dstBuffer.IsValid() → Buffer 上传；否则用 dstTexture
  TexHandle dstTexture{};
  u32 firstMip = 0;        // 纹理 mip 范围（mipCount=0 → 全部；范围外 → InvalidParam）
  u32 mipCount = 0;
  std::span<const u8> srcData{}; // 调用方数据（入队即拷贝，回调即失权——§3.3）
  UploadCallback onComplete = nullptr; // v1-evolving 只增（[Game] 提交点触发）
  void* userData = nullptr;            // v1-evolving 只增
};
inline constexpr u64 kUploadMaxChunkBytes = 16ull << 20; // GPU-R05 单块 ≤16MB

// =============================================================================
// §2.3 CmdBuffer 录制面（签名 v1-frozen；绑定类组与 BarrierDesc 字段 v1-evolving）
//  opaque 接口对象（API-R01）；生命周期 = 帧 slot，禁止跨帧缓存（§3.3）
// =============================================================================
class CmdBuffer {
public:
  virtual ~CmdBuffer() = default;

  virtual void Begin() = 0;
  virtual void End() = 0; // End 时引用集校验（录制中销毁引用资源 = 违规断言）

  virtual void CmdBindPipeline(PipeHandle pipeline) = 0;
  virtual void CmdBindVertexBuffers(std::span<const BufHandle> buffers) = 0;
  virtual void CmdBindIndexBuffer(BufHandle buffer, IndexFormat format) = 0;
  virtual void CmdSetViewport(const Rect& rect) = 0;
  virtual void CmdSetScissor(const Rect& rect) = 0;
  virtual void CmdDraw(u32 vertexCount, u32 instanceCount, u32 firstVertex,
                       u32 firstInstance) = 0;
  virtual void CmdDrawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex,
                              s32 vertexOffset, u32 firstInstance) = 0; // DirectDrawIndexed
  // 绑定类组（v1-evolving【R-ARB-3】）
  virtual void CmdBindResources(std::span<const ResourceBinding> bindings) = 0;
  virtual void CmdCopyBuffer(BufHandle dst, BufHandle src, u64 dstOffset, u64 srcOffset,
                             u64 size) = 0; // Transfer 合法；Graphics 内小块拷贝允许
  virtual void CmdCopyTexture(TexHandle dst, TexHandle src) = 0;
  // 【GPU-R03 显式屏障唯一入口】授权名单机读登记（ARB-D07）；
  // 令牌失效/伪造 → kErrorRhiBarrierUnauthorized（command 详设 §2/§5）
  [[nodiscard]] virtual core::ErrorCode CmdPipelineBarrierExplicit(
      const BarrierDesc& desc, BarrierAuthToken auth) = 0;
  virtual void CmdTimestamp(std::string_view name) = 0;   // 能力缺失 no-op（CMD-4）
  virtual void CmdSetDebugLabel(std::string_view label) = 0; // DEBUG 强制
  // 上限 = 能力查询值 maxPushConstantsSize（超限 → kErrorRhiInvalidParam）
  [[nodiscard]] virtual core::ErrorCode CmdPushConstants(std::span<const u8> data) = 0;
};

// =============================================================================
// 对外公开 API 契约（父详设 §2.1~§2.7 签名；实现分属各叶子）
// 线程标注：录制 [Render] / 资源管理 [Game] / 查询 [Any]（M3 前 [Game] 合并运行
// 允许，ARB-D08）；GPU-R01 唯一合法 CPU 等待点 = FrameBegin
// =============================================================================
[[nodiscard]] Result<RhiDevice*> CreateDevice(const DeviceDesc& desc);        // [Game]
void DestroyDevice(RhiDevice* device);                                       // [Game]
[[nodiscard]] GpuCaps QueryCaps(RhiDevice* device);                          // [Any]

[[nodiscard]] Result<BufHandle> CreateBuffer(RhiDevice*, const BufferDesc&); // [Game]
[[nodiscard]] Result<TexHandle> CreateTexture(RhiDevice*, const TextureDesc&);
[[nodiscard]] Result<PipeHandle> CreatePipeline(RhiDevice*, const PipelineDesc&);
[[nodiscard]] Result<SamplerHandle> CreateSampler(RhiDevice*, const SamplerDesc&);
void Destroy(RhiDevice*, BufHandle);   // [Game]；MEM-R06：gen 递增立即失效 + 入安全队列
void Destroy(RhiDevice*, TexHandle);   //  （后端实体延迟释放，帧尾排空）
void Destroy(RhiDevice*, PipeHandle);
void Destroy(RhiDevice*, SamplerHandle);
[[nodiscard]] u64 GpuBytes(RhiDevice*, BufHandle); // [Any]；失效 → 0 + DEBUG 告警
[[nodiscard]] u64 GpuBytes(RhiDevice*, TexHandle);

[[nodiscard]] CmdBuffer* AcquireCmdBuffer(RhiDevice*, QueueType queue, u32 frameSlot); // [Render]
[[nodiscard]] Result<void> Submit(RhiDevice*, CmdBuffer*, std::span<const GpuSemaphoreRef> waitSems,
                                  std::span<const GpuSemaphoreRef> signalSems, GpuFenceRef fence);
[[nodiscard]] Result<void> Present(RhiDevice*, GpuSemaphoreRef imageReadySem); // 原始结果内部上报 RAHI-6

[[nodiscard]] FrameBeginResult FrameBegin(RhiDevice*, u32 frameSlot); // [Render]（GPU-R01 等待点）
void FrameEnd(RhiDevice*);                                            // [Render]
[[nodiscard]] ErrorCode FlushIdle(RhiDevice*);                        // [Game]（THR-R09 白名单）

[[nodiscard]] Result<UploadTicket> EnqueueUpload(RhiDevice*, const UploadDesc&); // [Game]
[[nodiscard]] bool CancelUpload(RhiDevice*, UploadTicket);                       // [Game]

[[nodiscard]] bool RecreateSwapchain(RhiDevice*);        // [Render]；false = 待重试
[[nodiscard]] Result<TexHandle> AcquireBackbuffer(RhiDevice*); // [Render]

[[nodiscard]] GpuStats QueryGpuStats(RhiDevice*); // [Any]；数据源缺失 → 保守 0 + DEBUG 告警

// GPU-R03 授权面：当帧屏障令牌（[Render]；帧末作废。授权调用方机读名单登记）
[[nodiscard]] BarrierAuthToken BarrierAuth_Current(RhiDevice*);

} // namespace engine::rahi
