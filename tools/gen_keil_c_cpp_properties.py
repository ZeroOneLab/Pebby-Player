#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
从 Keil 工程 (project.uvprojx) 自动生成 VS Code 的 .vscode/c_cpp_properties.json。
仅适用于 Keil MDK (uVision) 工程，工程结构为 ARM-ADS (STM32 等 ARM 平台)。

用法:
    python tools/gen_keil_c_cpp_properties.py

特性:
    - 自动解析工程里的 IncludePath 与 Define，转成 ${workspaceFolder}/... 相对路径
    - 自动探测本机 Keil 安装目录，并加入其编译器系统头文件目录
      (ARMCC\\include 或 ARMCLANG\\include)，解决 stdint.h/stddef.h 等系统头文件报错
    - 补齐 EXTRA_INCLUDE_PATHS 中的路径：Keil 靠 Target 的 <Device> 自动包含 CMSIS
      器件头目录，该目录不在工程的 <IncludePath> 里，IntelliSense 需显式给出
    - 换电脑 / 在 Keil 里增删文件后，重跑一次即可同步配置

可选环境变量:
    KEIL_DIR=...  指定 Keil 安装目录（优先于自动探测）
"""
import json
import os
import sys
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UVPROJX = os.path.join(ROOT, "board", "MDK-ARM", "Project.uvprojx")
UV_DIR = os.path.dirname(UVPROJX)
OUT = os.path.join(ROOT, ".vscode", "c_cpp_properties.json")

# Keil 常见安装位置（按优先级自动探测）
KEIL_CANDIDATES = [
    "C:/Programs/Keil_v5",
    "C:/Keil_v5",
    "D:/Programs/Keil_v5",
    "D:/Keil_v5",
    "E:/Keil_v5",
]

# Keil 靠 Target 的 <Device> 设置隐含包含 CMSIS 器件头目录，工程的 <IncludePath> 里没有；
# IntelliSense 没有这一层，需在此显式补齐（路径相对项目根，正斜杠）
EXTRA_INCLUDE_PATHS = [
    "board/stm32f4xx_hal/CMSIS/Device/ST/STM32F4xx/Include",
]


def find_keil_dir():
    env = os.environ.get("KEIL_DIR", "").strip()
    if env and os.path.isdir(env):
        return env
    for cand in KEIL_CANDIDATES:
        if os.path.isdir(cand):
            return cand
    return None


def find_compiler(keil_dir, use_ac6):
    """按 Keil 工程使用的编译器类型 (AC5/AC6) 探测可执行文件。"""
    if not keil_dir:
        return ""
    rel = "ARMCLANG/bin/armclang.exe" if use_ac6 else "ARMCC/bin/armcc.exe"
    cand = os.path.join(keil_dir, "ARM", rel)
    return cand.replace("\\", "/") if os.path.isfile(cand) else ""


def find_system_include(keil_dir, use_ac6):
    """返回编译器系统头文件目录（含 stdint.h/stddef.h 等），不存在则返回空。"""
    if not keil_dir:
        return []
    rel = "ARMCLANG/include" if use_ac6 else "ARMCC/include"
    cand = os.path.join(keil_dir, "ARM", rel)
    return [cand.replace("\\", "/")] if os.path.isdir(cand) else []


def to_workspace_path(p):
    """把相对 Keil 工程目录的路径转成 ${workspaceFolder}/... 形式；越界则跳过。"""
    if not p:
        return None
    abs_p = os.path.normpath(os.path.join(UV_DIR, p))
    try:
        if os.path.commonpath([ROOT, abs_p]) != ROOT:
            print(f"  [warn] 跳过项目根之外的路径: {p}")
            return None
    except ValueError:
        return None
    rel = os.path.relpath(abs_p, ROOT).replace("\\", "/")
    return "${workspaceFolder}/" + rel


def main():
    if not os.path.isfile(UVPROJX):
        print(f"[error] 找不到 Keil 工程: {UVPROJX}")
        sys.exit(1)

    tree = ET.parse(UVPROJX)
    targets = tree.getroot().find("Targets").findall("Target")

    for t in targets:
        vc = t.find(".//Cads/VariousControls")
        if vc is None:
            continue
        name = t.findtext("TargetName", "project")
        defines = [d.strip() for d in (vc.findtext("Define") or "").split(",") if d.strip()]
        raw_paths = [p.strip() for p in (vc.findtext("IncludePath") or "").split(";") if p.strip()]
        if not defines and not raw_paths:
            continue  # 跳过空配置的 Target

        uac6_el = t.find("uAC6")
        use_ac6 = bool(uac6_el is not None and uac6_el.text and int(uac6_el.text) != 0)

        keil_dir = find_keil_dir()
        compiler = find_compiler(keil_dir, use_ac6)
        sys_inc = find_system_include(keil_dir, use_ac6)

        include_path = list(sys_inc)  # 系统头文件目录放最前
        for p in raw_paths:
            ws = to_workspace_path(p)
            if ws:
                include_path.append(ws)
        for p in EXTRA_INCLUDE_PATHS:  # Keil <Device> 隐含的器件头目录
            ws = "${workspaceFolder}/" + p
            if ws not in include_path:
                include_path.append(ws)

        config = {
            "name": "Keil-" + name,
            "includePath": include_path,
            "defines": defines,
            "compilerPath": compiler,
            "cStandard": "c99",
            "cppStandard": "c++11",
            "intelliSenseMode": "windows-clang-arm" if use_ac6 else "windows-gcc-arm",
        }
        data = {"configurations": [config], "version": 4}

        os.makedirs(os.path.dirname(OUT), exist_ok=True)
        with open(OUT, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, indent=4)

        print(f"[ok] 已生成 {OUT}")
        print(f"     Target        : {name}")
        print(f"     宏定义        : {len(defines)} 个")
        print(f"     工程 Include  : {len(include_path) - len(sys_inc)} 个")
        print(f"     系统头文件目录: {sys_inc or '(未找到 Keil，需手动添加)'}")
        print(f"     编译器        : {compiler or '(未找到，已留空)'}")
        return

    print("[error] 工程中未找到有效的 C 编译配置 (Cads/VariousControls)")
    sys.exit(1)


if __name__ == "__main__":
    main()
