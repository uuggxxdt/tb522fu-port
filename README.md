# TB522FU 移植交付包（第一批）

生成时间：2026-12-03

> **上机请按 [`上机验证清单.md`](上机验证清单.md) 走**，每一步都有成功判据和失败分支。

| 文件 | 用途 |
|---|---|
| `0001-panel-novatek-nt36536-add-BOE-NT36536E.patch` | 面板驱动补丁（新增 BOE NT36536E 条目） |
| `panel-novatek-nt36536.c` | 打补丁后的完整源码（可直接替换） |
| `tb522fu-board.dtsi` | 面板 / 触摸 / 氛围灯 设备树片段 |

---

## 1. 基线选择（重要）

面板驱动 `panel-novatek-nt36536.c` **不在 Linux v7.2.6**，在 **v7.3-rc1 / armada-os/linux master**。
Armada 的 `packages/kernel` 是从 kernel.org 拉纯 stable 7.2.6 + 321 个补丁构建的，且 main 分支里没有这个驱动，也没有 Lenovo DTS。

**因此移植基线用**：
- `https://github.com/armada-os/linux`（master）
- 或 `gregkh/linux` 的 `v7.3-rc1`

## 2. 应用面板补丁

```bash
cd linux
git apply /path/to/0001-panel-novatek-nt36536-add-BOE-NT36536E.patch
# 或者在补丁不匹配时直接覆盖：
cp /path/to/panel-novatek-nt36536.c drivers/gpu/drm/panel/
```

补丁内容（176 行新增）：

1. `boe_nt36536e_init_seq()` —— 73 条 DCS 命令，由官方 DT 的 681 字节序列**机械转换**而来，未做任何改写；末尾保留 16ms → sleep-out → 105ms → display-on → 20ms 的原厂延时。
2. `boe_nt36536e_dsc_cfg` —— DSC v1.2，slice 960×20 ×2，bpc 10，bpp 8，block prediction。
3. `boe_nt36536e_modes[]` —— 5 档（144/120/90/60/30 Hz），双链路 3840×2560。
4. `boe_nt36536e_desc` —— 275×183mm，lanes=4，RGB101010，`is_dual_dsi = true`。
5. of_match 增加 `"boe,nt36536e"`。

### 时钟计算（与 Y700 驱动同一公式）

```
clock = (1920 + hfp + hsa + hbp) * 2 * (2560 + vfp + 2 + vbp) * fps / 1000
```

| fps | htotal(每路) | vtotal | clock |
|---|---|---|---|
| 144 | 2024 | 2640 | 1,538,887 kHz |
| 120 | 2090 | 2860 | 1,434,576 kHz |
| 90 | 2394 | 2640 | 1,137,628 kHz |
| 60 | 2090 | 5720 | 1,434,576 kHz |
| 30 | 2090 | 11440 | 1,434,576 kHz |

120/60/30 三档 clock 完全相同，验证了"靠拉长 VFP 降频"的推断，是正确性自检点。

## 3. 配置项

`packages/kernel/config/armada-kernel.config.overrides` 里加一行：

```
CONFIG_DRM_PANEL_NOVATEK_NT36536=y
```

> `CONFIG_DRM_MSM_DSI_DSC` **不存在**；DSC 由 `DRM_MSM_DSI` 无条件 `select DRM_DISPLAY_DSC_HELPER`，Armada 实配已 `=y`，无需额外开关。

## 4. 设备树

把 `tb522fu-board.dtsi` include 进 sm8750 板级 DTS，确认 dsi0 上三条属性存在：

```dts
qcom,dual-dsi-mode;
qcom,sync-dual-dsi;
qcom,master-dsi;
```

广播是 MSM host 层的（`dsi_manager.c`），面板驱动只往 DSI1 发命令，不需要额外处理。

**待确认项（已收敛）：**

| 项 | 现状 | 依据 |
|---|---|---|
| `lanes` | **4（已确认）** | vendor DT：`qcom,mdss-dsi-lane-map = "lane_map_0123"` |
| 背光 | **KTZ8869**（`ktz,ktz8869a` @ i2c 0x11） | 设备上 `ktz8869a/b` LED 设备 + DT 节点；需 backlight 驱动，上游 `ktz8866` 可参考 |
| 面板供电 rail 名 | vci→vsp、tvdd→vsn 复用 | 查 TLMM/PMIC 实际 rail（示例名需按板子改） |
| 双路 init 是否需不同序列 | 大概率不需要 | 第一版两路同序列，若 DSI1 异常再拆 |

## 5. 构建与验证

```bash
# 1) 只编内核和 DTB
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- defconfig
scripts/config -e DRM_PANEL_NOVATEK_NT36536 -e DRM_MSM -e DRM_MSM_DSI
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j$(nproc) Image dtbs

# 2) 打 boot 镜像（armada 的方式：kernel + initramfs + dtb）
#    参考 armada 的 boot 构建脚本，产物写到 boot 分区

# 3) EDL 只写 boot 分区做验证（不动 GPT）
#    用已验证可用的组合：
#    ColorOS 包里的 QSaharaServer.exe(214KB) + 它的 xbl_s_devprg_ns.melf
#    然后 fh_loader 写 boot_a
```

**验证判据**：能进 initramfs（`console=tty0` 有输出）→ 说明 DTB 被接受；再看能否点亮。

## 6. 风险

1. **lanes 猜错** → 完全不亮，改一个数字即可。
2. **供电 rail 名不对** → probe 时 `-ENODEV`，看 dmesg。
3. **DSC 参数**（slice_height 20、bpp 8）来自 vendor DT，理论上正确；若花屏，优先核对 slice_height。
4. **双 DSI 不同步** → 半屏/撕裂，检查 `qcom,sync-dual-dsi`。

## 6.5 背光（KTZ8869）

面板节点里没有背光属性，实际背光 IC 是 **Kinetic KTZ8869**（`ktz,ktz8869a` @ i2c 0x11，另一颗 `ktz8869b`）。

| 文件 | 说明 |
|---|---|
| `ktz8869-backlight.c` | backlight class 驱动（203 行），11 位亮度 0-2047 |

`drm_panel_of_backlight()` 要的是 **backlight class** 设备，而厂商在 Android 侧注册的是 LED class（`/sys/class/leds/ktz8869b`），所以这里改写为 backlight 驱动。

**寄存器地址是"同族推定"**：厂商 `.ko` 的寄存器命名（`KTZ8869A_DISP_BB_LSB/BB_MSB/BL_ENABLE/BC1/BC2/BIAS_CONF1-3/DIMMING/FLAGS/FULL_CURRENT`）与 mainline `ktz8866.c` 逐项对应，故沿用其地址表。首次上机请先核对 `DEVICE_ID(0x01)`，读数不对优先怀疑偏移。

API 与 upstream `ktz8866.c` 逐项对齐：`backlight_get_brightness`、`BACKLIGHT_SCALE_LINEAR`、`devm_backlight_device_register`、`BL_CORE_SUSPENDRESUME`、`devm_regmap_init_i2c` 用法一致；内存分配用 `devm_kzalloc()`（upstream 用了更新的 `devm_kzalloc_obj()`，两者在 7.3 并存）。

## 7. 氛围灯（AW22xxx）

| 文件 | 说明 |
|---|---|
| `leds-aw22xxx.c` | Linux LED class 驱动。协议由厂商 `.ko` 反汇编还原（SMBus 字节读写，`0x01=0x55` 使能，通道 `0x04/0x05/0x06`，页选择 `0xFF`） |
| `aw22-lights` | 用户态 CLI（`/usr/local/bin/`），支持颜色/亮度/特效 |
| `aw22xxx-ambient.service` | systemd 开机初始化 |

设备树节点见 `tb522fu-board.dtsi`（`awinic,aw22xxx-led` @ i2c16 0x6a，复位 GPIO29，中断 GPIO176）。

### 内核集成（三处改动）

```makefile
# drivers/leds/Makefile
obj-$(CONFIG_LEDS_AW22XXX)		+= leds-aw22xxx.o
```

```kconfig
# drivers/leds/Kconfig
config LEDS_AW22XXX
	tristate "LED support for Awinic AW22xxx LED controller"
	depends on LEDS_CLASS
	depends on I2C
	select REGMAP_I2C
	help
	  This option enables support for the Awinic AW22xxx LED controller,
	  used for the rear ambient light on the Lenovo Legion Y900 13".
```

```
# 文件放到 drivers/leds/leds-aw22xxx.c
# 绑定文档放到 Documentation/devicetree/bindings/leds/awinic,aw22xxx-led.yaml
```

配置项追加到 `armada-kernel.config.overrides`：

```
CONFIG_LEDS_AW22XXX=y
```


安装：

```bash
install -m 755 aw22-lights /usr/local/bin/
install -m 644 aw22xxx-ambient.service /etc/systemd/system/
systemctl enable --now aw22xxx-ambient.service

# 手动控制
aw22-lights --color FF8800 --brightness 200
aw22-lights --status
```

> 驱动里 `brightness_set` 用直接写通道的方式实现；厂商原本走 `0x20` 表指针 + `0x21/0x22` 表数据（亮度曲线表）。若要原厂非线性曲线，需从 `.rodata` 继续提取表内容。

**硬件特效（11 种，芯片型号 AW22118/AW22127）**：驱动已暴露 `effect` 属性，接受名字或编号：

```
echo breath        > /sys/class/leds/*rgb*/effect
echo 7             > /sys/class/leds/*rgb*/effect    # 音频律动
```

**固件已提取**（`firmware/` 下 15 个 `.bin`，从 `super_7.img` 的 ext4 里解出）：

```bash
install -m 644 firmware/*.bin /lib/firmware/
```

驱动用 `request_firmware()` 加载后整段回放：blob 格式为 **16 字节头 + N 个 4 字节记录（`04 07 <reg> <val>`）**，按 (reg,val) 成对写 I2C 即可（15/15 文件格式一致，已校验）。没有装固件时 `effect` 返回 `-ENOENT` 并打警告，不影响亮度/颜色功能。

### 音频律动（可选）

```bash
install -m 755 aw22-audio-sync /usr/local/bin/
install -m 644 aw22-audio-sync.service /etc/systemd/system/
systemctl enable --now aw22-audio-sync.service
```

原理：`parec` 抓默认 sink 的 monitor → 每 40ms 算 RMS → 平滑后写 `brightness`。
芯片**没有音频输入通路**，厂商的 `7_aduio.bin` 只是灯效模式，真正的随音乐律动必须在主机侧算。

> 脚本（116 行）已过 Python 语法检查，未在 SteamOS 实测。

## 8. 音频

- 评估：`音频-评估与方案.md`（LPASS CDC + WSA884x/SoundWire，绕过 AudioReach）
- 代码：`sm8750.c` —— ASoC machine driver 骨架，绑定 `qcom,sm8750-sndcard`，DAI link 为 `lpass-wsa-macro` → 两个 `wsa884x-*` codec
- DTS：`tb522fu-board.dtsi` 里的 `sound` / `wsa884x_1` / `wsa884x_2` 节点，`sound-name-prefix` 必须与驱动里的 `COMP_CODEC` 名一致

> `sm8750.c` 已按 ASoC API 审计修正 6 处，并补齐 DAPM 路由（2 条：`wsa884x-{1,2} IN` ← `WSA_SPK{1,2} OUT`）。耳机/WCD939x 属阶段 2。
>
> **注意 MUX 默认值**：`lpass-wsa-macro` 的 `WSA RX0/RX1 MUX` 上电是 `ZERO`（断开），只加路由不出声。`tb522fu-audio-mux.service` 会在开机时把两条 mux 选到 `AIF1_PB`。

**ASoC 审计修正记录（对照 `soc.h` / `soc-core.c` / `wsa884x.c` / `lpass-wsa-macro.c`）：**

| # | 原问题 | 修正 |
|---|---|---|
| 1 | `.dpcm_playback` 字段不存在 | 删除 |
| 2 | CPU DAI 名 `lpass-wsa-macro` 错 | 改 `wsa_macro_rx1` |
| 3 | Codec DAI 名 `wsa884x-pcm` 错 | 改 `SPKR` |
| 4 | 用 `wsa884x-1/2` 匹配组件名（`sound-name-prefix` 不改 component name） | 改用 DT phandle（`qcom,wsa-codec`） |
| 5 | `card->dev` 在 `snd_soc_of_parse_card_name()` 之后赋值 → probe 必失败 | 移到之前 |
| 6 | compatible `qcom,sm8750-sndcard` 与上游 `sc8280xp.c` 冲突抢绑 | 改 `qcom,tb522fu-sndcard` |

## 9. 一键构建

```bash
KERNEL_SRC=~/linux ./build.sh
```

脚本会：应用面板补丁（失败则直接覆盖）→ 拷贝三个驱动 → 追加 Kconfig/Makefile 条目 → 打配置 → 编 `Image dtbs modules`。

## 9.5 自检与安装

```bash
python3 selfcheck.py          # 交付包内部一致性（compatible/CONFIG/DTS引用/固件）
./install-target.sh           # 在设备上装 CLI + service + 固件
```

`selfcheck.py` 无第三方依赖，改完文件后跑一遍，能提前发现"编译不报错但运行必炸"的不一致。

## 9.6 Linux 侧一键验证

```bash
KERNEL_SRC=~/linux ./verify-on-linux.sh
# 报告写入 verify-report.txt
```

会依次做：基线判断（面板驱动是否存在）→ 补丁 `git apply --check` → 包内自检 → **Kconfig 符号存在性**（防 `scripts/config` 静默忽略）→ 四个驱动对象单独编译 → `dtbs`。

编译报错会全部落到 `verify-report.txt`，把出错段落贴回来即可。

## 9. 验证状态（重要）

本机没有 `aarch64-linux-gnu-gcc`、WSL 也无发行版，**无法做内核构建**。已做的验证分三层：

| 层级 | 手段 | 覆盖 |
|---|---|---|
| 1. 源码审计 | 对照真实内核头（`leds.h` / `soc.h` / `soc-core.c` / Kconfig）逐字段核对 | 抓出 12 个真问题 |
| 2. **C 前端检查** | 便携 zig（clang 0.13）+ 手写 mock 头，`-target aarch64-linux-gnu -fsyntax-only` | `leds-aw22xxx.c` **0 error**；`ktz8869-backlight.c` 修完 mock 后无报错 |
| 3. 一致性自检 | `selfcheck.py` | 9 类全绿 |

详见 `编译验证记录.md`。**仍未做**：真内核对象编译（需 Linux + 内核树）、`dtc`、面板与声卡驱动的前端检查。

| 产物 | 验证方式 | 结果 |
|---|---|---|
| 面板补丁 | 与 `armada-os/linux master` 源码逐结构对照（本地副本 `armada-research/`） | 结构一致；DCS 序列由脚本机械转换，未手改 |
| 面板时钟 | 自检：120/60/30 Hz clock 均 = 1,434,576 kHz | 通过（符合 VFP 拉伸逻辑） |
| `leds-aw22xxx.c` | 对照真实 `include/linux/leds.h`（v7.3/master）逐项审计 | `led_classdev.groups`、`dev`、`brightness` 类型、`led_init_data` 字段、`brightness_set_blocking` 签名、`devm_led_classdev_register_ext` 签名 **全部匹配** |
| 驱动结构 | 括号配平 / 函数计数 / 关键符号存在性 | 通过 |
| DTS 片段 | 括号配平、label 与 phandle 引用一致性 | 通过（已修正 `ktz8869_backlight` 标签缺失） |

**审计中发现并修正的问题：**
1. `backlight = <&ktz8869_backlight>` 引用了不存在的 label → 已把节点改名为 `ktz8869_backlight:`。
2. 缺少 `#include <linux/sysfs.h>`（`sysfs_emit`）与 `<linux/kernel.h>`（`kstrtouint`）→ 已补。
3. probe 里初始化后没有把默认亮度写下去 → 已加 `brightness = 128` 并调用 `aw22xxx_update_channels()`。

**仍未验证**：真编译（需要内核树 + 工具链）、DTB 编译（`dtc`）、运行期行为。

**下一步最省时间的动作**：在有 `aarch64-linux-gnu-` 的机器上跑

```bash
make drivers/gpu/drm/panel/panel-novatek-nt36536.o
make drivers/leds/leds-aw22xxx.o
make ARCH=arm64 dtbs
```

把报错贴回来。
