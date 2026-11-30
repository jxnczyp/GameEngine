#!/usr/bin/env python3
"""机械修复：Catch2 断言宏内含 && 的实参整体加一层括号。

背景：Catch2 decomposer 不支持 operator&&（"operator&& is not supported
inside assertions"）。`CHECK((a && b))` 双括号使整式退化为布尔断言，合法。
只改断言宏实参括号层级，不改断言语义。
"""
import re, sys, pathlib

MACROS = (
    "CHECK|CHECK_FALSE|CHECKED_IF|CHECKED_ELSE|REQUIRE|REQUIRE_FALSE|"
    "STATIC_REQUIRE|STATIC_REQUIRE_FALSE|STATIC_CHECK|STATIC_CHECK_FALSE"
)
CALL_RE = re.compile(rf"\b({MACROS})\s*\(")


def scan_call(text: str, open_idx: int):
    """返回与 text[open_idx]='(' 配对的闭括号下标；跳过字符串/字符字面量。"""
    depth = 0
    i = open_idx
    n = len(text)
    while i < n:
        c = text[i]
        if c in "\"'":
            q = c
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == q:
                    break
                i += 1
        elif c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def fix_file(p: pathlib.Path) -> int:
    text = p.read_text(encoding="utf-8")
    out = []
    pos = 0
    count = 0
    while True:
        m = CALL_RE.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        open_idx = m.end() - 1
        close_idx = scan_call(text, open_idx)
        if close_idx < 0:  # 括号不配对（不该发生），原样保留
            out.append(text[pos : m.end()])
            pos = m.end()
            continue
        inner = text[open_idx + 1 : close_idx]
        stripped = inner.strip()
        # 已是双括号包裹（(expr) 形式）则不重复包
        already = stripped.startswith("(") and stripped.endswith(")") and \
            scan_call(stripped, 0) == len(stripped) - 1
        if "&&" in inner and not already:
            out.append(text[pos:open_idx + 1])
            out.append("(" + inner + ")")
            out.append(")")
            count += 1
        else:
            out.append(text[pos:close_idx + 1])
        pos = close_idx + 1
    if count:
        p.write_text("".join(out), encoding="utf-8")
    return count


if __name__ == "__main__":
    total = 0
    for arg in sys.argv[1:]:
        n = fix_file(pathlib.Path(arg))
        print(f"{arg}: {n} 处已加括号")
        total += n
    print(f"合计 {total} 处")
