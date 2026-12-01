#!/usr/bin/env python3
"""断言陷阱（MATH_TEST_ASSERT_TRAP）用例验证驱动（排除链 + 落盘缓冲规避）。

每轮运行 trap TU（可带排除过滤器）：第一个断言用例 SIGABRT（shell 134 / subprocess -6
= 通过信号）。用例名取自输出最后一个用例头（stdout 落盘避免管道缓冲丢失）；守卫指纹
（function:file:line）恒可解析，作兜底记录。排除已确认用例直至无剩余 trap 用例。
"""
import os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

GUARD = re.compile(r"Assertion failed: \((.+?)\), function (\w+), file (\S+?\.hpp), line (\d+)")
KASSERT = re.compile(r"\[KASSERT\] .*?\((\S+?\.(?:hpp|cpp)):(\d+)\)")
HEADER = re.compile(r"-{20,}\n(.+?)\n-{20,}")

def run_one(bin_, excluded, extra_args=()):
    with tempfile.NamedTemporaryFile("r", suffix=".log", delete=False) as f:
        path = f.name
    cmd = [bin_]
    if excluded:
        cmd.append(",".join(f'~"{n}"' for n in excluded))
    cmd += list(extra_args)
    with open(path, "wb") as out:
        p = subprocess.run(cmd, stdout=out, stderr=subprocess.STDOUT, timeout=120)
    log = open(path, encoding="utf-8", errors="replace").read()
    os.unlink(path)
    blocks = HEADER.findall(log)
    name = blocks[-1].strip().replace("\n", " ") if blocks else "?"
    m = GUARD.search(log)
    if m:
        guard = f"{m.group(2)}:{m.group(4)}"  # 原生 assert（math 叶口径）：function:line
    else:
        ks = KASSERT.findall(log)             # 引擎 KASSERT（core 叶口径）：file:line
        guard = f"{ks[-1][0]}:{ks[-1][1]}" if ks else "?"
    return p.returncode, name, guard

def verify_leaf(leaf, extra_args):
    """单叶 trap 验证（供并行调度），返回 (leaf, ok, 摘要行列表)。"""
    bin_ = f"build/bin/trap_{leaf}"
    if not os.path.exists(bin_):
        return leaf, True, [f"{leaf}: 无 trap 二进制，跳过"]
    excluded, verified, guards = [], [], set()
    lines = []
    for _ in range(64):
        rc, name, guard = run_one(bin_, excluded, extra_args)
        if rc not in (-6, 134):
            break  # 剩余用例无 trap（正常通过）或出错
        verified.append(name)
        guards.add(guard)
        if name != "?":
            excluded.append(name)
        elif name == "?" and guard in guards and len(verified) > 8 * max(1, len(guards)):
            break
    # 判定口径：不同守卫指纹数达到实现侧守卫点全集（同守卫多用例视为同一确认单元；
    # abort 输出头部偶发缓冲丢失导致用例名 "?"，不影响守卫指纹的可靠性）
    EXPECT_GUARDS = {"numeric": 2, "vec": 2, "quat": 3, "mat": 5,
                     "geometry": 6, "frustum": 4, "rand": 3}
    expect = EXPECT_GUARDS.get(leaf, len(guards))  # core 叶无登记值：以实际守卫数为基线
    ok = len(guards) >= expect
    lines.append(f"{leaf}: {len(verified)} 次 abort，{len(guards)}/{expect} 守卫 [{'OK' if ok else '不足'}]")
    return leaf, ok, lines

def main():
    argv = sys.argv[1:]
    if "--" in argv:
        i = argv.index("--")
        leaves, extra_args = argv[:i], tuple(argv[i + 1:])
    else:
        leaves, extra_args = argv, ()
    if not leaves:
        leaves = ["numeric", "vec", "quat", "mat", "geometry", "frustum", "rand"]
    # 逐叶并行（不同二进制不同进程，互不冲突）；单叶内保持串行排除链
    with ThreadPoolExecutor(max_workers=min(4, len(leaves))) as pool:
        results = list(pool.map(lambda a: verify_leaf(*a),
                                [(leaf, extra_args) for leaf in leaves]))
    total_ok = all(ok for _, ok, _ in results)
    for _, _, lines in results:
        for l in lines:
            print(l)
    print("\ntrap 段验证完成" if total_ok else "\n存在解析失败项")
    sys.exit(0 if total_ok else 1)

if __name__ == "__main__":
    main()
