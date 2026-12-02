#!/usr/bin/env bash
# verify-on-linux.sh - 在有内核树 + 交叉工具链的 Linux 上，一次性跑完所有可验证项，
#                      并把诊断抓到一个日志里（方便回帖）。
#
# 用法：
#   KERNEL_SRC=~/linux ./verify-on-linux.sh
# 产物：
#   ./verify-report.txt
set -uo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
KERNEL_SRC="${KERNEL_SRC:?请设置 KERNEL_SRC}"
ARCH="${ARCH:-arm64}"
CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
LOG="$HERE/verify-report.txt"
: > "$LOG"

say() { echo "$*" | tee -a "$LOG"; }
run() {
	local title="$1"; shift
	say ""
	say "### $title"
	say "\$ $*"
	"$@" >> "$LOG" 2>&1
	local rc=$?
	say "exit=$rc"
	return $rc
}

say "TB522FU 移植验证报告  $(date -Is)"
say "KERNEL_SRC=$KERNEL_SRC"
say "ARCH=$ARCH  CROSS_COMPILE=$CROSS_COMPILE"

# 0) 基线判断：面板驱动是否存在
PANEL="$KERNEL_SRC/drivers/gpu/drm/panel/panel-novatek-nt36536.c"
if [ -f "$PANEL" ]; then
	say "面板驱动存在: yes（基线 OK，>= v7.3-rc1）"
else
	say "面板驱动存在: NO —— 基线太老（v7.2.6 没有该驱动），请换 armada-os/linux master 或 v7.3-rc1"
fi

# 1) 补丁能否应用
run "补丁应用检查" git -C "$KERNEL_SRC" apply --check \
	"$HERE/0001-panel-novatek-nt36536-add-BOE-NT36536E.patch"

# 2) 包内自检
if command -v python3 >/dev/null; then
	run "交付包自检" python3 "$HERE/selfcheck.py"
else
	say ""
	say "### 交付包自检"
	say "跳过：没有 python3"
fi

# 3) 关键 Kconfig 符号是否真实存在（防止 scripts/config 静默忽略）
say ""
say "### Kconfig 符号存在性"
for sym in SND_SOC SND_SOC_QCOM SND_SOC_LPASS_MACRO_COMMON SND_SOC_LPASS_WSA_MACRO \
           SND_SOC_LPASS_RX_MACRO SND_SOC_WSA884X SOUNDWIRE SOUNDWIRE_QCOM \
           DRM_MSM DRM_MSM_DSI DRM_PANEL_NOVATEK_NT36536 \
           NEW_LEDS LEDS_CLASS BACKLIGHT_CLASS_DEVICE COMMON_CLK PM_CLK; do
	if grep -rq "^config $sym\$" "$KERNEL_SRC"/sound "$KERNEL_SRC"/drivers 2>/dev/null; then
		say "  OK    CONFIG_$sym"
	else
		say "  MISS  CONFIG_$sym   <-- 名字可能不对，scripts/config 会静默忽略"
	fi
done

# 4) 单独编译三个驱动对象（快，先暴露 API 错）
run "编译面板驱动" make -C "$KERNEL_SRC" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" \
	"drivers/gpu/drm/panel/panel-novatek-nt36536.o"
run "编译氛围灯驱动" make -C "$KERNEL_SRC" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" \
	"drivers/leds/leds-aw22xxx.o"
run "编译背光驱动" make -C "$KERNEL_SRC" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" \
	"drivers/video/backlight/ktz8869-backlight.o"
run "编译声卡驱动" make -C "$KERNEL_SRC" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" \
	"sound/soc/qcom/sm8750.o"

# 5) DTB 编译（需要板级 DTS 已 include 我们的 dtsi）
say ""
say "### dtbs"
if [ -d "$KERNEL_SRC/arch/$ARCH/boot/dts/qcom" ]; then
	make -C "$KERNEL_SRC" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" dtbs >> "$LOG" 2>&1
	say "dtbs exit=$?"
else
	say "跳过：找不到 arch/$ARCH/boot/dts/qcom"
fi

say ""
say "报告已写入 $LOG —— 把出错的段落贴回来即可。"
