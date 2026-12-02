// =============================================================================
// App/APP-1 平台入口薄壳 —— Android 入口（main_android.cpp，分平台编译单元）
// 详设路径：docs/app/platform_entry_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 消费面（app/config_source.hpp BuildEngineConfig [装配前主线程] /
//           app/engine_main.h EngineMain [Game]，全文唯一调用点集 = 本目录）/ §4
//           五步时序 / §5 失败表；rules/engine_rules.yaml（DEP-R03 平台宏白名单
//           src/app/platform_entry/ 单目录 + APP-DEP-R03-1 分平台编译单元写法约束 /
//           THR-R01 线程标注 / MEM-R01 / X03/X12 RAHI 符号禁触）
// DEP-R03 写法约束：本文件由构建系统仅在 Android 目标选择性编译，源码零平台宏
//           （本目录零平台条件编译宏，全目录扫描断言口径）。
// 线程：入口函数 [平台主线程]；生命周期回调 [平台回调线程] → 一律入队后立即返回
//           （详设 §2 防重入口径；≤16ms 有界约束的兑现与消费处置均归 APP-4）。
// ABI 档位：入口签名 v1-evolving（详设 §2——平台差异随平台不冻结）；行为语义
//           v1-frozen（参数透传 + 事件只入队）。
// 边界（详设 §1.2）：零决策、零语义解释、零分支逻辑蔓延；ExitCode {0,1,3} 语义
//           定义归 APP-3，本叶原样透传 OS；不注册 atexit、不持静态缓存（静态
//           析构序教训先例：含排空析构面的模块构造先于 bus 类静态——本叶零静态
//           状态，退出期无析构序敏感面，天然规避）；本叶零触盘调用（core.platform
//           FileSystem [IO] DEBUG 线程断言面不适用——无任何 FileSystem 符号引用）。
// 口径登记（非契约变更，逐条随交付报告归档）：
//   1. argv 视图打包 = O(argc) 一次遍历（详设 §6 复杂度行"无循环"口径指事件转发
//      与稳态路径；启动一次性打包在 §6 入口 ≤5ms 预算内）；
//   2. 视图数组以 std::vector 承载（string_view 零数据复制，仅指针打包；MEM-R01
//      无 raw 分配命中；与 config_source 装配前窗口容器承载同构——装配前窗口
//      Core 分配器未就绪，引擎 allocator 绑定不适用）；
//   3. manifestPath 缺省不注入（清单路径来源 = 打包布局约定，schema 权威归打包
//      工具链 AP-ARB-3；薄壳零决策，详设 §1.2 不做配置语义解释）；
//   4. 原生入口形态 = APP-1-T2 未决议题（候选 A NativeActivity 纯 C 入口 vs
//      候选 B Java 桥接文件归打包仓，M7 移动端接入前裁决——详设 §9）；v1 以
//      main 直入承载详设 §4 ①口径（签名 v1-evolving 档位），T2 裁决后替换；
//      Intent extras 映射规则 = internal 文档化约定（详设 §7，无兼容承诺），
//      v1 未启用。
//   5. 生命周期转发接线（AppSuspended/AppResumed/WindowCloseRequested → Core
//      平台原语 EnqueuePlatformLifecycleEvent 入队后立即返回）待 Core 增补承载
//      符号（现行 core/platform.hpp 无该符号——缺陷候选已登记主会话）与回调
//      桥接（随 T2 裁决/M7）落定后于本文件补转发点；本叶只透传不解释（详设 §2）。
// =============================================================================

#include "app/config_source.hpp"
#include "app/engine_main.h"

#include <cstdio>
#include <string_view>
#include <vector>

// 详设 §4 五步时序（①~⑤）；每平台入口 ≤40 行硬约束（split_L1 §3）。
int main(int argc, char* argv[]) {
    // ② 平台参数收集：argv 原样打包为只读视图（不复制字符串数据，不解释）。
    std::vector<std::string_view> rawArgs;
    rawArgs.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        rawArgs.emplace_back(argv[i]);
    }

    // ③ APP-2 归并 + 初检（[装配前主线程]）；失败 → 平台原生输出 + 失败码退出
    //    （详设 §5 行 1：等价 ExitCode=3 透传语义，取 APP-3 具名常量）。
    const engine::core::Result<engine::app::EngineConfig> built =
        engine::app::BuildEngineConfig(rawArgs);
    if (built.IsErr()) {
        std::fprintf(stderr, "platform_entry: BuildEngineConfig failed (code=0x%08x)\n",
                     static_cast<unsigned>(built.error));
        return engine::app::kExitInitFailed;
    }

    // ④ APP-3 EngineMain 唯一调用点（[Game]，阻塞至装配→主循环→逆序关停全程结束）。
    const engine::app::ExitCode exitCode = engine::app::EngineMain(built.value);

    // ⑤ 返回值透传 OS（语义定义归 APP-3，本叶零解释）。
    return exitCode;
}
