#!/usr/bin/env bash
# install-target.sh - 在已启动 ArmadaOS 的 TB522FU 上安装用户态部分
#
# 用法（在设备上，root）：
#   ./install-target.sh
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
PREFIX="${PREFIX:-/usr/local}"

echo "==> 安装 CLI"
install -m 755 "$HERE/aw22-lights"        "$PREFIX/bin/aw22-lights"
install -m 755 "$HERE/aw22-audio-sync"    "$PREFIX/bin/aw22-audio-sync"

echo "==> 安装 systemd 服务"
install -m 644 "$HERE/aw22xxx-ambient.service"  /etc/systemd/system/
install -m 644 "$HERE/aw22-audio-sync.service"  /etc/systemd/system/
install -m 644 "$HERE/tb522fu-audio-mux.service" /etc/systemd/system/

echo "==> 安装特效固件"
install -d /lib/firmware
install -m 644 "$HERE"/firmware/*.bin /lib/firmware/

echo "==> 启用默认氛围灯（开机常亮，暖白）"
cat > /etc/aw22-lights.conf <<'EOF'
AW22_COLOR=FFCC88
AW22_BRIGHTNESS=96
EOF
systemctl daemon-reload
systemctl enable --now aw22xxx-ambient.service || true
systemctl enable tb522fu-audio-mux.service || true   # 开机把 WSA RX MUX 选到 AIF1_PB
systemctl enable aw22-audio-sync.service || true   # 不自动启动，避免默认就律动

echo
echo "==> 完成。验证："
echo "  aw22-lights --status"
echo "  aw22-lights --color FF8800 --brightness 200"
echo "  echo breath > /sys/class/leds/*rgb*/effect"
echo
echo "音频律动（手动启动）：systemctl start aw22-audio-sync.service"
