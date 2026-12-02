#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""pipeline_runner.py — 引擎编码期调度路由器（确定性拆簇 + 就绪计算 + 派发包生成 + 状态回写）

设计口径（docs/pipeline_status.md 编码阶段派发口径 v1.6 及 2026-11-30 机读路由增补）：
- 拆簇/路由是纯图论计算，不用 LLM；主会话每轮派发前执行 `next`，以其输出为派发依据；
- 完成一簇后执行 `update` 回写状态机；仲裁挂起用 `block`/`unblock` 登记（子图锁语义）；
- 数据源：rules/leaf_graph.yaml（叶级依赖唯一事实源）；
- 状态库：docs/pipeline_state.json（机器维护，禁手改）；日志：docs/pipeline_events.jsonl（只追加）。

命令：
  python3 tools/pipeline_runner.py plan [--write]      # 拆簇（含环检测/边合法性校验）
  python3 tools/pipeline_runner.py next                # 就绪计算 + 派发包（人类可读 + 机器 JSON）
  python3 tools/pipeline_runner.py update --cluster ID --phase P [--note "..."]
  python3 tools/pipeline_runner.py block  --target ID --ticket T
  python3 tools/pipeline_runner.py unblock --target ID
  python3 tools/pipeline_runner.py status              # 总览

簇相位（cluster phase）：pending → implementing → compile-fail(可回 implementing) → testing → tested
叶状态（leaf status）：frozen → implementing → compile-fail → testing → tested → integrated

v1.8 单提示词自足（2026-11-30 派发提速）：
- implementer 提示词内联三份**逐字原文**（不经 LLM 改写，杜绝摘要漂移成为第二事实源）：
  ①本叶详设全文；②各上游叶详设 §对外公开API契约 整节；③engine_rules.yaml 全局规则小节
  （error_segments/thread_rules/memory_rules）——每份附派发时 sha256 前16位完整性哈希；
- 派发时实时读盘抽取，文档不在/章节缺失即拒绝派发（缺『对外公开API契约』标题视为文档结构缺陷）；
- 提示词新增落盘纪律：每产物文件一次性完整 write，禁渐进 Edit。

v1.9 test-writer 单提示词自足（2026-11-30 派发提速）：
- 与 v1.8 同口径落到 test-writer：派发提示词内联四份**逐字原文**（附 sha256 前16位哈希守卫）——
  ①本叶详设 §单元测试清单 整节；②本叶详设 §对外公开API契约 整节（比对基准）；③已实现源码全文
  （公共头+非 header-only 的 .cpp，layout 机读契约推导路径）；④engine_rules.yaml 全局规则小节；
- 测试落位/编译命令契约注入（tests/{module}/test_{leaf}.cpp、catch_amalgamated、clang++ 命令行），
  杜绝 test-writer 冷启动自探索（旧口径单叶实测 40 分钟级）；
- 派发时实时读盘：详设章节缺失或已实现产物缺失即拒绝派发。

v1.11 规则全量自足（2026-12-01 派发提速，消除 implementer/test-writer 自行搜文档）：
- 根因：v1.8/v1.9 只内联 engine_rules.yaml 三个小节，且提示词写"完整规则仍以该文件与
  docs/03_constitution.md 为准"——等于引导子 agent 自行 Read/Grep 全文（实测仍大量搜文档）。
- 修法：编码相关小节全量内联（symbol_bans/api_rules/mem_tag_enum/gpu_rules/ecs_rules/
  asset_rules/perf_budgets + 原有 error_segments/thread_rules/memory_rules），
  并新增 docs/03_constitution.md 全文内联（逐字+sha256 前16位哈希守卫）；
- 提示词措辞改为零再读纪律：已内联编码所需全部规则，禁止再 Read/Grep 这些文档；
  implementer 唯一允许的磁盘读取=上游公共头文件（核对 include 路径/签名，可选）；
  test-writer 已实现源码已内联，原则上零读盘。
- 不内联的小节（meta/dag_edges/build_*/banned_edges/authorization_lists/arb_*/exemptions/
  arbitration_*/module_work_orders/abi_pending_freeze）为构建/路由/仲裁元数据，与叶编码无关。
"""

import argparse
import datetime
import hashlib
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEAF_GRAPH_PATH = os.path.join(ROOT, "rules", "leaf_graph.yaml")
STATE_PATH = os.path.join(ROOT, "docs", "pipeline_state.json")
EVENTS_PATH = os.path.join(ROOT, "docs", "pipeline_events.jsonl")

CLUSTER_PHASES = ["pending", "implementing", "compile-fail", "testing", "tested"]
LEAF_PHASE_OF_CLUSTER = {
    "implementing": "implementing",
    "compile-fail": "compile-fail",
    "testing": "testing",
    "tested": "tested",
}

# ---------------------------------------------------------------- minimal YAML (自定义子集)
def _scalar(s):
    s = s.strip()
    if s.startswith("[") and s.endswith("]"):
        inner = s[1:-1].strip()
        return [_scalar(x) for x in inner.split(",")] if inner else []
    if s in ("true", "false"):
        return s == "true"
    if len(s) >= 2 and s[0] == s[-1] and s[0] in "\"'":
        return s[1:-1]
    try:
        return int(s)
    except ValueError:
        return s


def _split_kv(s):
    i = s.index(":")
    return s[:i].strip(), s[i + 1:].strip()


def parse_yaml(text):
    lines = []
    for raw in text.splitlines():
        l = raw.rstrip()
        st = l.strip()
        if not st or st.startswith("#"):
            continue
        lines.append((len(l) - len(l.lstrip(" ")), st))
    pos = [0]

    def parse_block(indent):
        if pos[0] < len(lines) and lines[pos[0]][1].startswith("- "):
            return parse_list(indent)
        return parse_map(indent)

    def parse_list(indent):
        lst = []
        while pos[0] < len(lines) and lines[pos[0]][0] == indent and lines[pos[0]][1].startswith("- "):
            item_str = lines[pos[0]][1][2:].strip()
            pos[0] += 1
            if item_str.startswith("[") or ":" not in item_str:
                lst.append(_scalar(item_str))
                continue
            k, v = _split_kv(item_str)
            item = {}
            if v == "":
                if pos[0] < len(lines) and lines[pos[0]][0] > indent:
                    item[k] = parse_block(lines[pos[0]][0])
                else:
                    item[k] = None
            else:
                item[k] = _scalar(v)
                while pos[0] < len(lines) and lines[pos[0]][0] > indent:
                    item.update(parse_map(lines[pos[0]][0]))
            lst.append(item)
        return lst

    def parse_map(indent):
        m = {}
        while pos[0] < len(lines) and lines[pos[0]][0] == indent and not lines[pos[0]][1].startswith("- "):
            k, v = _split_kv(lines[pos[0]][1])
            pos[0] += 1
            if v == "":
                if pos[0] < len(lines) and lines[pos[0]][0] > indent:
                    m[k] = parse_block(lines[pos[0]][0])
                else:
                    m[k] = None
            else:
                m[k] = _scalar(v)
        return m

    return parse_block(0)


# ---------------------------------------------------------------- 数据装载
def load_graph():
    g = parse_yaml(open(LEAF_GRAPH_PATH, encoding="utf-8").read())
    constraints = g.get("constraints") or {}
    leaves = []
    for i, lf in enumerate(g["leaves"]):
        leaves.append({
            "id": lf["id"],
            "module": lf["module"],
            "deps": list(lf.get("deps") or []),
            "est_lines": int(lf.get("est_lines") or 0),
            "design_doc": lf.get("design_doc") or "",
            "exempt": bool(lf.get("exempt") or False),
            "impl_extra": list(lf.get("impl_extra") or []),
            "notes": lf.get("notes") or "",
            "decl_index": i,
        })
    return {
        "module_edges": g.get("module_edges") or {},
        "constraints": {
            "max_leaves": int(constraints.get("max_leaves_per_cluster") or 4),
            "max_lines": int(constraints.get("max_lines_per_cluster") or 800),
        },
        "layout": g.get("layout") or {},
        "leaves": leaves,
    }


def _layout_line(lid, graph):
    """产物布局契约 → 派发提示词注入行（2026-11-30 v1.7 事故记档后新增）"""
    layout = graph.get("layout") or {}
    conf = dict(layout.get("default") or {})
    conf.update((layout.get("overrides") or {}).get(lid.split("/")[0], {}) or {})
    short = lid.split("/")[-1]
    module = lid.split("/")[0]
    ns = str(conf.get("namespace") or f"engine::{module}").replace("{module}", module)
    hdr = f"include/{module}/{short}.{conf.get('public_header_ext') or 'hpp'}"
    parts = [
        f"产物布局（机读契约，禁自创）：公共头 {hdr}；include 根=项目根，一律写 \"{module}/{short}.hpp\" 形式；"
        f"命名空间 {ns}；头保护 {conf.get('header_guard') or '#pragma once'}"
    ]
    if conf.get("header_only"):
        parts.append(f"【header-only】{conf.get('note') or '禁止任何 .cpp/编译单元'}")
    else:
        impl_dir = (conf.get("impl_dir") or f"src/{module}").replace("{module}", module)
        parts.append(f"实现落位：{impl_dir}/（.cpp）")
    return "\n".join(parts)


# ---------------------------------------------------------------- v1.8 逐字摘录器（禁 LLM 改写，杜绝第二事实源）
def _doc_text(rel_path):
    full = os.path.join(ROOT, rel_path)
    if not os.path.exists(full):
        sys.exit(f"[错误] 设计文档不存在：{rel_path}——禁止派发（先补文档）")
    return open(full, encoding="utf-8").read()


def _pitfalls_digest():
    """v1.10：已知陷阱清单（rules/known_pitfalls.md）全文逐字注入，返修类别前置消解。"""
    text = _doc_text("rules/known_pitfalls.md")
    return text, _sha16(text)


def _sha16(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()[:16]


def _markdown_section(rel_path, title_keywords, missing_fatal=True):
    """机械摘录 markdown 文档中标题含 title_keywords 的 ## 整节（逐字，至下一个 ## 为止）。"""
    lines = _doc_text(rel_path).splitlines()
    start = None
    for i, l in enumerate(lines):
        if l.startswith("## ") and all(k in l for k in title_keywords):
            start = i
            break
    if start is None:
        if missing_fatal:
            sys.exit(f"[错误] {rel_path} 未找到标题含 {title_keywords} 的 ## 章节——禁止派发（先修文档结构）")
        return None, None
    end = len(lines)
    for j in range(start + 1, len(lines)):
        if lines[j].startswith("## "):
            end = j
            break
    section = "\n".join(lines[start:end]).strip()
    return section, _sha16(section)


def _yaml_top_sections(rel_path, keys):
    """机械摘录 YAML 顶层键整节（逐字，至下一个顶层键为止）。"""
    lines = _doc_text(rel_path).splitlines()
    out = []
    for key in keys:
        start = None
        for i, l in enumerate(lines):
            if l.startswith(f"{key}:"):
                start = i
                break
        if start is None:
            sys.exit(f"[错误] {rel_path} 缺顶层键 {key}:——禁止派发")
        end = len(lines)
        for j in range(start + 1, len(lines)):
            if lines[j] and not lines[j][0].isspace() and not lines[j].startswith("#"):
                end = j
                break
        out.append("\n".join(lines[start:end]).strip())
    digest = "\n\n".join(out)
    return digest, _sha16(digest)


def load_state(create=False):
    if not os.path.exists(STATE_PATH):
        if not create:
            return None
        g = load_graph()
        state = {
            "schema_version": 1,
            "updated_at": _now(),
            "arbitration": {"blocked": {}},
            "leaves": [{"id": lf["id"], "status": "frozen"} for lf in g["leaves"]],
            "clusters": [],
        }
        _save_state(state)
        return state
    return json.load(open(STATE_PATH, encoding="utf-8"))


def _save_state(state):
    state["updated_at"] = _now()
    os.makedirs(os.path.dirname(STATE_PATH), exist_ok=True)
    json.dump(state, open(STATE_PATH, "w", encoding="utf-8"), ensure_ascii=False, indent=2)


def _now():
    return datetime.datetime.now().strftime("%Y-%m-%dT%H:%M:%S")


def _log_event(ev, **fields):
    os.makedirs(os.path.dirname(EVENTS_PATH), exist_ok=True)
    rec = {"ts": _now(), "event": ev}
    rec.update(fields)
    with open(EVENTS_PATH, "a", encoding="utf-8") as f:
        f.write(json.dumps(rec, ensure_ascii=False) + "\n")


# ---------------------------------------------------------------- 校验与拆簇
def validate_and_topo(graph):
    leaves = {lf["id"]: lf for lf in graph["leaves"]}
    order_index = {lf["id"]: i for i, lf in enumerate(graph["leaves"])}
    mod_edges = {m.lower(): set(deps or []) for m, deps in graph["module_edges"].items()}

    indeg = {lid: 0 for lid in leaves}
    dependents = {lid: [] for lid in leaves}  # dep -> [who depends on it]
    for lf in graph["leaves"]:
        for d in lf["deps"]:
            if d not in leaves:
                sys.exit(f"[错误] 叶 {lf['id']} 依赖未登记的叶：{d}")
            indeg[lf["id"]] += 1
            dependents[d].append(lf["id"])
            dm = leaves[d]["module"].lower()
            lm = lf["module"].lower()
            if dm != lm and dm not in mod_edges.get(lm, set()):
                sys.exit(f"[错误] 叶 {lf['id']}（{lm}）依赖 {d}（{dm}）：违反 module_edges（engine_rules.yaml dag_edges 镜像）")

    # Kahn 稳定拓扑序（同层按声明序）
    ready = sorted([lid for lid, n in indeg.items() if n == 0], key=lambda x: order_index[x])
    topo = []
    import heapq
    heap = [(order_index[l], l) for l in ready]
    heapq.heapify(heap)
    while heap:
        _, lid = heapq.heappop(heap)
        topo.append(lid)
        for w in dependents[lid]:
            indeg[w] -= 1
            if indeg[w] == 0:
                heapq.heappush(heap, (order_index[w], w))
    if len(topo) != len(leaves):
        cyc = sorted(lid for lid, n in indeg.items() if n > 0)
        sys.exit(f"[错误] 叶级依赖存在环：{cyc}")
    return topo


def plan_clusters(graph, topo):
    """贪心装箱：按拓扑序遍历，簇满（4叶/800行）即封簇。拓扑序保证簇内依赖单向、簇间依赖成 DAG。"""
    leaves = {lf["id"]: lf for lf in graph["leaves"]}
    max_leaves, max_lines = graph["constraints"]["max_leaves"], graph["constraints"]["max_lines"]
    clusters = []
    cur, cur_lines = [], 0
    module_seq = {}

    def close():
        nonlocal cur, cur_lines
        if cur:
            module = leaves[cur[0]]["module"]
            n = module_seq.get(module, 0)
            module_seq[module] = n + 1
            clusters.append({
                "id": f"{module}-{chr(ord('A') + n)}",
                "leaves": list(cur),
                "est_lines": cur_lines,
            })
            cur, cur_lines = [], 0

    for lid in topo:
        lf = leaves[lid]
        if len(cur) >= max_leaves or cur_lines + lf["est_lines"] > max_lines:
            close()
        cur.append(lid)
        cur_lines += lf["est_lines"]
    close()

    leaf_cluster = {}
    for c in clusters:
        for lid in c["leaves"]:
            leaf_cluster[lid] = c["id"]
    for c in clusters:
        deps = set()
        for lid in c["leaves"]:
            for d in leaves[lid]["deps"]:
                dc = leaf_cluster.get(d)
                if dc and dc != c["id"]:
                    deps.add(dc)
        c["deps"] = sorted(deps)
    return clusters


# ---------------------------------------------------------------- 状态视图
def _state_maps(state):
    leaf_status = {l["id"]: l["status"] for l in state["leaves"]}
    clusters = {c["id"]: c for c in state["clusters"]}
    return leaf_status, clusters


def _blocked_targets(state):
    return set(state.get("arbitration", {}).get("blocked", {}).keys())


def _cluster_blocked(state, cid, clusters):
    blocked = _blocked_targets(state)
    if cid in blocked:
        return True
    return any(l in blocked for l in clusters[cid]["leaves"])


def _upstream_done(state, cluster):
    leaf_status, clusters = _state_maps(state)
    for dep_cid in cluster.get("deps", []):
        dc = clusters.get(dep_cid)
        if dc is None or dc["phase"] not in ("tested",):
            return False
    return True


# ---------------------------------------------------------------- 命令实现
def cmd_plan(args):
    graph = load_graph()
    topo = validate_and_topo(graph)
    clusters = plan_clusters(graph, topo)
    print(f"拆簇结果（{len(graph['leaves'])} 叶 → {len(clusters)} 簇，约束 ≤{graph['constraints']['max_leaves']}叶/≤{graph['constraints']['max_lines']}行）：\n")
    for c in clusters:
        exempt = any(lf["exempt"] for lf in graph["leaves"] if lf["id"] in c["leaves"])
        flag = " [含豁免叶]" if exempt else ""
        print(f"  {c['id']:<10} {len(c['leaves'])}叶 {c['est_lines']:>5}行{flag}  依赖: {c['deps'] or '无'}")
        print(f"             叶: {', '.join(c['leaves'])}")
    if args.write:
        state = load_state(create=True)
        leaf_status = {l["id"]: l["status"] for l in state["leaves"]}
        if args.force:
            # 危险口径：全量重置 pending（丢失簇级进度，仅限人工确认重置）。
            state["clusters"] = [dict(c, phase="pending") for c in clusters]
            _log_event("plan", clusters=len(clusters), leaves=len(graph["leaves"]), mode="force-reset")
            print(f"\n[force] 已全量重置并写入 {os.path.relpath(STATE_PATH, ROOT)}（簇级进度已清零）")
        else:
            # v1.12 按叶继承合并模式：簇重排（新模块登记改变打包）时，簇 phase 由
            # 簇内叶的 leaves[] 既有状态推导——全 tested → tested，否则 pending；
            # 叶级 leaves[] 原样保留，已完成叶的 tested 事实不丢（#M10 后 asset/profiler
            # 登记引发 scene-A/B/C 与 rahi-G 簇名错位，--force 重置违反对账纪律）。
            new_clusters = []
            inherited = 0
            for c in clusters:
                st = [leaf_status.get(lid, "frozen") for lid in c["leaves"]]
                phase = "tested" if st and all(s == "tested" for s in st) else "pending"
                if phase == "tested":
                    inherited += 1
                new_clusters.append(dict(c, phase=phase))
            state["clusters"] = new_clusters
            _save_state(state)
            _log_event("plan", clusters=len(clusters), leaves=len(graph["leaves"]), mode="leaf-inherit", inherited_tested=inherited)
            print(f"\n已写入 {os.path.relpath(STATE_PATH, ROOT)}（按叶继承：{inherited} 簇继承 tested，"
                  f"其余 pending；仲裁 blocked 不变）")


def _implementer_leaf_prompt(lid, cluster, graph):
    """v1.7（逐叶并行）+ v1.8（单提示词自足）：内联逐字原文，零探索即编码。"""
    leaves = {lf["id"]: lf for lf in graph["leaves"]}
    lf = leaves[lid]

    # ① 本叶冻结详设全文（逐字）
    own_text = _doc_text(lf["design_doc"])
    own_hash = _sha16(own_text)

    # ② 上游叶 §对外公开API契约 整节（逐字+哈希守卫）
    up_blocks = []
    for d in lf["deps"]:
        ud = leaves[d]
        sec, h = _markdown_section(ud["design_doc"], ("对外公开", "契约"))
        up_blocks.append(
            f"----- 上游契约摘录（逐字 · sha256:{h} · {ud['design_doc']} §对外公开API契约 · 唯一对齐依据：{d}）-----\n{sec}"
        )

    # ③ 全局规则编码相关小节全量（逐字）+ 宪法全文（逐字）+ v1.10 已知陷阱清单（逐字）
    rules_digest, rules_hash = _yaml_top_sections(
        "rules/engine_rules.yaml",
        ["error_segments", "symbol_bans", "api_rules", "mem_tag_enum", "memory_rules",
         "thread_rules", "gpu_rules", "ecs_rules", "asset_rules", "perf_budgets"])
    const_text = _doc_text("docs/03_constitution.md")
    const_hash = _sha16(const_text)
    pitfalls, pitfalls_hash = _pitfalls_digest()

    head = (
        f"【派发：module-implementer 逐叶并行 · {lid}（簇 {cluster['id']}，v1.8 单提示词自足+v1.10 陷阱注入+v1.11 规则全量自足）】\n"
        f"唯一真值：{lf['design_doc']}（本叶冻结详设）。下方内联副本为派发时逐字原文+哈希校验，"
        f"如怀疑与磁盘文件漂移，以磁盘文件为准并回报主会话，禁止按猜测的旧版编码。\n"
        f"零再读纪律（v1.11，强制）：下方已内联编码所需的**全部**规则原文（本叶详设/上游契约/"
        f"engine_rules 编码相关小节/宪法/已知陷阱清单），禁止再 Read/Grep 这些文档。"
        f"唯一允许的磁盘读取：上游公共头文件（src/ 下 .hpp，仅核对 include 路径与签名，可选）。\n"
        f"上游依赖叶的**实现代码可能尚不存在**：严格按其冻结详设契约编码（include 其公开头文件路径/签名/线程标注/错误码），"
        f"禁止等待、禁止自行桩实现上游接口、禁止修改任何契约。集成正确性由簇级编译验证兜底。\n"
        f"产出：仅按详设契约实现，禁新增对外接口。\n"
        f"落盘纪律：每个产物文件**一次性完整 write 落盘**（每文件恰好一次写入，禁止渐进 Edit/多次补写），"
        f"落盘后自查行数与完整性再返回。\n"
        f"{_layout_line(lid, graph)}\n"
        f"预估 {lf['est_lines']} 行" + ("【拆分豁免叶】" if lf["exempt"] else "") + "\n"
    )

    blocks = [
        f"===== 本叶冻结详设（逐字全文 · sha256:{own_hash} · {lf['design_doc']}）=====\n{own_text.strip()}"
    ] + up_blocks + [
        f"===== 全局规则摘录（逐字 · sha256:{rules_hash} · rules/engine_rules.yaml 编码相关小节全量："
        f"error_segments/symbol_bans/api_rules/mem_tag_enum/memory_rules/thread_rules/gpu_rules/"
        f"ecs_rules/asset_rules/perf_budgets；其余小节为构建/路由/仲裁元数据，与本叶编码无关，禁止再读）=====\n{rules_digest}",
        f"===== 架构宪法全文（逐字 · sha256:{const_hash} · docs/03_constitution.md）=====\n{const_text.strip()}",
        f"===== 已知陷阱清单（逐字 · sha256:{pitfalls_hash} · rules/known_pitfalls.md；"
        f"历史返修类别前置消解，编码前通读，命中即按正确做法写）=====\n{pitfalls.strip()}"
    ]
    return head + "\n".join(blocks) + "\n"


def _impl_files(lid, graph):
    """layout 机读契约 → 该叶已落盘产物文件相对路径列表（公共头 + 实现文件）。

    实现落位兼容两种既有形态：单文件 src/{module}/{leaf}.cpp，或子目录
    src/{module}/{leaf}/（目录内全部 .cpp/.hpp 逐个内联，如 core/jobs/）。
    公共头或实现产物均缺失时拒绝派发（testing 相位代码必须已落盘）。
    """
    layout = graph.get("layout") or {}
    conf = dict(layout.get("default") or {})
    conf.update((layout.get("overrides") or {}).get(lid.split("/")[0], {}) or {})
    module, short = lid.split("/")[0], lid.split("/")[-1]
    ext = conf.get("public_header_ext") or "hpp"
    hdr = f"include/{module}/{short}.{ext}"
    if not os.path.exists(os.path.join(ROOT, hdr)):
        sys.exit(f"[错误] 公共头缺失：{hdr}——testing 相位禁止派发 test-writer（先完成实现与编译验证）")
    paths = [hdr]
    if not conf.get("header_only"):
        impl_dir = (conf.get("impl_dir") or f"src/{module}").replace("{module}", module)
        single = f"{impl_dir}/{short}.cpp"
        subdir = os.path.join(ROOT, impl_dir, short)
        if os.path.exists(os.path.join(ROOT, single)):
            paths.append(single)
        elif os.path.isdir(subdir):
            paths += [f"{impl_dir}/{short}/{n}" for n in sorted(os.listdir(subdir))
                      if n.endswith((".cpp", ".hpp"))]
        else:
            sys.exit(f"[错误] 实现产物缺失：{single} 或 {impl_dir}/{short}/——testing 相位禁止派发 test-writer（先完成实现与编译验证）")
    return paths


def _test_writer_prompt(lid, graph):
    """v1.9（2026-11-30 派发提速）：单提示词自足——test-writer 零探索即写测试。

    内联逐字原文（不经 LLM 改写，每份附派发时 sha256 前16位完整性哈希）：
      ①本叶详设 §单元测试清单 整节；②本叶详设 §对外公开API契约 整节（比对基准）；
      ③已实现源码全文（公共头 + 非 header-only 的 .cpp）；
      ④engine_rules.yaml 全局规则小节（error_segments/thread_rules/memory_rules）。
    派发时实时读盘抽取；详设章节缺失或已实现产物缺失即拒绝派发（testing 相位代码必须已落盘）。
    """
    leaves = {lf["id"]: lf for lf in graph["leaves"]}
    lf = leaves[lid]
    module, short = lid.split("/")[0], lid.split("/")[-1]

    # ① §单元测试清单（逐字+哈希守卫）
    tests_sec, tests_hash = _markdown_section(lf["design_doc"], ("单元测试", "清单"))
    # ② §对外公开API契约（测试比对基准，逐字+哈希守卫）
    api_sec, api_hash = _markdown_section(lf["design_doc"], ("对外公开", "契约"))

    # ③ 已实现源码全文（逐字+哈希；_impl_files 缺失即拒绝派发）
    src_blocks = []
    for rel in _impl_files(lid, graph):
        text = open(os.path.join(ROOT, rel), encoding="utf-8").read()
        src_blocks.append(
            f"----- 已实现源码（逐字 · sha256:{_sha16(text)} · {rel} · 被测对象，只读禁改）-----\n{text.strip()}"
        )

    # ④ 全局规则编码相关小节全量（逐字）+ 宪法全文（逐字）+ v1.10 已知陷阱清单（逐字）
    rules_digest, rules_hash = _yaml_top_sections(
        "rules/engine_rules.yaml",
        ["error_segments", "symbol_bans", "api_rules", "mem_tag_enum", "memory_rules",
         "thread_rules", "gpu_rules", "ecs_rules", "asset_rules", "perf_budgets"])
    const_text = _doc_text("docs/03_constitution.md")
    const_hash = _sha16(const_text)
    pitfalls, pitfalls_hash = _pitfalls_digest()

    head = (
        f"【派发：test-writer 逐叶并行 · {lid}（v1.9 单提示词自足+v1.10 陷阱/压力分档+v1.11 规则全量自足）】\n"
        f"唯一真值：{lf['design_doc']} §单元测试清单 + 已实现源码。下方内联副本为派发时逐字原文+哈希校验，"
        f"如怀疑与磁盘文件漂移，以磁盘文件为准并回报主会话，禁止按猜测写测试。\n"
        f"零再读纪律（v1.11，强制）：下方已内联写测试所需的**全部**原文（测试清单/API 契约/被测源码全文/"
        f"engine_rules 编码相关小节/宪法/已知陷阱清单），禁止再 Read/Grep 这些文档，原则上零读盘编码。\n"
        f"测试落位契约（禁自创）：tests/{module}/test_{short}.cpp（该叶独立测试文件）；"
        f"被测头 include 一律写 \"{module}/{short}.hpp\" 形式（-Iinclude 从项目根起算）；"
        f"Catch2 v3 amalgamated 位于 tests/third_party/（自带 main，禁 CATCH_CONFIG_MAIN）；"
        f"禁改 catch amalgamated/共享测试设施/任何源码/设计文档/CMakeLists。\n"
        f"编译预期（主会话执行，须写进测试文件头注释）：\n"
        f"  clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp "
        f"tests/{module}/test_{short}.cpp -o test_{short}\n"
        f"时间限制（强制）：所有用例必须在限定时间内完成——多线程/轮询循环一律带 steady_clock 截止时间"
        f"（超时置失败标志后退出），禁止无限阻塞等待；执行一律经 tools/run_test.sh（整进程 TIMEOUT "
        f"默认 60s；--per-case 逐用例隔离限时，PER_CASE_TIMEOUT 默认 30s/用例），卡死报 TIMEOUT 即失败。\n"
        f"压力分档（强制，v1.10）：压力/压测类用例加 [stress] 标签，迭代规模做成文件内常量 STRESS_SCALE"
        f"（调试档默认千级，并发缺陷千次级迭代即可复现），并支持 -DSTRESS_FULL 切全量档；"
        f"主会话快闸门跑调试档，终局全闸门 -DSTRESS_FULL 跑全量。\n"
        f"主会话闸门命令（写进测试文件头注释）：\n"
        f"  python3 tools/gate.py fast {lid}   # 快闸门：DEBUG 单态（返修循环）\n"
        f"  python3 tools/gate.py full {lid}   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）\n"
        f"落盘纪律：测试文件**一次性完整 write 落盘**（每文件恰好一次写入，禁止渐进 Edit/多次补写），"
        f"落盘后自查行数与完整性再返回。\n"
        f"{_layout_line(lid, graph)}\n"
        f"预估 {lf['est_lines']} 行" + ("【拆分豁免叶】" if lf["exempt"] else "") + "\n"
        f"比对实现行为与设计契约：不一致处逐条标记缺陷（引用契约条款+代码行号）回传 module-implementer。\n"
    )

    blocks = [
        f"===== 本叶详设 §单元测试清单（逐字 · sha256:{tests_hash} · {lf['design_doc']} §8）=====\n{tests_sec}",
        f"===== 本叶详设 §对外公开API契约（比对基准 · 逐字 · sha256:{api_hash} · {lf['design_doc']} §2）=====\n{api_sec}",
    ] + src_blocks + [
        f"===== 全局规则摘录（逐字 · sha256:{rules_hash} · rules/engine_rules.yaml 编码相关小节全量："
        f"error_segments/symbol_bans/api_rules/mem_tag_enum/memory_rules/thread_rules/gpu_rules/"
        f"ecs_rules/asset_rules/perf_budgets；其余小节为构建/路由/仲裁元数据，与本叶测试无关，禁止再读）=====\n{rules_digest}",
        f"===== 架构宪法全文（逐字 · sha256:{const_hash} · docs/03_constitution.md）=====\n{const_text.strip()}",
        f"===== 已知陷阱清单（逐字 · sha256:{pitfalls_hash} · rules/known_pitfalls.md；"
        f"测试侧陷阱（10~14 条）编码前通读，命中即按正确做法写）=====\n{pitfalls.strip()}"
    ]
    return head + "\n".join(blocks) + "\n"


def _print_prompt_head(p, head_lines=12):
    """v1.8：提示词内联详设全文后很长，人类可读输出只显示头部纪律段，全文走 --json 派发包。"""
    lines = p.splitlines()
    for l in lines[:head_lines]:
        print("    " + l)
    if len(lines) > head_lines:
        print(f"    ...（后 {len(lines) - head_lines} 行为内联详设/契约逐字全文，已略——完整提示词见 --json 派发包）")


def cmd_next(args):
    graph = load_graph()
    state = load_state()
    if state is None or not state.get("clusters"):
        sys.exit("[错误] 尚无拆簇结果，先执行：python3 tools/pipeline_runner.py plan --write")
    leaf_status, clusters = _state_maps(state)
    actions = []
    for cid, c in sorted(clusters.items()):
        phase = c["phase"]
        if _cluster_blocked(state, cid, clusters):
            actions.append({"cluster": cid, "phase": phase, "action": "blocked", "reason": "仲裁挂起（子图锁）"})
            continue
        if phase == "pending" and _upstream_done(state, c):
            prompts = {lid: _implementer_leaf_prompt(lid, c, graph) for lid in c["leaves"]}
            actions.append({"cluster": cid, "phase": phase, "action": "dispatch_implementers_parallel",
                            "prompts": prompts,
                            "note": f"逐叶并行派发 implementer ×{len(prompts)}（v1.7：对上游冻结契约编码，不等实现代码）；"
                                    f"全部返回后主会话整簇编译验证，通过置 testing，失败置 compile-fail"})
        elif phase == "implementing":
            actions.append({"cluster": cid, "phase": phase, "action": "compile_check",
                            "note": "主会话编译验证；失败置 compile-fail，通过置 testing"})
        elif phase == "compile-fail":
            actions.append({"cluster": cid, "phase": phase, "action": "fix_return",
                            "note": "打包编译错误回传 module-implementer 返修"})
        elif phase == "testing":
            prompts = {lid: _test_writer_prompt(lid, graph) for lid in c["leaves"]}
            actions.append({"cluster": cid, "phase": phase, "action": "dispatch_test_writers_parallel",
                            "prompts": prompts,
                            "note": f"按叶并行派发 test-writer ×{len(prompts)}（v1.9 单提示词自足，零探索即写测试）；"
                                    f"全部返回后主会话跑测试，通过置 tested"})
        elif phase == "tested":
            actions.append({"cluster": cid, "phase": phase, "action": "done",
                            "note": "下游簇已解锁；integration-checker 批次审计时点由 orchestrator 口径决定"})

    print("=" * 60)
    print("本轮调度指令（主会话按 action 执行）")
    print("=" * 60)
    for a in actions:
        marker = "▶" if a["action"] not in ("done", "blocked") else " "
        print(f"\n{marker} {a['cluster']} [{a['phase']}] → {a['action']}")
        if a.get("note"):
            print(f"    {a['note']}")
        if a.get("prompt"):
            _print_prompt_head(a["prompt"])
        if a.get("prompts"):
            role = "implementer" if a["action"].startswith("dispatch_implementer") else "test-writer"
            for lid, p in a["prompts"].items():
                print(f"    [并行 {role} · {lid}]")
                _print_prompt_head(p)
    idle = all(a["action"] in ("done", "blocked") for a in actions)
    if idle:
        print("\n※ 无可派发簇：全部 tested 或被仲裁子图锁阻塞。")
    print("\n----- 机器可读输出（--json 落盘）-----")
    summary = [{k: v for k, v in a.items() if k not in ("prompt", "prompts")} |
               {"parallel_instances": len(a.get("prompts") or {})} for a in actions]
    print(json.dumps(summary, ensure_ascii=False, indent=2)[:1200] + ("\n...(截断，完整见 --json)" if len(json.dumps(summary)) > 1200 else ""))
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(actions, f, ensure_ascii=False, indent=2)
        print(f"完整派发包已写：{args.json}")


def cmd_update(args):
    state = load_state()
    clusters = {c["id"]: c for c in state["clusters"]}
    if args.cluster not in clusters:
        sys.exit(f"[错误] 未知簇：{args.cluster}")
    if args.phase not in CLUSTER_PHASES:
        sys.exit(f"[错误] 非法相位：{args.phase}（合法：{CLUSTER_PHASES}）")
    clusters[args.cluster]["phase"] = args.phase
    target_leaf_status = LEAF_PHASE_OF_CLUSTER.get(args.phase)
    if target_leaf_status:
        for l in state["leaves"]:
            if l["id"] in clusters[args.cluster]["leaves"]:
                l["status"] = target_leaf_status
    _save_state(state)
    _log_event("update", cluster=args.cluster, phase=args.phase, note=args.note or "")
    print(f"已回写：{args.cluster} → {args.phase}（叶状态同步）")


def _find_cluster_of(state, target):
    for c in state["clusters"]:
        if target == c["id"] or target in c["leaves"]:
            return c["id"]
    return None


def cmd_block(args):
    state = load_state()
    cid = _find_cluster_of(state, args.target) or args.target
    state.setdefault("arbitration", {}).setdefault("blocked", {}).setdefault(args.target, []).append(args.ticket)
    _save_state(state)
    _log_event("block", target=args.target, cluster=cid, ticket=args.ticket)
    print(f"已挂起：{args.target}（簇 {cid}）工单 {args.ticket}——其下游子图自动不再就绪")


def cmd_unblock(args):
    state = load_state()
    blocked = state.get("arbitration", {}).get("blocked", {})
    if args.target not in blocked:
        sys.exit(f"[错误] {args.target} 不在挂起清单")
    blocked.pop(args.target)
    _save_state(state)
    _log_event("unblock", target=args.target)
    print(f"已解锁：{args.target}")


def cmd_status(args):
    state = load_state()
    if state is None:
        sys.exit("[错误] 状态库不存在，先执行 plan --write")
    print(f"pipeline_lock 语义 = 挂起队列非空：{bool(state['arbitration']['blocked'])}")
    print(f"{'簇':<12}{'相位':<14}{'叶':<40}est")
    for c in state["clusters"]:
        print(f"{c['id']:<12}{c['phase']:<14}{', '.join(c['leaves']):<40}{c['est_lines']}")
    blocked = state["arbitration"]["blocked"]
    if blocked:
        print(f"\n挂起工单：{blocked}")
    n = sum(1 for c in state["clusters"] if c["phase"] == "tested")
    print(f"\n进度：{n}/{len(state['clusters'])} 簇 tested")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("plan", help="拆簇（含环检测/边合法性校验）")
    p.add_argument("--write", action="store_true", help="写入状态库（首跑必带）")
    p.add_argument("--force", action="store_true", help="覆盖已有编码进度（危险，须人工确认对账）")
    p.set_defaults(func=cmd_plan)

    p = sub.add_parser("next", help="就绪计算 + 派发包生成")
    p.add_argument("--json", help="完整派发包（含提示词）写出到该文件")
    p.set_defaults(func=cmd_next)

    p = sub.add_parser("update", help="簇相位回写")
    p.add_argument("--cluster", required=True)
    p.add_argument("--phase", required=True, choices=CLUSTER_PHASES)
    p.add_argument("--note", default="")
    p.set_defaults(func=cmd_update)

    p = sub.add_parser("block", help="登记仲裁挂起（子图锁）")
    p.add_argument("--target", required=True, help="叶 id 或簇 id")
    p.add_argument("--ticket", required=True, help="仲裁工单 ID")
    p.set_defaults(func=cmd_block)

    p = sub.add_parser("unblock", help="解除挂起")
    p.add_argument("--target", required=True)
    p.set_defaults(func=cmd_unblock)

    p = sub.add_parser("status", help="总览")
    p.set_defaults(func=cmd_status)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
