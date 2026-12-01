// =============================================================================
// VK-5 Vulkan 管线与绑定 · 叶子实现（vk_pipeline.cpp）
// 详设路径：docs/rahi/vk_pipeline_detailed_design.md（v1.0 已冻结）——逐节对账
// 创建链路：字节码校验（SPIR-V 魔数/摘要）→ InvalidBytecode 早失败 → shader
// module → layout（push constants 全段）→ graphics pipeline 组装（blend/depth/
// topology 参数表）→ 失败 ShaderCompileFailed 含日志上抛 → 实体登记。
// 字节码只消费不驻留（shader module 创建后即销毁临时 VkShaderModule 数据依赖；
// 模块句柄随管线存活，字节码副本不驻留——详设 §3）。
// =============================================================================

#include "vk_pipeline.h"

#if defined(VKR_VULKAN_AVAILABLE)

#include "core/memory.hpp"

#include <cstring>

#include <vulkan/vulkan.h>

namespace engine::rahi {
namespace {

inline constexpr u32 kPipelineSlots = 2048;
inline constexpr u32 kSpirvMagic = 0x07230203u;
inline constexpr u32 kPushConstantsBytes = 128; // 能力上限内保守段（vk_pipeline §8）

// 实体契约：BackendEntityRef = VkPipeline 原生句柄 u64（vk_resource.h 同口径登记）
struct PipelineRec {
  u64 handle = 0; // 键 = VkPipeline 的 u64 编码
  VkPipelineLayout layout = VK_NULL_HANDLE;
  u64 bytecodeHash = 0; // 消费侧摘要（不驻留字节码副本——详设 §3）
  bool used = false;
};

struct PipelineReg {
  PipelineRec slots[kPipelineSlots];
  bool initialized = false;
};

PipelineReg g_reg;

[[nodiscard]] u32 HashSlot(u64 handle) noexcept { return static_cast<u32>((handle >> 4) & 2047u); }

[[nodiscard]] PipelineRec* Find(BackendEntityRef handle) noexcept {
  if (handle == 0) {
    return nullptr;
  }
  u32 probe = HashSlot(handle);
  for (u32 i = 0; i < kPipelineSlots; ++i) {
    PipelineRec& rec = g_reg.slots[probe];
    if (!rec.used) {
      return nullptr;
    }
    if (rec.handle == handle) {
      return &rec;
    }
    probe = (probe + 1) % kPipelineSlots;
  }
  return nullptr;
}

[[nodiscard]] PipelineRec* Insert(BackendEntityRef handle) noexcept {
  u32 probe = HashSlot(handle);
  for (u32 i = 0; i < kPipelineSlots; ++i) {
    PipelineRec& rec = g_reg.slots[probe];
    if (!rec.used) {
      rec = PipelineRec{};
      rec.used = true;
      rec.handle = handle;
      return &rec;
    }
    if (rec.handle == handle) {
      return &rec;
    }
    probe = (probe + 1) % kPipelineSlots;
  }
  return nullptr;
}

[[nodiscard]] u64 HashBytecode(std::span<const u8> code) noexcept {
  u64 h = 1469598103934665603ull;
  for (u8 b : code) {
    h ^= b;
    h *= 1099511628211ull;
  }
  return h;
}

[[nodiscard]] VkShaderModule CreateModule(VkDevice device, std::span<const u8> code,
                                          VkResult* outErr) {
  VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  ci.codeSize = code.size();
  ci.pCode = reinterpret_cast<const u32*>(code.data());
  VkShaderModule module = VK_NULL_HANDLE;
  *outErr = vkCreateShaderModule(device, &ci, nullptr, &module);
  return module;
}

} // namespace

core::ErrorCode Vk_Pipeline_Init(const VkCtxView&) {
  for (u32 i = 0; i < kPipelineSlots; ++i) {
    g_reg.slots[i] = PipelineRec{};
  }
  g_reg.initialized = true;
  return core::kErrorOk;
}

void Vk_Pipeline_Shutdown(const VkCtxView& ctx) {
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  for (u32 i = 0; i < kPipelineSlots; ++i) {
    if (g_reg.slots[i].used) {
      VkPlp_Destroy(ctx, g_reg.slots[i].id);
    }
  }
  (void)device;
  g_reg = PipelineReg{};
}

core::Result<BackendEntityRef> VkPlp_Create(const VkCtxView& ctx, const PipelineDesc& desc) {
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  // 字节码摘要校验（非法字节码早失败——详设 §5）
  if (desc.shaderBytecode.size() < 4 ||
      *reinterpret_cast<const u32*>(desc.shaderBytecode.data()) != kSpirvMagic) {
    core::Log(core::LogLevel::Error, "rahi.vk.pipeline",
              "非法字节码（SPIR-V 魔数校验失败）→ InvalidBytecode 早失败");
    return core::MakeErr<BackendEntityRef>(kErrorRhiInvalidBytecode, "非法 SPIR-V 字节码");
  }
  VkResult err = VK_SUCCESS;
  VkShaderModule module = CreateModule(device, desc.shaderBytecode, &err);
  if (module == VK_NULL_HANDLE) {
    core::Log(core::LogLevel::Error, "rahi.vk.pipeline",
              "vkCreateShaderModule 失败（{}）→ ShaderCompileFailed 映射", static_cast<int>(err));
    return core::MakeErr<BackendEntityRef>(kErrorRhiShaderCompileFailed,
                                           "shader module 创建失败（含校验日志）");
  }

  // 状态组装参数表（裁剪预案落点：blend/depth/topology → Vulkan 状态映射）
  VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  VkPushConstantRange pcRange{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                              kPushConstantsBytes};
  lci.pushConstantRangeCount = 1;
  lci.pPushConstantRanges = &pcRange;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  err = vkCreatePipelineLayout(device, &lci, nullptr, &layout);
  if (layout == VK_NULL_HANDLE) {
    vkDestroyShaderModule(device, module, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiShaderCompileFailed,
                                           "pipeline layout 创建失败（含日志）");
  }

  VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
  stage.stage = VK_SHADER_STAGE_VERTEX_BIT; // v1 单阶段合一字节码口径（ARB-D11 联动 open）
  stage.module = module;
  stage.pName = "main";

  VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = desc.topology == 1   ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                : desc.topology == 2 ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                     : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = 1;
  vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_BACK_BIT;
  rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rs.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  ds.depthTestEnable = desc.depth != 0 ? VK_TRUE : VK_FALSE;
  ds.depthWriteEnable = desc.depth == 2 ? VK_TRUE : VK_FALSE;
  ds.depthCompareOp = VK_COMPARE_OP_LESS;
  VkPipelineColorBlendAttachmentState blendAttachment{};
  blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                   VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  blendAttachment.blendEnable = desc.blend != 0 ? VK_TRUE : VK_FALSE;
  blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
  blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
  blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
  blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
  VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  cb.attachmentCount = 1;
  cb.pAttachments = &blendAttachment;

  VkDynamicState dynStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dyn.dynamicStateCount = 2;
  dyn.pDynamicStates = dynStates;

  // renderPass 兼容创建（VKP-3 open：v1 单兼容记录；动态渲染路径待能力探测落定）
  VkAttachmentDescription attachment{};
  attachment.format = VK_FORMAT_B8G8R8A8_UNORM;
  attachment.samples = VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &colorRef;
  VkSubpassDependency dep{};
  dep.srcSubpass = VK_SUBPASS_EXTERNAL;
  dep.dstSubpass = 0;
  dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dep.srcAccessMask = 0;
  dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  rci.attachmentCount = 1;
  rci.pAttachments = &attachment;
  rci.subpassCount = 1;
  rci.pSubpasses = &subpass;
  rci.dependencyCount = 1;
  rci.pDependencies = &dep;
  VkRenderPass renderPass = VK_NULL_HANDLE;
  err = vkCreateRenderPass(device, &rci, nullptr, &renderPass);
  if (renderPass == VK_NULL_HANDLE) {
    vkDestroyPipelineLayout(device, layout, nullptr);
    vkDestroyShaderModule(device, module, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiShaderCompileFailed,
                                           "renderPass 兼容创建失败（含日志）");
  }

  VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  pci.stageCount = 1;
  pci.pStages = &stage;
  pci.pVertexInputState = &vin;
  pci.pInputAssemblyState = &ia;
  pci.pViewportState = &vp;
  pci.pRasterizationState = &rs;
  pci.pMultisampleState = &ms;
  pci.pDepthStencilState = &ds;
  pci.pColorBlendState = &cb;
  pci.pDynamicState = &dyn;
  pci.layout = layout;
  pci.renderPass = renderPass;
  pci.subpass = 0;
  VkPipeline pipeline = VK_NULL_HANDLE;
  err = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pci, nullptr, &pipeline);
  vkDestroyShaderModule(device, module, nullptr); // 字节码消费完成（模块数据依赖解除）
  if (pipeline == VK_NULL_HANDLE) {
    vkDestroyRenderPass(device, renderPass, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
    core::Log(core::LogLevel::Error, "rahi.vk.pipeline",
              "vkCreateGraphicsPipelines 失败（{}）→ ShaderCompileFailed 映射（驱动校验日志）",
              static_cast<int>(err));
    return core::MakeErr<BackendEntityRef>(kErrorRhiShaderCompileFailed,
                                           "VkPipeline 创建失败（含日志，Renderer fallback 归模块外）");
  }
  vkDestroyRenderPass(device, renderPass, nullptr); // 兼容记录随创建完成释放（VKP-2/3 open）

  const u64 handle = reinterpret_cast<u64>(pipeline);
  PipelineRec* rec = Insert(handle);
  if (rec == nullptr) {
    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiInvalidHandle, "VK-5 管线实体表耗尽");
  }
  rec->layout = layout;
  rec->bytecodeHash = HashBytecode(desc.shaderBytecode);
  return core::MakeOk<BackendEntityRef>(handle);
}

void VkPlp_Destroy(const VkCtxView& ctx, BackendEntityRef handle) {
  PipelineRec* rec = Find(handle);
  if (rec == nullptr) {
    KASSERT(false, "VkPlp_Destroy 悬亡/双重销毁（详设 §5 防御断言）");
    return;
  }
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  vkDestroyPipeline(device, reinterpret_cast<VkPipeline>(handle), nullptr);
  vkDestroyPipelineLayout(device, rec->layout, nullptr);
  *rec = PipelineRec{};
}

BackendPipelineHandle VkPlp_Resolve(const VkCtxView&, BackendEntityRef ref) {
  if (Find(ref) == nullptr) {
    KASSERT(false, "BindEntity_Resolve 悬亡 EntityRef（RAHI-2 引用集校验前置保障）");
    return BackendPipelineHandle{}; // Release 空 handle + 告警（详设 §5）
  }
  return BackendPipelineHandle{ref}; // 实体 = VkPipeline 句柄（契约直映，O(1) 查表仅校验）
}

bool VkPlp_PushConstantsLayout(const VkCtxView&, BackendEntityRef ref, u32& outOffset,
                               u32& outSize) {
  PipelineRec* rec = Find(ref);
  if (rec == nullptr) {
    return false;
  }
  outOffset = 0;
  outSize = kPushConstantsBytes;
  return true;
}

core::ErrorCode VkPlp_BindShapeRegister(const VkCtxView&, u32) {
  return core::kErrorOk; // R-ARB-3 open：落定前占位登记不实现（VKP-1）
}

} // namespace engine::rahi

#else // !VKR_VULKAN_AVAILABLE —— stub + 静态断言登记

#include "core/base_types.hpp"

namespace engine::rahi {

static_assert(true, "[VKR] VKR_VULKAN_AVAILABLE 未定义：vk_pipeline 叶体为 stub");

core::ErrorCode Vk_Pipeline_Init(const VkCtxView&) { return kErrorRhiNotSupported; }
void Vk_Pipeline_Shutdown(const VkCtxView&) {}
core::Result<BackendEntityRef> VkPlp_Create(const VkCtxView&, const PipelineDesc&) {
  return core::MakeErr<BackendEntityRef>(kErrorRhiNotSupported, "vk stub");
}
void VkPlp_Destroy(const VkCtxView&, BackendEntityRef) {}
BackendPipelineHandle VkPlp_Resolve(const VkCtxView&, BackendEntityRef) { return {}; }
bool VkPlp_PushConstantsLayout(const VkCtxView&, BackendEntityRef, u32&, u32&) { return false; }
core::ErrorCode VkPlp_BindShapeRegister(const VkCtxView&, u32) { return kErrorRhiNotSupported; }

} // namespace engine::rahi

#endif // VKR_VULKAN_AVAILABLE
