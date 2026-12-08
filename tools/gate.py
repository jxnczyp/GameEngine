#!/usr/bin/env python3
"""两档测试闸门（2026-11-30 v1.10 测试提速口径）。

快闸门（返修循环用，单态成本）:
    python3 tools/gate.py fast <leaf_id> [-- 额外 Catch2 参数]
      仅编译 DEBUG 态 → run_test.sh 整进程实跑（默认 --order decl）。
      bug 绝大多数 DEBUG 态即可暴露；返修轮只付单份成本。

全闸门（快闸门绿后收官用）:
    python3 tools/gate.py full <leaf_id> [-- 额外 Catch2 参数]
      DEBUG + RELEASE + trap + NOEX 四态**并行编译**（互不依赖）→
      DEBUG/RELEASE/NOEX 二进制**并行实跑** + trap 逐叶验证。
      RELEASE 口径 -DNDEBUG；trap 宏从测试文件头自动探测（*_TEST_ASSERT_TRAP）；
      NOEX 口径 -fno-exceptions（异常构建编译矩阵【M6-ARB-20261201 方案 A】，
      CI 门禁前置——防 throw/catch 违禁引入， Catch2 amalgamated 已验证兼容）。

源码闭包自动推导（与 pipeline_runner._impl_files 同口径）：本叶公共头 +
实现文件（单文件 src/{module}/{leaf}.cpp 或子目录 src/{module}/{leaf}/），
再按 leaf_graph.yaml deps 闭包并集依赖叶实现（供全链链接）。
安装 ccache 后自动包装编译器（返修轮增量编译提速）。
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pipeline_runner as pr

ROOT = pr.ROOT
COMPILER = os.environ.get("CXX", "clang++")
BASE_FLAGS = ["-std=c++20", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-pthread"]
INCLUDES = ["-Iinclude", "-Itests/third_party"]
DEFAULT_RUN_ARGS = ["--order", "decl"]
TRAP_RE = re.compile(r"defined\((\w+_TEST_ASSERT_TRAP)\)")


def _compiler():
    """ccache 可用则包装编译器（返回编译命令前缀）。"""
    if shutil.which("ccache"):
        return ["ccache", COMPILER]
    return [COMPILER]


def _leaf_impl_sources(lid, graph, strict=True):
    """本叶实现文件（非 header-only），复用 pipeline_runner._impl_files 口径。

    strict=False 用于模块级并入面：上游模块（如 profiler/asset）尚未实现时跳过
    而非报错——缺符号由链接期响亮失败兜底，闸门不代拦截上游实现进度。

    推导顺序：①单文件 src/{module}/{short}.cpp；②目录 src/{module}/{short}/*.cpp；
    ③递归 glob src/{module}/**/{short}*.cpp（特殊子目录布局，如 rahi 后端
    src/rahi/backends/{null,vk}/）；④叶登记显式 impl_extra 清单（模块内跨目录
    额外 TU，如 asset/decoders 的 stb loader——DEP-R08 目录边界叶外 TU）。
    """
    conf_layout = graph.get("layout") or {}
    conf = dict(conf_layout.get("default") or {})
    conf.update((conf_layout.get("overrides") or {}).get(lid.split("/")[0], {}) or {})
    if conf.get("header_only"):
        return []
    module, short = lid.split("/")[0], lid.split("/")[-1]
    impl_dir = (conf.get("impl_dir") or f"src/{module}").replace("{module}", module)
    leaf_entry = next((lf for lf in graph["leaves"] if lf["id"] == lid), {})
    single = f"{impl_dir}/{short}.cpp"
    if os.path.exists(os.path.join(ROOT, single)):
        files = [single]
    else:
        subdir = os.path.join(ROOT, impl_dir, short)
        if os.path.isdir(subdir):
            files = [f"{impl_dir}/{short}/{n}" for n in sorted(os.listdir(subdir))
                     if n.endswith(".cpp")]
        else:
            import glob as _glob
            cands = sorted(_glob.glob(os.path.join(ROOT, "src", module, "**", f"{short}*.cpp"), recursive=True))
            files = [os.path.relpath(c, ROOT) for c in cands]
            if not files:
                if not strict:
                    files = []
                else:
                    sys.exit(f"[错误] 实现产物缺失：{single} / {impl_dir}/{short}/ 或 src/{module}/**/{short}*.cpp")
    extra = leaf_entry.get("impl_extra") or []
    for e in extra:
        if os.path.exists(os.path.join(ROOT, e)):
            files.append(e)
        elif strict:
            sys.exit(f"[错误] impl_extra 产物缺失：{e}（叶 {lid}）")
    return files


def _link_sources(lid, graph):
    """链接闭包：本叶 + 叶级 deps 递归 + 模块级依赖（module_edges）各模块全部登记叶。

    叶级 deps 只登记模块内依赖；模块级依赖面（如 scene/codec 仅 Core/Math）不在叶
    deps 内——闭包漏链会在链接期缺 core/ecs 等基础符号（#M10 scene-B full 实测：
    core::LogWrite/MemAlloc/MemFree 未定义）。并入依赖模块全部登记叶后由链接器
    裁剪未引用目标文件，语义等价于该模块级依赖面的全量供给。
    """
    leaves = {lf["id"]: lf for lf in graph["leaves"]}
    mod_deps = (graph.get("module_edges") or {}).get(lid.split("/")[0]) or []
    own_mod = lid.split("/")[0]
    out = []
    # 模块级依赖（module_edges）：已拆分模块 → 全部登记叶入闭包（宽松，未实现跳过）；
    # 未拆分模块（如 ecs：无叶登记，src/ecs/*.cpp 平铺）→ 整目录收编平铺实现，
    # 与既有手动编译链（src/ecs/*.cpp 全量）一致。
    for m in mod_deps:
        mod_leaves = [lfid for lfid in leaves if lfid.split("/")[0] == m]
        if mod_leaves:
            continue  # 入闭包递归（下方 stack）
        d = os.path.join(ROOT, "src", m)
        if m != own_mod and os.path.isdir(d):
            out.extend(f"src/{m}/{n}" for n in sorted(os.listdir(d))
                       if n.endswith(".cpp") and os.path.isfile(os.path.join(d, n)))
    seen, order = set(), []
    strict_map = {}
    stack = [(lid, True)]            # (leaf_id, strict)：本叶及叶级 deps 严格；
    for m in mod_deps:               # 模块级并入面宽松（上游未实现跳过）。
        stack.extend((lfid, False) for lfid in leaves if lfid.split("/")[0] == m)
    while stack:
        cur, strict = stack.pop()
        if cur in seen:
            strict_map[cur] = strict_map[cur] or strict
            continue
        seen.add(cur)
        strict_map[cur] = strict
        order.append(cur)
        lf = leaves.get(cur)
        if lf:
            stack.extend((d, strict) for d in lf["deps"])
    for l in order:
        out += _leaf_impl_sources(l, graph, strict=strict_map[l])
    return out


def _trap_macros(test_file):
    """从测试文件探测 trap 宏（*_TEST_ASSERT_TRAP）。"""
    text = open(test_file, encoding="utf-8").read()
    macros = list(dict.fromkeys(TRAP_RE.findall(text)))
    return [f"-D{m}" for m in macros]


def _compile(tag, out, extra_flags, sources, log_path):
    cmd = _compiler() + BASE_FLAGS + extra_flags + INCLUDES + sources + ["-o", out]
    with open(log_path, "wb") as f:
        p = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT)
    if p.returncode != 0:
        err = open(log_path, encoding="utf-8", errors="replace").read()
        print(f"== [{tag}] 编译失败（exit={p.returncode}），完整日志 {log_path}")
        print("\n".join(err.splitlines()[-30:]))
        return False
    print(f"== [{tag}] 编译通过 → {out}")
    return True


def _run(tag, binary, extra_args):
    # 主会话直修（gate，2026-12-02）：宿主执行环境存在非确定性进程终止干扰
    # （实证：同一二进制同种子同过滤器确定性内容，rc 在 0/137/139 间随机，被杀
    # 进程无断言输出、无系统日志痕迹、与编译态/前台后台/DEBUG-RELEASE/过滤面
    # 无关；单用例 13 断言固定种子连跑仍 ~50% 被杀）——exit 137（SIGKILL）与
    # 139（SIGSEGV，同环境偶发）视为环境抖动，同口径重试至多 2 次；内容性失败
    # （rc=1 断言失败等）照常判负，闸门诚实性不破。确定性内容缺陷在 3 次内
    # 仍会稳定复现判负。
    cmd = ["zsh", os.path.join(ROOT, "tools", "run_test.sh"), binary] + extra_args
    for attempt in range(1, 4):
        p = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
        out = p.stdout.strip().splitlines()
        if attempt > 1:
            print(f"== [{tag}] 重试第 {attempt - 1} 次（重试后 exit={p.returncode}）")
        print(f"== [{tag}] exit={p.returncode}")
        print("\n".join(out[-12:]))
        if p.returncode not in (137, 139):
            return p.returncode == 0
    return False


def main():
    argv = sys.argv[1:]
    if not argv or argv[0] not in ("fast", "full") or len(argv) < 2:
        sys.exit(__doc__)
    mode, lid = argv[0], argv[1]
    extra = argv[argv.index("--") + 1:] if "--" in argv else list(DEFAULT_RUN_ARGS)

    module, short = lid.split("/")[0], lid.split("/")[-1]
    graph = pr.load_graph()
    if lid not in {lf["id"] for lf in graph["leaves"]}:
        sys.exit(f"[错误] 未知叶 {lid}（leaf_graph.yaml 未登记）")
    test_file = f"tests/{module}/test_{short}.cpp"
    if not os.path.exists(os.path.join(ROOT, test_file)):
        # 兼容带模块前缀命名（如 scene/hierarchy → test_scene_hierarchy.cpp）：
        # 精确名缺失时按 test_*{short}*.cpp 模糊匹配取唯一/字典序首个。
        import glob as _glob
        cands = sorted(_glob.glob(os.path.join(ROOT, "tests", module, f"test_*{short}*.cpp")))
        if not cands:
            sys.exit(f"[错误] 测试文件缺失：{test_file}")
        test_file = os.path.relpath(cands[0], ROOT)

    # 主会话直修（gate，2026-12-02）：逐叶源排除——test TU 携带替身真值时，
    # module_edges 闭包并入的真值 TU 会撞重定义（先例：asset/gpu_assembly 的
    # RAHI EnqueueUpload 替身 × src/rahi/upload.cpp）。按前缀排除登记。
    sources = ["tests/third_party/catch_amalgamated.cpp", test_file] + _link_sources(lid, graph)
    seen_src, uniq = set(), []  # 主会话直修（2026-12-03）：TU 文件级去重——叶间 impl_extra 交叉（rahi/device 闭包补全层 TU）与其他叶自身源重复 → duplicate symbols
    for s in sources:
        if s not in seen_src:
            seen_src.add(s)
            uniq.append(s)
    sources = uniq
    LEAF_SOURCE_EXCLUDES = {
        "asset/gpu_assembly": ("src/rahi/",),  # RAHI 消费面替身承接（test_gpu_assembly.cpp 头注排除口径）
        "scene/facade": ("src/rahi/",),  # 同上（主会话直修 2026-12-02：SF-1 真实面并入 gpu_assembly.cpp → 替身在 test_facade.cpp）
        "app/platform_entry": ("src/app/",),  # 主会话直修 2026-12-02：纯源扫描+契约头锚测试（无链接 TU 消费面），簇推导并入 assembler.cpp → EngineMain→RunMainLoop 缺位（app-B 未派发预期项）；本叶测试闭包仅需 catch+测试 TU
    }
    excludes = LEAF_SOURCE_EXCLUDES.get(lid, ())
    if excludes:
        sources = [s for s in sources if not any(s.startswith(p) for p in excludes)]
        print("== 源排除（替身撞点）：%s" % lid)
    os.makedirs(os.path.join(ROOT, "build", "bin"), exist_ok=True)
    os.makedirs(os.path.join(ROOT, "build", "bin_rel"), exist_ok=True)
    os.makedirs(os.path.join(ROOT, "build", "bin_noex"), exist_ok=True)

    jobs = []
    if mode == "fast":
        jobs.append(("DEBUG", "build/bin/test_%s" % short, [],
                     "build/err_%s_dbg.txt" % short))
    else:
        jobs.append(("DEBUG", "build/bin/test_%s" % short, [],
                     "build/err_%s_dbg.txt" % short))
        jobs.append(("RELEASE", "build/bin_rel/test_%s" % short, ["-DNDEBUG"],
                     "build/err_%s_rel.txt" % short))
        # NOEX：异常构建编译矩阵（M6-ARB-20261201 方案 A，CI 门禁前置）
        jobs.append(("NOEX", "build/bin_noex/test_%s" % short, ["-fno-exceptions"],
                     "build/err_%s_noex.txt" % short))
        traps = _trap_macros(test_file)
        if traps:
            jobs.append(("TRAP", "build/bin/trap_%s" % short, traps,
                         "build/err_%s_trap.txt" % short))
        else:
            print("== [TRAP] 测试文件未含 *_TEST_ASSERT_TRAP 段，跳过 trap 态")

    with ThreadPoolExecutor(max_workers=len(jobs)) as pool:
        results = list(pool.map(
            lambda j: _compile(j[0], j[1], j[2], sources, j[3]), jobs))

    if not all(results):
        sys.exit(1)

    ok = True
    if mode == "fast":
        ok = _run("DEBUG", f"build/bin/test_{short}", extra)
    else:
        runs = [("DEBUG", f"build/bin/test_{short}", extra),
                ("RELEASE", f"build/bin_rel/test_{short}", extra),
                ("NOEX", f"build/bin_noex/test_{short}", extra)]
        trap_bin = f"build/bin/trap_{short}"
        # 主会话直修（gate，2026-12-02）：三态实跑由并行改串行——EngineRoot =
        # exe.parent.parent，三态二进制同驻 build/ 下共享同一 build/assets 注册区；
        # 含进程级全局注册区用例（如 asset/persistence t17 万文件扫描）时并行实跑
        # 互清互写注册区形成跨进程竞态（扫描计数缺额 + NOEX 态 abort）。编译保持
        # 四态并行不回退；实跑逐态串行（trap 收尾，trap 二进制同在 build/bin 亦串行）。
        for t, b, a in runs:
            ok = _run(t, b, a) and ok
        if os.path.exists(trap_bin):
            r = subprocess.run(
                ["python3", "tools/run_trap_tests.py", short, "--", "--order", "decl"],
                capture_output=True, text=True, cwd=ROOT)
            print("== [TRAP] run_trap_tests：")
            print(r.stdout.strip()[-800:] or "(无输出)")
            ok = ok and r.returncode == 0
    print("== 全闸门：通过" if ok else "== 闸门：存在失败")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
