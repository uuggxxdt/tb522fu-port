#!/usr/bin/env python3
"""selfcheck.py - 交付包自检（无第三方依赖，可在任意机器上跑）

检查：compatible 一致性、必需 DT 属性、CONFIG 符号链、文件完整性、
      DTS 引用、补丁与源码一致、固件与驱动表一致、音频 DAI 名。

用法：python3 selfcheck.py
退出码：0 全通过，1 有 FAIL
"""
import os
import re
import sys

BASE = os.path.dirname(os.path.abspath(__file__))
ok = True


def rep(level, msg):
    global ok
    if level == "FAIL":
        ok = False
    print(f"[{level:4}] {msg}")


def read(name):
    with open(os.path.join(BASE, name), encoding="utf-8") as f:
        return f.read()


def main():
    dts = read("tb522fu-board.dtsi")
    led = read("leds-aw22xxx.c")
    ktz = read("ktz8869-backlight.c")
    snd = read("sm8750.c")
    panel = read("panel-novatek-nt36536.c")
    build = read("build.sh")

    print("=== compatible（DTS ↔ 驱动）===")
    for comp, src, what in [("boe,nt36536e", panel, "面板"),
                            ("awinic,aw22xxx-led", led, "氛围灯"),
                            ("ktz,ktz8869a", ktz, "背光"),
                            ("qcom,tb522fu-sndcard", snd, "声卡")]:
        good = comp in dts and comp in src
        rep("OK" if good else "FAIL", f"{what:6} {comp}")

    print("\n=== 驱动必需 DT 属性 ===")
    for need in ["reset-gpios", "vddio-supply", "vsp-supply", "vsn-supply",
                 "backlight = <", "reg = <0x6a>", "kinetic,current-num-sinks",
                 "qcom,wsa-macro", "qcom,wsa-codec"]:
        rep("OK" if need in dts else "FAIL", need)

    print("\n=== CONFIG 链（Kconfig ↔ Makefile ↔ build.sh）===")
    for short, obj in [("LEDS_AW22XXX", "leds-aw22xxx.o"),
                       ("BACKLIGHT_KTZ8869", "ktz8869-backlight.o"),
                       ("SND_SOC_SM8750", "snd-soc-sm8750.o")]:
        good = (f"config {short}" in build) and (obj in build) and (f"-e {short}" in build)
        rep("OK" if good else "FAIL", f"CONFIG_{short}")

    print("\n=== 文件完整性 ===")
    for f in ["panel-novatek-nt36536.c", "leds-aw22xxx.c", "ktz8869-backlight.c",
              "sm8750.c", "awinic,aw22xxx-led.yaml", "aw22-lights",
              "aw22-audio-sync", "aw22xxx-ambient.service", "aw22-audio-sync.service",
              "install-target.sh", "0001-panel-novatek-nt36536-add-BOE-NT36536E.patch"]:
        rep("OK" if os.path.exists(os.path.join(BASE, f)) else "FAIL", f)

    print("\n=== DTS 引用 ===")
    labels = set(re.findall(r"(\w+):\s*[\w,@\-\.]+\s*\{", dts))
    refs = set(re.findall(r"&(\w+)", dts))
    board_level = {"dsi0", "dsi1", "dsi0_out", "dsi1_out", "tlmm", "i2c11", "i2c16",
                   "qupv3_se8_spi", "lpass_wsa_macro", "wsa_swr_master",
                   "wsa_swr_clk_data_pinctrl", "wsa_swr_clk_data_sleep",
                   "vreg_l12b_1p8", "vreg_l13b_1p8", "vreg_l14b_3p0", "vreg_l4b_2p9"}
    unresolved = refs - labels - board_level
    rep("OK" if not unresolved else "FAIL", f"未解析: {sorted(unresolved) if unresolved else '无'}")

    print("\n=== 补丁 ↔ 源码 ===")
    patch = read("0001-panel-novatek-nt36536-add-BOE-NT36536E.patch")
    for token in ["boe_nt36536e_init_seq", "boe_nt36536e_dsc_cfg",
                  "boe_nt36536e_modes", "boe_nt36536e_desc", '"boe,nt36536e"']:
        rep("OK" if token in patch and token in panel else "FAIL", token)

    print("\n=== 固件 ↔ 驱动表 ===")
    fwdir = os.path.join(BASE, "firmware")
    fw = set(os.listdir(fwdir)) if os.path.isdir(fwdir) else set()
    used = set(re.findall(r'"(\d+_[a-z0-9_]+\.bin)"', led))
    rep("OK" if not (used - fw) else "FAIL", f"缺失固件: {sorted(used - fw) or '无'}")
    rep("OK" if not (fw - used) else "WARN", f"未引用固件: {sorted(fw - used) or '无'}")

    print("\n=== 音频 DAI 名 ===")
    for n in ["wsa_macro_rx1", "SPKR"]:
        rep("OK" if n in snd else "FAIL", n)

    print("\n=== Kconfig 符号陷阱 ===")
    # 只看 build.sh 的代码行，忽略注释
    code_lines = [ln for ln in build.splitlines() if not ln.lstrip().startswith("#")]
    code = "\n".join(code_lines)
    bad = []
    if "SND_SOC_LPASS_CDC" in code and "SND_SOC_LPASS_CDC_DMA" not in code:
        bad.append("build.sh 仍在使用不存在的 SND_SOC_LPASS_CDC")
    elif "-e SND_SOC_LPASS_CDC " in code:
        bad.append("build.sh 仍在使用不存在的 SND_SOC_LPASS_CDC")
    if "-e DRM_MIPI_DSI" in code:
        bad.append("build.sh 手动 -e 了 hidden 符号 DRM_MIPI_DSI")
    if "-e DRM_DISPLAY_DSC_HELPER" in code:
        bad.append("build.sh 手动 -e 了 hidden 符号 DRM_DISPLAY_DSC_HELPER")
    if "-e NEW_LEDS" not in code:
        bad.append("缺少 NEW_LEDS（LEDS_CLASS 依赖它）")
    for b in bad:
        rep("FAIL", b)
    if not bad:
        rep("OK", "无 Kconfig 符号陷阱")

    print("\n总体:", "全部通过 ✅" if ok else "存在 FAIL ❌")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
