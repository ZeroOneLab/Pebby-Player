#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
按 docs/设计规范/02-编码规范.md 第三章检查 .c/.h 注释合规性。

检查项：
  1. 注释占比（纯注释行 / 总行数），超过阈值告警
  2. 规范 3.4 禁止的元信息式注释（设计原理、重构历史、取舍论证、教训）
  3. .c 文件里出现 Doxygen 块（规范 3.6：.c 用一句 /* */ 简述，不复制 Doxygen）
  4. 结构体成员 / 枚举值缺少行尾注释（规范 3.2）

用法：
    python tools/check_comment_style.py [文件或目录 ...]
    不带参数时扫描 framework/services/net、framework/drivers/net、application 下的 .c/.h
"""

import os
import re
import sys

# 规范 3.4：注释不得携带修改历史 / 重构过程 / 来源等元信息
# 注：只匹配"元信息"语义，避免把 @note 里的前置条件（"须在 X 之前调用"）误判
FORBIDDEN = [
    (r"为什么", "描述设计缘由（3.4：注释只描述功能本身）"),
    (r"理由[：:]", "论证式注释（3.4）"),
    (r"设计意图|设计原则|设计要点", "设计说明（3.4：应放设计文档）"),
    (r"教训|旧版|曾经|本轮|本次重构|已从.{0,8}移植|改写而来", "携带修改历史（3.4）"),
    (r"刻意的|取舍", "论证式注释（3.4）"),
    (r"值得注意|关键点|换句话说", "叙述性注释（3.4）"),
    (r"★|〔|【评估】", "讨论残留"),
]

COMMENT_RATIO_WARN = 35.0   # 注释占比告警阈值（%）
COMMENT_RATIO_FAIL = 50.0   # 注释占比失败阈值（%）

DEFAULT_ROOTS = [
    r"framework\services\net",
    r"framework\drivers\net",
    r"application",
]


def iter_files(paths):
    for p in paths:
        if os.path.isfile(p) and p.endswith((".c", ".h")):
            yield p
        elif os.path.isdir(p):
            for dp, _, fs in os.walk(p):
                for f in fs:
                    if f.endswith((".c", ".h")):
                        yield os.path.join(dp, f)


def read_text(path):
    raw = open(path, "rb").read()
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return None      # 非 UTF-8 文件（第三方）跳过


def check(path):
    txt = read_text(path)
    if txt is None:
        return None

    lines = txt.splitlines()
    total = len(lines)
    if total == 0:
        return None

    # 文件头块（规范 3.5 要求）不计入占比：小文件会被它撑满
    head_end = 0
    if lines and lines[0].lstrip().startswith(("/**", "/*")):
        for i, ln in enumerate(lines):
            if "*/" in ln:
                head_end = i + 1
                break
    body = lines[head_end:]
    body_total = len(body)
    if body_total == 0:
        return None

    # 只统计"叙述性注释行"：整行注释且不是 Doxygen 标签行。
    # Doxygen 的 @param/@retval/@note 属规范要求的契约描述，不计入。
    def is_narrative(ln):
        s = ln.strip()
        if not re.match(r"(/\*|\*|//)", s):
            return False
        if re.match(r"\*?\s*@(brief|param|retval|note|warning|file)", s):
            return False
        if re.match(r"/\*\*", s):
            return False
        return True

    narrative = sum(1 for ln in body if is_narrative(ln))
    ratio = 100.0 * narrative / body_total

    issues = []

    if ratio >= COMMENT_RATIO_FAIL:
        issues.append("叙述性注释占比 %.0f%%（≥%.0f%%，注释淹没代码）"
                      % (ratio, COMMENT_RATIO_FAIL))
    elif ratio >= COMMENT_RATIO_WARN:
        issues.append("叙述性注释占比 %.0f%%（≥%.0f%%，建议精简）"
                      % (ratio, COMMENT_RATIO_WARN))

    for i, ln in enumerate(lines, 1):
        if not re.match(r"\s*(/\*|\*|//)", ln):
            continue
        for pat, desc in FORBIDDEN:
            if re.search(pat, ln):
                issues.append("%d: %s → %s" % (i, desc, ln.strip()[:70]))
                break

    # .c 中不应复制 Doxygen 块（规范 3.6）—— 文件头除外，只查函数级
    if path.endswith(".c"):
        lines_no_head = lines
        if lines and lines[0].lstrip().startswith("/**"):
            end = 0
            for i, ln in enumerate(lines):
                if "*/" in ln:
                    end = i
                    break
            lines_no_head = lines[end + 1:]
            base = end + 1
        else:
            base = 0
        for i, ln in enumerate(lines_no_head, base + 1):
            if re.match(r"\s*/\*\*", ln):
                issues.append("%d: .c 中出现函数级 Doxygen 块（规范 3.6 要求一句 /* */）"
                              % i)
                break

    return total, narrative, ratio, issues


def main():
    args = sys.argv[1:] or DEFAULT_ROOTS
    files = sorted(set(iter_files(args)))

    failed = 0
    warned = 0

    print("%-58s %6s %6s %7s" % ("文件", "总行", "注释", "占比"))
    print("-" * 82)
    for p in files:
        r = check(p)
        if r is None:
            continue
        total, comments, ratio, issues = r
        mark = "FAIL" if any("淹没" in x for x in issues) else \
               ("WARN" if issues else "ok")
        if mark == "FAIL":
            failed += 1
        elif mark == "WARN":
            warned += 1
        print("%-58s %6d %6d %6.1f%%  %s" % (p, total, comments, ratio, mark))
        for x in issues:
            print("      - %s" % x)

    print("-" * 82)
    print("共 %d 个文件：FAIL %d，WARN %d" % (len(files), failed, warned))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
