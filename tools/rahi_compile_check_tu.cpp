// =============================================================================
// RAHI 簇批合成编译验证 TU（非测试代码；不参与构建）
// 用途：clang++ -std=c++20 -Iinclude -Isrc -Wall -Wextra -Wpedantic -c 本文件 +
// 逐叶 .cpp，验证 include DAG 闭合与公共/内部头一致性（core/ecs 簇批先例）
// 无 SDK 口径：vk_* 头文件零 Vulkan 类型（void*/u64 编码），本 TU 无
// VKR_VULKAN_AVAILABLE 也可编译；真实 Vulkan 路径另加 -DVKR_VULKAN_AVAILABLE
// （需 Vulkan SDK 头于包含路径）验证。
// =============================================================================

#include "rahi/rahi.hpp" // 公共门面（含契约头 rahi_abi.h；-Iinclude）

// internal 叶头（include DAG 扫描面：仅允许 rahi 内部 + core；相对路径引用）
#include "../src/rahi/rahi_backend.h"
#include "../src/rahi/rahi_device_internal.h"
#include "../src/rahi/rahi_resource_internal.h"
#include "../src/rahi/rahi_framesync_internal.h"
#include "../src/rahi/rahi_command_internal.h"
#include "../src/rahi/rahi_upload_internal.h"
#include "../src/rahi/rahi_swapchain_internal.h"
#include "../src/rahi/rahi_stats_internal.h"

// 后端叶头（接缝镜像面：null 全接口 + vk 六子叶平级头）
#include "../src/rahi/backends/null/null_backend.h"
#include "../src/rahi/backends/vulkan/vk_common.h"
#include "../src/rahi/backends/vulkan/vk_device.h"
#include "../src/rahi/backends/vulkan/vk_resource.h"
#include "../src/rahi/backends/vulkan/vk_command.h"
#include "../src/rahi/backends/vulkan/vk_swapchain.h"
#include "../src/rahi/backends/vulkan/vk_pipeline.h"
#include "../src/rahi/backends/vulkan/vk_upload.h"

namespace {

// ABI 布局锚点（v1-frozen 编译期验证）
static_assert(sizeof(engine::rahi::TexHandle) == 8 && alignof(engine::rahi::TexHandle) == 4,
              "TexHandle 契约：8 bytes / align 4（Core Handle 冻结面同构）");
static_assert(sizeof(engine::rahi::UploadTicket) == 8, "UploadTicket：u64 代际票据");
static_assert(sizeof(engine::rahi::BarrierAuthToken) == 8, "BarrierAuthToken：u64 令牌");
static_assert(engine::rahi::kUploadMaxChunkBytes == (16ull << 20), "GPU-R05 单块 ≤16MB");

} // namespace

// 符号引用（防未使用告警 + 链接面验证）
void rahi_compile_check_anchor() {
  using namespace engine::rahi;
  (void)sizeof(RhiDevice);
  (void)sizeof(GpuCaps);
  (void)sizeof(GpuStats);
  (void)sizeof(VramPerClass);
  (void)sizeof(QueueFamilyMap);
  (void)sizeof(BarrierDesc);
  (void)sizeof(ResourceBinding);
  (void)sizeof(UploadDesc);
  (void)sizeof(UploadCopyRegion);
  (void)sizeof(VkCtxView);
  (void)sizeof(VkCopyItem);
  (void)sizeof(IBackend*);
  (void)sizeof(CmdBuffer*);
  (void)sizeof(SemaphorePair);
  (void)sizeof(TextureMeta);
  (void)sizeof(GenericResourceRef);
  (void)sizeof(AssembleContext);
}
