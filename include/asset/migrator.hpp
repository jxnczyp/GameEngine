// =============================================================================
// Asset/migrator 叶（AS-7 迁移器链）：模块内消费面头
// 详设路径：docs/asset/migrator_detailed_design.md（v1.0，评审通过+冻结落卷
//           2026-11-29 批次 3，含仲裁 W-A1/W-A2 决议落地；
//           sha256 前 16 位 05dcb7ffafa78eed，派发包逐字内联）
// 契约锚点：asset 模块详设 §2.9 全部（RegisterMigrator 语义/失败终态逐字）/
//           §7 版本兼容策略（A-ARB-5 方案 B——迁移器为正式实现项，非预留接口位）/
//           §5 版本不匹配行 / §8 版本迁移行；宪法 Core §7 统一迁移器规则 /
//           API-R04（不静默降级/不回退）/ THR-R04（[IO] 纯数据变换）。
// 职责边界：迁移器注册表落库 + 链式执行引擎（vN→vN+1 逐级不跳步、整链幂等）+
//           MigratorMissing/MigrationFailed 两类失败终态产出 + 内置迁移器实现位。
//           对外注册 API 签名唯一定义点 = AS-11 asset.h（RegisterMigrator，
//           本头零重复）；schema 布局/版本常量唯一来源 = AS-9（承载于
//           asset/persistence.hpp，D1 注记）。
// 允许依赖：AS-9（仅 schema 布局契约面）、Core（缓冲/FrameArena/错误码语义）。
// 禁止依赖：Renderer/ECS/Scene/Physics/Editor/App/Streaming 一切符号；
//           RAHI/GPU 一切触碰（纯数据变换红线）；AS-2/AS-3 私有头；
//           Scene 迁移器注册表符号（双模块各自自有——split_L1 禁令）。
// 线程：MigratorInit/注册落库 [Game]（初始化期单写者，冻结后重注册拒绝）；
//       RunMigrationChain [IO]（THR-R04 纯数据变换，禁触 GPU/句柄/文件）；
//       QueryChainComplete/ChainCovered [Any]（冻结后注册表只读，acquire/release
//       冻结栅栏承接 TSAN 并发只读安全——详设 §8 并发用例）。
// 所有权：注册表归本叶（Tag=Asset），进程级存续（对齐 Scene S-5b 口径）；
//         MigratorFn 指针生命周期 = 注册方保证 Init→Shutdown 存活；blob 入参
//         所有权归调用链（移交入本叶），返回值一次性移交；Err 路径入参缓冲
//         由本叶释放（防泄漏，调用方以 error 判定终态）。
// 【承载偏差登记（编码期具象化，逐条登记于交付报告，非契约语义变更）】
//   D1 schema 布局/vCurrent 消费落位：详设 §1.3/§7 命名 asset_formats.h 为唯一
//      来源（M-4 方案 A 常量口径）——本冻结批次按 persistence 叶 D1 先例物理
//      承载于 asset/persistence.hpp（schemaId/vCurrent/子格式布局同源单点），
//      本头 include 承接；独立 asset_formats.h 拆分待主会话裁决。
//   D2 生命周期编排面具象化（详设 §4 时序行具名，伪签名无 C++ 形态）：§2 契约
//      四函数无实例参数 → 注册表以进程级叶内单例承载（"注册表随 Init 建 /
//      进程级存续"逐字，对齐 Scene S-5b）；MigratorInit（构造→内置落库→链
//      自检 Warn→冻结）与 MigratorShutdown（进程级关停释放，幂等）为 §4
//      初始化/销毁两行的编排承接位，由 AS-11 调用；非新增契约能力。
//   D3 scratch 承载形态：冻结 RunMigrationChain 签名无 scratch 形参（详设 §2
//      逐字）而 §3 约定"scratch FrameArena 由 AS-3 提供"——本实现按逐次链调用
//      内建局部 FrameArena 承接（kScratchBytes 容量，溢出经 Core C-ARB-2 降级
//      GeneralHeap 路径吸收；§5"scratch 耗尽→MigrationFailed"行在 FrameArena
//      溢出设计下不可达，保留为契约语义）；禁跨任务持有口径由逐次调用生命周期
//      满足。AS-3 后续若以显式形参下发 scratch，属冻结签名变更，走主会话。
//   D4 注册拒绝错误码：详设 §5"注册拒绝（具名失败）"未指定码值——按主会话
//      裁定注记（0x0005 段禁自拟撞号），复用 Core 通用段镜像
//      kErrorAssetInvalidParam（persistence.hpp 同名先例），零新码。
//   D5 内置迁移器落库形态：A-ARB-5 方案 B 正式实现位——schema v1 各格式
//      vCurrent==1（persistence.hpp 逐字），无 fromVer→fromVer+1 合法级可落，
//      内置集当前为空表（实现骨架随 AS-9 版本级演进逐级填充，v1→v3 合成用例
//      走外部注册路径，详设 §8 集成行）。
// =============================================================================
#pragma once

#include "asset/persistence.hpp"
#include "core/base_types.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"

#include <span>

namespace engine::asset {

// ---- MigratorFn（详设 §2 逐字；v1-evolving，M-3 方案 A 随落地评估）------------
// [IO] 纯数据变换函数指针：禁触 GPU/句柄/文件/全局可变态（§8 合规扫描红线）；
// input 只读借用（调用期内有效）；scratch 为 [IO] 线程绑定 FrameArena（禁止跨
// 任务持有）；输出 Tag=Asset OwnedBuffer 一次性移交；单级迁移必须幂等（同输入
// 重复应用结果逐字节一致——整链幂等的前提）。
using MigratorFn = core::Result<core::OwnedBuffer> (*)(std::span<const core::u8> input,
                                                       core::FrameArena& scratch);

// ---- 错误码镜像常量（权威值序 = Core §7 分段登记表 + 详设 §2 逐字；scene_errors.h
//      唯一定义点模式先例——AS-11 asset_errors.h 落位后本组降级 include 承接；
//      错误码零私增，注册拒绝复用 Core 通用段镜像【D4】）--------------------------
inline constexpr core::ErrorCode kErrorAssetMigratorMissing = 0x0005'0007; // 链缺失（跳级缺中间级/末级缺同码，message 区分位置）
inline constexpr core::ErrorCode kErrorAssetMigrationFailed = 0x0005'0008; // 链完整执行失败（结构非法/变换非法）
// 注册拒绝（跳级/toVer 超 vCurrent/冻结后重注册/空 fn/未知 schemaId）与 OOM：
// 复用 persistence.hpp 镜像常量 kErrorAssetInvalidParam = 0x0001'0002 /
// kErrorAssetOutOfMemory = 0x0001'0001（Core 通用段，零新码【D4】）。

// ---- 生命周期编排（§4 时序行具象化【D2】；AS-11 调用面）------------------------

// [Game] 初始化编排（详设 §4 逐字序列）：注册表构造 → 内置迁移器落库（.ktex/
// .kmesh/.kmat/.kanim 各已实现版本级——A-ARB-5 方案 B 正式实现项【D5】）→
// 链完整性自检（ChainCovered 全集扫描，缺口 = 启动期警告日志，非失败）→ 冻结
// （冻结后重注册拒绝：DEBUG 断言 + RELEASE 具名拒绝，详设 §2.9"初始化期"口径）。
// 幂等（重复调用 no-op）。
void MigratorInit();

// [Game] 进程级关停释放（详设 §4 销毁行：注册表随进程关停释放；指针存活期由
// 注册方契约覆盖）。幂等；调用后注册表回未初始化态（支持测试期重建）。
void MigratorShutdown() noexcept;

// ---- 注册落库（AS-11 RegisterMigrator 下发面；详设 §2 签名逐字）----------------
// [Game]（初始化期）：幂等覆盖同 (schemaId, fromVer) 旧项（详设 §2.9 逐字）；
// toVer != fromVer+1 → 注册拒绝（不跳步的结构保证）；toVer 超 vCurrent（含
// fromVer ≥ vCurrent / 未知 schemaId）→ 拒绝；fn == nullptr → 拒绝。
// 成功返回 kErrorOk；拒绝返回 kErrorAssetInvalidParam；落库分配失败返回
// kErrorAssetOutOfMemory（原表不变）。
[[nodiscard]] core::ErrorCode RegisterMigratorStorage(core::u32 schema_id, core::u32 from_ver,
                                                      core::u32 to_ver, MigratorFn fn);

// ---- 链执行（AS-3 解码前 [IO] 调用位；详设 §2 签名逐字）------------------------
// [IO]：逐级 vN→vN+1（不跳步，结构保证——注册期相邻级校验 + 执行期逐级查找）；
// 整链幂等（对同一输入重复应用整链结果逐字节一致）；任一相邻级未注册 →
// Err(kErrorAssetMigratorMissing)；链完整但执行失败（结构校验不通过/变换非法）→
// Err(kErrorAssetMigrationFailed)；fromVer==vCurrent → 直通返回原 blob（零拷贝
// 语义，重复加载不二次迁移的执行位）。blob 所有权移交入本叶：Ok 返回迁移终态
// 缓冲；Err 路径入参缓冲由本叶释放。scratch 为逐次调用内建 FrameArena【D3】。
[[nodiscard]] core::Result<core::OwnedBuffer> RunMigrationChain(core::u32 schema_id,
                                                                core::u32 from_ver,
                                                                core::OwnedBuffer blob);

// ---- 诊断面（详设 §2；启动期自检/面板可视化链缺口）------------------------------
// [Any] 判定 (schemaId, fromVer)→(schemaId, toVer) 逐级链是否完整注册（空区间
// fromVer==toVer 恒真，但 toVer 超 vCurrent / 未知 schemaId → false）。
[[nodiscard]] bool QueryChainComplete(core::u32 schema_id, core::u32 from_ver, core::u32 to_ver);

// ---- AS-3 快速判定位（详设 §2；缺省直达失败路径）--------------------------------
// [Any] O(1)（链完整性缓存位图——注册期一次性推导，运行期零推导查询，详设 §3）；
// fromVer==vCurrent → true（直通语义）；未知 schemaId / fromVer 超 vCurrent /
// 链缺口 → false。
[[nodiscard]] bool ChainCovered(core::u32 schema_id, core::u32 from_ver) noexcept;

} // namespace engine::asset
