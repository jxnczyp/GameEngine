# 已知陷阱清单（编码/测试期前置注入）

登记口径（2026-11-30 v1.10）：math/core 各簇返修实录机械归集（源：docs/pipeline_events.jsonl
各簇 tested 条目）。消费方式：pipeline_runner.py 派发 implementer / test-writer 时
将本文件全文逐字注入提示词（附 sha256 前16位哈希守卫）。命中任意一条即按"正确做法"
编码，禁止重现同类缺陷；新增返修类别由主会话在簇收官时增补维护。

## 编码陷阱（implementer 侧）

1. **类内 static constexpr 常量在自身类型未完整处非法**（math 簇 #M1，跨 5 叶同模式）
   → 改用同名静态成员函数形式（`Vec2::Zero()`、`Mat4::Identity()` 等），语义不变。
2. **vexing parse**：`T p(args);` 被解析为函数声明（platform 簇连带 5 错误）
   → 用花括号初始化或多加一对括号。
3. **construct_at 返回指针**：调用表达式不能直接当对象使用（chan.hpp:106 先例）；
   辅助类型在 `engine::core` 下时禁写冗余 `detail::` 限定（containers DenseIterator 先例）。
4. **MemAlloc 对齐契约是 16**，不是 8（platform/binser/containers 三处同犯）。
5. **跨叶同名类型冲突**（binser/platform 双 `OwnedBuffer` → binser 改名 `BinaryBuffer`）：
   叶内类型严格用详设指定名；无指定名时加叶前缀，禁与已知叶类型重名。
6. **owned 数据指针为 const 时不可 MemFree**（BinaryReader 增 `owned_` 成员先例）。
7. **libc++ 缺 clock_cast** → 手写可移植换算；`directory_iterator` 成员访问用 `->`；
   `std::deque` 无 `remove_if` → erase-remove 惯用法。
8. **lambda 跨线程捕获**：worker/线程参数一律按值捕获，禁引用捕获悬垂
   （geometry worker 按值捕获 t 先例）。
9. **超限行数**：预估 >500 行须在拆分期申请豁免并登记，禁编码后补票（jobs 豁免先例）。

## 测试陷阱（test-writer 侧）

10. **Catch2 v3.11 默认执行序为随机序**（eventbus/platform 实测确认）：单实例
    生命周期/结构依赖声明序的用例必须 `--order decl` 运行，且把该口径写进测试文件头
    注释；每用例自持状态（用例内自建自毁，守卫类清理），禁跨用例隐式依赖。
11. **测试名/标签禁用 `&&`**（macOS clang 语义陷阱，fix_catch_and.py 机械修复先例）。
12. **超大分配压力用例**：≥2^40 字节的分配在 macOS overcommit 下会"成功"，随后
    memset 挂死（containers 4TB 先例）→ 触发失败路径用 2^45+ 量级，或改用失败
    注入而非真实分配；所有等待/轮询必须带 steady_clock 截止时间。
13. **观测 NDEBUG 防御路径**需显式 `-DKESTREL_ASSERT_LEVEL=0`（memory RELEASE 档先例）；
    RELEASE 态编译口径为 `-DNDEBUG`。
14. **压力分档**：压力/压测类用例加 `[stress]` 标签，迭代规模做成文件内常量
    `STRESS_SCALE`（调试档默认千级——并发缺陷千次级迭代即可复现），并支持
    `-DSTRESS_FULL` 切全量档；快闸门跑调试档，终局全闸门 `-DSTRESS_FULL` 跑全量。
