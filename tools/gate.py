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


def _leaf_impl_sources(lid, graph):
    """本叶实现文件（非 header-only），复用 pipeline_runner._impl_files 口径。"""
    conf_layout = graph.get("layout") or {}
    conf = dict(conf_layout.get("default") or {})
    conf.update((conf_layout.get("overrides") or {}).get(lid.split("/")[0], {}) or {})
    if conf.get("header_only"):
        return []
    module, short = lid.split("/")[0], lid.split("/")[-1]
    impl_dir = (conf.get("impl_dir") or f"src/{module}").replace("{module}", module)
    single = f"{impl_dir}/{short}.cpp"
    if os.path.exists(os.path.join(ROOT, single)):
        return [single]
    subdir = os.path.join(ROOT, impl_dir, short)
    if os.path.isdir(subdir):
        return [f"{impl_dir}/{short}/{n}" for n in sorted(os.listdir(subdir))
                if n.endswith(".cpp")]
    sys.exit(f"[错误] 实现产物缺失：{single} 或 {impl_dir}/{short}/")


def _link_sources(lid, graph):
    """链接闭包：本叶 + 全部依赖叶（递归）的公共头不需要，收非 header-only 实现。"""
    leaves = {lf["id"]: lf for lf in graph["leaves"]}
    seen, order = set(), []
    stack = [lid]
    while stack:
        cur = stack.pop()
        if cur in seen:
            continue
        seen.add(cur)
        order.append(cur)
        stack.extend(leaves[cur]["deps"])
    out = []
    for l in order:
        out += _leaf_impl_sources(l, graph)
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
    cmd = ["zsh", os.path.join(ROOT, "tools", "run_test.sh"), binary] + extra_args
    p = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
    out = p.stdout.strip().splitlines()
    print(f"== [{tag}] exit={p.returncode}")
    print("\n".join(out[-12:]))
    return p.returncode == 0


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
        sys.exit(f"[错误] 测试文件缺失：{test_file}")

    sources = ["tests/third_party/catch_amalgamated.cpp", test_file] + _link_sources(lid, graph)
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
        with ThreadPoolExecutor(max_workers=3) as pool:
            futures = [pool.submit(_run, t, b, a) for t, b, a in runs]
            if os.path.exists(trap_bin):
                futures.append(pool.submit(
                    subprocess.run,
                    ["python3", "tools/run_trap_tests.py", short, "--", "--order", "decl"],
                    capture_output=True, text=True, cwd=ROOT))
            for f in futures:
                r = f.result()
                if isinstance(r, subprocess.CompletedProcess):
                    print("== [TRAP] run_trap_tests：")
                    print(r.stdout.strip()[-800:] or "(无输出)")
                    ok = ok and r.returncode == 0
                else:
                    ok = ok and r
    print("== 全闸门：通过" if ok else "== 闸门：存在失败")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
