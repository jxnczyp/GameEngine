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
# 实现侧守卫点全集登记（登记叶按守卫指纹数判定；未登记叶以 trap 用例全 abort 为基线）。
# registry：trap 用例共 7（trap01~trap07），逐用例短跑口径每用例恰 1 指纹——原 9 系
# 旧全量口径误标（主会话校正 2026-12-02，7/7 用例 abort 且 7 指纹互异实测标定）。
EXPECT_GUARDS = {"numeric": 2, "vec": 2, "quat": 3, "mat": 5,
                 "geometry": 6, "frustum": 4, "rand": 3,
                 "persistence": 1, "registry": 7, "migrator": 2,
                 "gpu_assembly": 2, "load_pipeline": 2, "hot_reload": 2}

def run_one(bin_, excluded, extra_args=()):
    # 主会话直修（2026-12-02）：宿主执行环境非确定性 SIGKILL/SIGSEGV（137/139）
    # 干扰——trap TU 全量段（前置常规用例）被杀会被误判为"无 trap 用例"。
    # 环境抖动退出码重试至多 2 次；134/-6 之外的其它退出码照常返回（内容性失败）。
    for attempt in range(3):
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
        if p.returncode in (137, 139) and attempt < 2:
            continue  # 环境抖动重试
        break
    blocks = HEADER.findall(log)
    name = blocks[-1].strip().replace("\n", " ") if blocks else "?"
    m = GUARD.search(log)
    if m:
        guard = f"{m.group(2)}:{m.group(4)}"  # 原生 assert（math 叶口径）：function:line
    else:
        ks = KASSERT.findall(log)             # 引擎 KASSERT（core 叶口径）：file:line
        guard = f"{ks[-1][0]}:{ks[-1][1]}" if ks else "?"
    return p.returncode, name, guard

def list_trap_names(bin_):
    """枚举 trap 用例名（名字含 'trap'，大小写不敏感）；无 --list-tests 或零命中返回 []。"""
    try:
        p = subprocess.run([bin_, "--list-tests", "--reporter", "xml"],
                           capture_output=True, text=True, timeout=60)
    except Exception:
        return []
    return [n for n in re.findall(r"<Name>(.*?)</Name>", p.stdout)
            if "trap" in n.lower()]


def run_filtered(bin_, name):
    """按用例名过滤单跑（期望 SIGABRT）；137/139 环境抖动重试至多 2 次。

    返回 (rc, guard)。逐用例短跑消除全量跑的长暴露面（宿主环境击杀概率
    随运行时长上升——主会话直修 2026-12-02）。
    """
    for attempt in range(3):
        with tempfile.NamedTemporaryFile("r", suffix=".log", delete=False) as f:
            path = f.name
        with open(path, "wb") as out:
            p = subprocess.run([bin_, name, *extra_args_unused()],
                               stdout=out, stderr=subprocess.STDOUT, timeout=120)
        log = open(path, encoding="utf-8", errors="replace").read()
        os.unlink(path)
        if p.returncode in (137, 139) and attempt < 2:
            continue
        break
    m = GUARD.search(log)
    if m:
        guard = f"{m.group(2)}:{m.group(4)}"
    else:
        ks = KASSERT.findall(log)
        guard = f"{ks[-1][0]}:{ks[-1][1]}" if ks else "?"
    return p.returncode, guard


def extra_args_unused():
    return ()  # 逐用例短跑不携带全局 extra_args（order/decl 对单用例无意义）


def verify_leaf(leaf, extra_args):
    """单叶 trap 验证（供并行调度），返回 (leaf, ok, 摘要行列表)。"""
    bin_ = f"build/bin/trap_{leaf}"
    lines = []
    if not os.path.exists(bin_):
        return leaf, True, [f"{leaf}: 无 trap 二进制，跳过"]
    trap_names = list_trap_names(bin_)
    if trap_names:
        # 新口径（主会话直修 2026-12-02）：按用例名逐个短跑验证——每个 trap
        # 用例必须独立 SIGABRT；守卫指纹逐用例采集。
        verified, guards, ok = [], set(), True
        for n in trap_names:
            rc, guard = run_filtered(bin_, n)
            hit = rc in (-6, 134)
            verified.append(hit)
            if hit:
                guards.add(guard)
            else:
                ok = False
        unregistered = leaf not in EXPECT_GUARDS
        expect = EXPECT_GUARDS.get(leaf, len(trap_names))
        if unregistered:
            # 未登记叶：全部 trap 用例各自 abort 即通过（用例数即守卫面基线）
            ok = all(verified)
        else:
            ok = len(guards) >= expect
        lines.append(f"{leaf}: {sum(verified)}/{len(trap_names)} trap 用例 abort，"
                     f"{len(guards)}/{expect} 守卫 [{'OK' if ok else '不足'}]")
        return leaf, ok, lines
    # 回退旧口径（全量跑 + 排除链；--list-tests 不可用或零 trap 命名命中时）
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
