// SPDX-License-Identifier: GPL-2.0-only
/*
 * leds-aw22xxx.c - Awinic AW22xxx LED controller (Lenovo Legion Y900 13" rear light)
 *
 * 协议来源：对 Lenovo TB522FU (ZUXOS 2.0.11.048) 的 leds_aw22xxx.ko 反汇编还原。
 * 芯片只使用两条 SMBus 原语：
 *     i2c_smbus_write_byte_data(client, reg, val)
 *     i2c_smbus_read_byte_data(client, reg)
 * 厂商驱动在失败时会延时 2-3ms 重试一次，这里保持一致。
 *
 * 已确认的寄存器（来自 aw22xxx_led_init / brightness_work / signal_led_store）：
 *   0x01  使能/软复位释放，写 0x55
 *   0x02  状态/模式
 *   0x04  通道1 亮度
 *   0x05  通道2 亮度 / 通道组选择
 *   0x06  通道3 亮度
 *   0x0b  通道配置
 *   0x20  间接寻址指针（表索引）
 *   0x21  表数据 0
 *   0x22  表数据 1
 *   0x23  表数据 2
 *   0xff  页选择
 *
 * 尚未确认：0x20 表的内容格式（厂商从 .rodata 常量表加载）。本驱动用
 * 直接写通道亮度的方式实现，效果等价但亮度曲线是线性的。若需要原厂曲线，
 * 把 aw22xxx_brightness_table() 换成从 DT 或固件读取。
 */

#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/leds.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#define AW22XXX_REG_ENABLE	0x01
#define AW22XXX_ENABLE_MAGIC	0x55
#define AW22XXX_REG_STATUS	0x02
#define AW22XXX_REG_MODE	0x02
#define AW22XXX_REG_PAGE	0xff
#define AW22XXX_REG_CH_CFG	0x0b
#define AW22XXX_REG_CH1		0x04
#define AW22XXX_REG_CH2		0x05
#define AW22XXX_REG_CH3		0x06
#define AW22XXX_REG_IDX		0x20
#define AW22XXX_REG_DATA0	0x21
#define AW22XXX_REG_DATA1	0x22
#define AW22XXX_REG_DATA2	0x23

#define AW22XXX_CHANNELS	3
#define AW22XXX_MAX_BRIGHT	255

/*
 * 硬件特效：厂商把每种特效编译成固件 blob，用 request_firmware() 下载进芯片
 * 的 IRAM（驱动里有 AW22XXX_DBGCTR_IRAM / _FLASH / _SFR 三个调试目标）。
 * 文件名与编号来自厂商 .ko 内嵌字符串，原文件在 /vendor/firmware/：
 *
 *   1_rainbow_spiral.bin                 彩虹螺旋
 *   2_color_change.bin                   颜色渐变
 *   3_color_pluse.bin                    彩色脉冲
 *   4_breath.bin                         呼吸
 *   5_circulation.bin                    循环流光
 *   6_on.bin                             常亮
 *   7_aduio.bin                          音频律动（麦克风/播放同步）
 *   8_strobe.bin                         频闪
 *   9_flicker_red/blue/whilte.bin        单色闪烁
 *   10_30_red / 10_60_blue / 10_100_green.bin  定色
 *   11_earthquake_light_synchronization.bin    震动同步
 *
 * 芯片型号：AW22118 / AW22127（驱动 probe 时按 chipid 打印）。
 * 这些 blob 需要 root 从设备拉取：adb pull /vendor/firmware/<name>.bin
 */
static const struct {
	const char *name;
	const char *file;
} aw22xxx_effects[] = {
	{ "off",		NULL },
	{ "rainbow_spiral",	"1_rainbow_spiral.bin" },
	{ "color_change",	"2_color_change.bin" },
	{ "color_pulse",	"3_color_pluse.bin" },
	{ "breath",		"4_breath.bin" },
	{ "circulation",	"5_circulation.bin" },
	{ "on",			"6_on.bin" },
	{ "audio",		"7_aduio.bin" },
	{ "strobe",		"8_strobe.bin" },
	{ "flicker",		"9_flicker_blue.bin" },
	{ "flicker_red",	"9_flicker_red.bin" },
	{ "flicker_white",	"9_flicker_whilte.bin" },
	{ "solid_red",		"10_30_red.bin" },
	{ "solid_blue",		"10_60_blue.bin" },
	{ "solid_green",	"10_100_green.bin" },
	{ "earthquake",		"11_earthquake_light_synchronization.bin" },
};
#define AW22XXX_NUM_EFFECTS	ARRAY_SIZE(aw22xxx_effects)

struct aw22xxx {
	struct i2c_client *client;
	struct led_classdev cdev;
	struct gpio_desc *reset_gpio;
	struct mutex lock;	/* 串行化所有 I2C 事务 */
	u8 rgb[AW22XXX_CHANNELS];
	u8 imax;
	u8 effect;
	bool powered;
};

static int aw22xxx_write(struct aw22xxx *priv, u8 reg, u8 val)
{
	struct i2c_client *client = priv->client;
	int ret;

	ret = i2c_smbus_write_byte_data(client, reg, val);
	if (ret < 0) {
		usleep_range(2000, 3000);
		ret = i2c_smbus_write_byte_data(client, reg, val);
	}
	if (ret < 0)
		dev_dbg(&client->dev, "write reg 0x%02x val 0x%02x failed: %d\n",
			reg, val, ret);
	return ret;
}

static int aw22xxx_read(struct aw22xxx *priv, u8 reg, u8 *val)
{
	struct i2c_client *client = priv->client;
	int ret;

	ret = i2c_smbus_read_byte_data(client, reg);
	if (ret < 0) {
		usleep_range(2000, 3000);
		ret = i2c_smbus_read_byte_data(client, reg);
	}
	if (ret < 0) {
		dev_dbg(&client->dev, "read reg 0x%02x failed: %d\n", reg, ret);
		return ret;
	}
	*val = ret;
	return 0;
}

/* 厂商 led_init 的时序，逐条照搬 */
static int aw22xxx_hw_init(struct aw22xxx *priv)
{
	u8 status;
	int ret;

	if (priv->reset_gpio) {
		gpiod_set_value_cansleep(priv->reset_gpio, 0);
		msleep(2);
		gpiod_set_value_cansleep(priv->reset_gpio, 1);
		msleep(2);
	}

	ret = aw22xxx_write(priv, AW22XXX_REG_ENABLE, AW22XXX_ENABLE_MAGIC);
	if (ret)
		return ret;

	aw22xxx_read(priv, AW22XXX_REG_STATUS, &status);

	aw22xxx_write(priv, AW22XXX_REG_PAGE, 0x02);
	aw22xxx_write(priv, AW22XXX_REG_MODE, 0x02);
	aw22xxx_write(priv, AW22XXX_REG_CH_CFG, 0x02);
	aw22xxx_read(priv, AW22XXX_REG_STATUS, &status);

	priv->powered = true;
	return 0;
}

/*
 * 把三通道亮度写进去。
 *
 * 厂商实现是：
 *   write(0x05, 0xff); read(0x04); write(0x04, 0xff);
 *   write(0x21, 0xe1); write(0x22, 0xe1); write(0x20, 0x02);
 *   write(0x23, 0x3d); write(0x20, 0x3d); write(0x05, 0x82);
 * 其中 0x20 是表指针。这里用直接通道写，避免依赖未还原的表格式。
 */
static int aw22xxx_update_channels(struct aw22xxx *priv)
{
	u8 scale = priv->cdev.brightness;
	int i, ret;

	for (i = 0; i < AW22XXX_CHANNELS; i++) {
		u8 v = (u8)((priv->rgb[i] * scale) / AW22XXX_MAX_BRIGHT);

		ret = aw22xxx_write(priv, AW22XXX_REG_CH1 + i, v);
		if (ret)
			return ret;
	}
	return 0;
}

static int aw22xxx_brightness_set(struct led_classdev *cdev,
				  enum led_brightness brightness)
{
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);
	int ret;

	mutex_lock(&priv->lock);
	if (!priv->powered) {
		ret = aw22xxx_hw_init(priv);
		if (ret) {
			mutex_unlock(&priv->lock);
			return ret;
		}
	}
	ret = aw22xxx_update_channels(priv);
	mutex_unlock(&priv->lock);

	return ret;
}

/* ---- sysfs: rgb / imax / hwen / effect ---- */

static ssize_t rgb_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);

	return sysfs_emit(buf, "%u %u %u\n", priv->rgb[0], priv->rgb[1], priv->rgb[2]);
}

static ssize_t rgb_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);
	unsigned int r, g, b;
	int ret;

	if (sscanf(buf, "%u %u %u", &r, &g, &b) != 3)
		return -EINVAL;
	if (r > 255 || g > 255 || b > 255)
		return -EINVAL;

	mutex_lock(&priv->lock);
	priv->rgb[0] = r;
	priv->rgb[1] = g;
	priv->rgb[2] = b;
	ret = aw22xxx_update_channels(priv);
	mutex_unlock(&priv->lock);

	return ret ? ret : count;
}
static DEVICE_ATTR_RW(rgb);

static ssize_t imax_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);

	return sysfs_emit(buf, "%u\n", priv->imax);
}

static ssize_t imax_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);
	unsigned int v;
	int ret;

	if (kstrtouint(buf, 0, &v) || v > 3)
		return -EINVAL;

	mutex_lock(&priv->lock);
	priv->imax = v;
	ret = aw22xxx_write(priv, AW22XXX_REG_PAGE, 0x02);
	if (!ret)
		ret = aw22xxx_write(priv, AW22XXX_REG_MODE, v);
	mutex_unlock(&priv->lock);

	return ret ? ret : count;
}
static DEVICE_ATTR_RW(imax);

/*
 * 特效固件格式（对 15 个 blob 验证通过）：
 *   16 字节头部 + N 个 4 字节记录，记录形如 04 07 <reg> <val>
 * 整体按 (reg, val) 成对回放即可：头部会被解释成
 *   (0xff,0x00) (0x02,0x01) (0x0c,..) ...，然后是反复的 (0x04,0x07)(0x06,<sample>)。
 * 手册意义上 0x04 是"写指针/命令"，0x06 是数据口；回放顺序与厂商 .ko 的
 * task_work 一致（0x20 索引 + 0x21/0x22 数据是另一条路径）。
 */
static int aw22xxx_play_effect(struct aw22xxx *priv, unsigned int idx)
{
	const struct firmware *fw;
	const char *file = aw22xxx_effects[idx].file;
	int ret, i;

	if (!file)
		return 0;	/* "off" */

	ret = request_firmware(&fw, file, &priv->client->dev);
	if (ret) {
		dev_warn(&priv->client->dev, "固件 %s 不可用: %d\n", file, ret);
		return ret;
	}

	for (i = 0; i + 1 < fw->size; i += 2) {
		ret = aw22xxx_write(priv, fw->data[i], fw->data[i + 1]);
		if (ret)
			break;
	}
	release_firmware(fw);

	return ret;
}

static ssize_t effect_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);

	if (priv->effect >= AW22XXX_NUM_EFFECTS)
		return sysfs_emit(buf, "unknown\n");
	return sysfs_emit(buf, "%s\n", aw22xxx_effects[priv->effect].name);
}

static ssize_t effect_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);
	unsigned int idx, i;
	int ret;

	if (kstrtouint(buf, 0, &idx)) {
		char name[32];

		if (sscanf(buf, "%31s", name) != 1)
			return -EINVAL;
		for (i = 0; i < AW22XXX_NUM_EFFECTS; i++) {
			if (!strcmp(name, aw22xxx_effects[i].name)) {
				idx = i;
				break;
			}
		}
		if (i == AW22XXX_NUM_EFFECTS)
			return -EINVAL;
	}
	if (idx >= AW22XXX_NUM_EFFECTS)
		return -EINVAL;

	mutex_lock(&priv->lock);
	if (!priv->powered) {
		ret = aw22xxx_hw_init(priv);
		if (ret) {
			mutex_unlock(&priv->lock);
			return ret;
		}
	}
	priv->effect = idx;
	ret = aw22xxx_play_effect(priv, idx);
	mutex_unlock(&priv->lock);

	return ret ? ret : count;
}
static DEVICE_ATTR_RW(effect);

static ssize_t hwen_store(struct device *dev, struct device_attribute *attr,			  const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct aw22xxx *priv = container_of(cdev, struct aw22xxx, cdev);
	unsigned int v;
	int ret = 0;

	if (kstrtouint(buf, 0, &v))
		return -EINVAL;

	mutex_lock(&priv->lock);
	if (v && !priv->powered)
		ret = aw22xxx_hw_init(priv);
	else if (!v && priv->powered) {
		ret = aw22xxx_write(priv, AW22XXX_REG_ENABLE, 0x00);
		if (!ret)
			priv->powered = false;
	}
	mutex_unlock(&priv->lock);

	return ret ? ret : count;
}
static DEVICE_ATTR_WO(hwen);

static const struct attribute *aw22xxx_attrs[] = {
	&dev_attr_rgb.attr,
	&dev_attr_imax.attr,
	&dev_attr_hwen.attr,
	&dev_attr_effect.attr,
	NULL,
};
ATTRIBUTE_GROUPS(aw22xxx);

static int aw22xxx_probe(struct i2c_client *client)
{
	struct aw22xxx *priv;
	struct led_init_data init_data = {};
	int ret;

	priv = devm_kzalloc(&client->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->client = client;
	priv->imax = 1;
	priv->rgb[0] = 0xff;
	priv->rgb[1] = 0xff;
	priv->rgb[2] = 0xff;
	mutex_init(&priv->lock);

	priv->reset_gpio = devm_gpiod_get_optional(&client->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(priv->reset_gpio))
		return dev_err_probe(&client->dev, PTR_ERR(priv->reset_gpio),
				     "failed to get reset gpio\n");

	init_data.fwnode = dev_fwnode(&client->dev);
	init_data.devicename = "aw22xxx";
	init_data.default_label = "rgb:rear";

	priv->cdev.max_brightness = AW22XXX_MAX_BRIGHT;
	priv->cdev.brightness_set_blocking = aw22xxx_brightness_set;
	priv->cdev.groups = aw22xxx_groups;

	ret = devm_led_classdev_register_ext(&client->dev, &priv->cdev, &init_data);
	if (ret)
		return dev_err_probe(&client->dev, ret, "failed to register LED\n");

	mutex_lock(&priv->lock);
	ret = aw22xxx_hw_init(priv);
	if (!ret) {
		priv->cdev.brightness = 128;	/* 开机默认半亮，避免全黑 */
		ret = aw22xxx_update_channels(priv);
	}
	mutex_unlock(&priv->lock);
	if (ret)
		return dev_err_probe(&client->dev, ret, "chip init failed\n");

	i2c_set_clientdata(client, priv);
	dev_info(&client->dev, "AW22xxx rear ambient LED registered\n");
	return 0;
}

static const struct of_device_id aw22xxx_of_match[] = {
	{ .compatible = "awinic,aw22xxx-led" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aw22xxx_of_match);

static const struct i2c_device_id aw22xxx_id[] = {
	{ "aw22xxx_led", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw22xxx_id);

static struct i2c_driver aw22xxx_driver = {
	.driver = {
		.name = "leds-aw22xxx",
		.of_match_table = aw22xxx_of_match,
	},
	.probe = aw22xxx_probe,
	.id_table = aw22xxx_id,
};
module_i2c_driver(aw22xxx_driver);

MODULE_AUTHOR("TB522FU port");
MODULE_DESCRIPTION("Awinic AW22xxx LED controller (Lenovo Legion Y900 13 rear light)");
MODULE_LICENSE("GPL");


