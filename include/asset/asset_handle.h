// =============================================================================
// Asset/asset_handle（公共契约头）：AssetHandle<T> 句柄别名 + 用法契约
// 详设路径：docs/asset/asset_module_detailed_design.md §2.1（v1-frozen，逐字承接）
// 共享起点注记：本头为 Asset 模块公共门面的最小共享起点（scene-B 簇编译解锁先行
//           落位，防结构死锁），非完整门面——增量扩展（注册面/生命周期面等）随
//           asset-E facade 叶在此头上 v1-evolving 演进；后续变更须主会话批准
//           （codec.hpp 接口冻结纪律先例）。
// 上游依赖：Core（base_types：Handle<T> 弱票据复用——Owner = Asset 注册表，
//           core::HandleTable<T> 为 Owner 模块内部专用工具，本头不触）。
// 线程：句柄本身为 trivially-copyable 值语义票据，[Any] 可传递缓存；解引用/查询
//       语义见各 API 签名处 THR-R01 标注（落位 asset.h）。
// =============================================================================
#pragma once

#include "core/base_types.hpp"

namespace engine::asset {

// ---- §2.1 句柄（v1-frozen）---------------------------------------------------
// AssetHandle<T> = core::Handle<T>（8 bytes / align 4 / trivially copyable，
// index + generation 代际字段——MEM-R04）。Owner = Asset 注册表。
// 用法契约（Asset 详设 §2.1 v1-frozen）：
//   ① 句柄可长期缓存（弱票据语义，跨帧持有合法）；
//   ② 解引用/查询必须经注册表代际校验（悬垂票据判定 = generation 不匹配）；
//   ③ 热重载不改变句柄——只换内容版本（ASSET-R05）。
template <typename T>
using AssetHandle = core::Handle<T>;

} // namespace engine::asset
