#!/usr/bin/env bash
# build.sh - TB522FU 移植产物一键构建
#
# 用法:
#   KERNEL_SRC=~/linux ./build.sh            # 默认 out=./out
#   KERNEL_SRC=~/linux ARCH=arm64 ./build.sh
#
# 前提:
#   - 内核树为 armada-os/linux master 或 v7.3-rc1（面板驱动只在这两个基线存在）
#   - 已安装 aarch64 交叉工具链（aarch64-linux-gnu- 或 LLVM=1）
#   - 目录里放好本 package 的文件
set -euo pipefail

KERNEL_SRC="${KERNEL_SRC:?请设置 KERNEL_SRC 指向内核树}"
ARCH="${ARCH:-arm64}"
OUT="${OUT:-$(pwd)/out}"
HERE="$(cd "$(dirname "$0")" && pwd)"

# LLVM=1 时用 clang/llvm（GitHub Actions 默认方案），否则用交叉 gcc
if [ "${LLVM:-0}" = "1" ]; then
	TOOLCHAIN="LLVM=1"
else
	CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
	TOOLCHAIN="CROSS_COMPILE=$CROSS_COMPILE"
fi

echo "==> 内核树: $KERNEL_SRC"
echo "==> 输出:   $OUT"
echo "==> 工具链: $TOOLCHAIN"
mkdir -p "$OUT"

# ---------- 1. 面板驱动 ----------
PANEL_DIR="$KERNEL_SRC/drivers/gpu/drm/panel"
PANEL_SRC="$PANEL_DIR/panel-novatek-nt36536.c"

if ! grep -q 'boe,nt36536e' "$PANEL_SRC" 2>/dev/null; then
	if git -C "$KERNEL_SRC" apply --check "$HERE/0001-panel-novatek-nt36536-add-BOE-NT36536E.patch" 2>/dev/null; then
		echo "==> 应用面板补丁"
		git -C "$KERNEL_SRC" apply "$HERE/0001-panel-novatek-nt36536-add-BOE-NT36536E.patch"
	else
		echo "==> 补丁不适用，直接覆盖面板驱动"
		cp "$HERE/panel-novatek-nt36536.c" "$PANEL_SRC"
	fi
else
	echo "==> 面板补丁已应用，跳过"
fi

# ---------- 2. LED 驱动 + 背光 + 音频 ----------
echo "==> 拷贝驱动文件"
cp "$HERE/leds-aw22xxx.c"        "$KERNEL_SRC/drivers/leds/"
cp "$HERE/ktz8869-backlight.c"   "$KERNEL_SRC/drivers/video/backlight/"
cp "$HERE/sm8750.c"              "$KERNEL_SRC/sound/soc/qcom/"
mkdir -p "$KERNEL_SRC/Documentation/devicetree/bindings/leds"
cp "$HERE/awinic,aw22xxx-led.yaml" "$KERNEL_SRC/Documentation/devicetree/bindings/leds/"

add_line() {
	local file="$1" line="$2" marker="$3"
	grep -q "$marker" "$file" || echo "$line" >> "$file"
}
add_line "$KERNEL_SRC/drivers/leds/Makefile" \
	'obj-$(CONFIG_LEDS_AW22XXX)		+= leds-aw22xxx.o' 'leds-aw22xxx.o'
add_line "$KERNEL_SRC/drivers/video/backlight/Makefile" \
	'obj-$(CONFIG_BACKLIGHT_KTZ8869)	+= ktz8869-backlight.o' 'ktz8869-backlight.o'
add_line "$KERNEL_SRC/sound/soc/qcom/Makefile" \
	'snd-soc-sm8750-y := sm8750.o
obj-$(CONFIG_SND_SOC_SM8750) += snd-soc-sm8750.o' 'snd-soc-sm8750'

# Kconfig 条目（位置无关，追加到文件末尾即可被读取）
if ! grep -q 'CONFIG_LEDS_AW22XXX' "$KERNEL_SRC/drivers/leds/Kconfig"; then
	cat >> "$KERNEL_SRC/drivers/leds/Kconfig" <<'EOF'

config LEDS_AW22XXX
	tristate "LED support for Awinic AW22xxx LED controller"
	depends on LEDS_CLASS
	depends on I2C
	help
	  Rear ambient light on the Lenovo Legion Y900 13" (TB522FU).
EOF
fi

if ! grep -q 'BACKLIGHT_KTZ8869' "$KERNEL_SRC/drivers/video/backlight/Kconfig"; then
	cat >> "$KERNEL_SRC/drivers/video/backlight/Kconfig" <<'EOF'

config BACKLIGHT_KTZ8869
	tristate "Kinetic KTZ8869 Backlight Driver"
	depends on BACKLIGHT_CLASS_DEVICE
	depends on I2C
	help
	  Backlight for the Lenovo Legion Y900 13" (TB522FU) panel.
EOF
fi

if ! grep -q 'SND_SOC_SM8750' "$KERNEL_SRC/sound/soc/qcom/Kconfig"; then
	cat >> "$KERNEL_SRC/sound/soc/qcom/Kconfig" <<'EOF'

config SND_SOC_SM8750
	tristate "ASoC Machine driver for SM8750 platforms"
	depends on SND_SOC
	help
	  Sound card for SM8750 tablets (Lenovo Legion Y900 13" / TB522FU).
	  DAI link: lpass-wsa-macro -> wsa884x x2 over SoundWire.
EOF
fi

# ---------- 3. 配置 ----------
echo "==> 追加配置"
CONF="$KERNEL_SRC/.config"
if [ ! -f "$CONF" ]; then
	make -C "$KERNEL_SRC" ARCH="$ARCH" $TOOLCHAIN defconfig
fi

CFG="$KERNEL_SRC/scripts/config --file $CONF"
# 注意：DRM_MIPI_DSI / DRM_DISPLAY_DSC_HELPER 是 hidden bool（无 prompt），
# 由 DRM_MSM_DSI select；手动 -e 会被 olddefconfig 重置，所以不要写。
$CFG -e DRM_MSM -e DRM_MSM_DSI
$CFG -e DRM_PANEL_NOVATEK_NT36536
# LEDS_CLASS 在 `if NEW_LEDS` 内，必须同时开 NEW_LEDS
$CFG -e NEW_LEDS -e LEDS_CLASS -e LEDS_AW22XXX
$CFG -e BACKLIGHT_CLASS_DEVICE -e BACKLIGHT_KTZ8869
$CFG -e SND_SOC -e SND_SOC_QCOM -e SND_SOC_SM8750
# LPASS macro 依赖 COMMON_CLK + PM_CLK；WSA884x 依赖 SOUNDWIRE
$CFG -e COMMON_CLK -e PM_CLK
$CFG -e SND_SOC_LPASS_MACRO_COMMON -e SND_SOC_LPASS_RX_MACRO -e SND_SOC_LPASS_WSA_MACRO
$CFG -e SND_SOC_WSA884X -e SOUNDWIRE -e SOUNDWIRE_QCOM
# 上游没有 CONFIG_SND_SOC_LPASS_CDC 这个符号（厂商树的叫法），不要写
make -C "$KERNEL_SRC" ARCH="$ARCH" $TOOLCHAIN olddefconfig

# ---------- 4. 先单独编译四个驱动（快速暴露 API 错误） ----------
echo "==> 逐个编译驱动对象"
for obj in drivers/gpu/drm/panel/panel-novatek-nt36536.o \
           drivers/leds/leds-aw22xxx.o \
           drivers/video/backlight/ktz8869-backlight.o \
           sound/soc/qcom/sm8750.o; do
	echo "--- $obj"
	make -C "$KERNEL_SRC" ARCH="$ARCH" $TOOLCHAIN -j"$(nproc)" "$obj"
done

# ---------- 5. 完整编译 ----------
echo "==> 编译 Image + modules（dtbs 容错，板级 DTS 可能还没合并）"
make -C "$KERNEL_SRC" ARCH="$ARCH" $TOOLCHAIN -j"$(nproc)" Image modules

echo "==> 编译 dtbs（失败不中断）"
if ! make -C "$KERNEL_SRC" ARCH="$ARCH" $TOOLCHAIN -j"$(nproc)" dtbs; then
	echo "!!> dtbs 失败：通常是 tb522fu-board.dtsi 还没 include 进板级 DTS，不影响 Image/modules"
fi

echo
echo "==> 完成"
echo "产物:"
echo "  $KERNEL_SRC/arch/$ARCH/boot/Image"
echo "  $KERNEL_SRC/arch/$ARCH/boot/dts/qcom/*.dtb"
echo
echo "下一步:"
echo "  1) 把 tb522fu-board.dtsi include 进板级 DTS 后重新 make dtbs"
echo "  2) 用 EDL 只写 boot 分区验证（见 README 第 5 节）"


