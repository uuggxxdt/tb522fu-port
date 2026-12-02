// SPDX-License-Identifier: GPL-2.0-only
/*
 * ktz8869-backlight.c - Kinetic KTZ8869 backlight for Lenovo Legion Y900 13" (TB522FU)
 *
 * 依据：
 *   1) 设备实际加载的是 leds_ktz8869（LED class，`ktz,ktz8869a` @ i2c 0x11），
 *      但 drm_panel_of_backlight() 需要的是 backlight class 设备，所以这里
 *      改写为 backlight 驱动。
 *   2) 寄存器布局沿用同族 mainline 驱动 ktz8866.c（drivers/video/backlight/），
 *      厂商 .ko 的寄存器命名与之逐项对应：
 *        KTZ8869A_DISP_BB_LSB/MSB   <-> BL_BRT_LSB / BL_BRT_MSB
 *        KTZ8869A_DISP_BL_ENABLE    <-> BL_EN
 *        KTZ8869A_DISP_BC1/BC2      <-> BL_CFG1 / BL_CFG2
 *        KTZ8869A_DISP_BIAS_CONF1/2/3 <-> LCD_BIAS_CFG1/2/3
 *        KTZ8869A_DISP_BIAS_BOOST   <-> LCD_BOOST_CFG
 *        KTZ8869A_DISP_DIMMING      <-> BL_DIMMING
 *        KTZ8869A_DISP_FLAGS        <-> FLAG
 *        KTZ8869A_DISP_FULL_CURRENT <-> 电流档
 *      注意：地址是"同族推定"，首次上机请用 i2cdump 核对 DEVICE_ID(0x01)
 *      与亮度寄存器行为；若读数异常，优先怀疑地址偏移。
 */

#include <linux/backlight.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/log2.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>

#define DEFAULT_BRIGHTNESS	1500
#define MAX_BRIGHTNESS		2047
#define REG_MAX			0x15

#define DEVICE_ID	0x01
#define BL_CFG1		0x02
#define BL_CFG2		0x03
#define BL_BRT_LSB	0x04
#define BL_BRT_MSB	0x05
#define BL_EN		0x08
#define LCD_BIAS_CFG1	0x09
#define LCD_BIAS_CFG2	0x0A
#define LCD_BIAS_CFG3	0x0B
#define LCD_BOOST_CFG	0x0C
#define FLAG		0x0F
#define BL_DIMMING	0x14

#define BL_EN_BIT	BIT(6)
#define LCD_BIAS_EN	0x9F
#define PWM_HYST	0x5

struct ktz8869 {
	struct i2c_client *client;
	struct regmap *regmap;
	struct gpio_desc *enable_gpio;
	bool led_on;
};

static const struct regmap_config ktz8869_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = REG_MAX,
};

static int ktz8869_update_status(struct backlight_device *bl)
{
	struct ktz8869 *ktz = bl_get_data(bl);
	unsigned int brightness = backlight_get_brightness(bl);
	int ret;

	if (!ktz->led_on && brightness > 0) {
		ret = regmap_update_bits(ktz->regmap, BL_EN, BL_EN_BIT, BL_EN_BIT);
		if (ret)
			return ret;
		ktz->led_on = true;
	} else if (brightness == 0) {
		ret = regmap_update_bits(ktz->regmap, BL_EN, BL_EN_BIT, 0);
		if (ret)
			return ret;
		ktz->led_on = false;
	}

	ret = regmap_write(ktz->regmap, BL_BRT_LSB, brightness & 0x7);
	if (ret)
		return ret;

	return regmap_write(ktz->regmap, BL_BRT_MSB, (brightness >> 3) & 0xFF);
}

static const struct backlight_ops ktz8869_backlight_ops = {
	.options = BL_CORE_SUSPENDRESUME,
	.update_status = ktz8869_update_status,
};

static void ktz8869_init(struct ktz8869 *ktz)
{
	struct device *dev = &ktz->client->dev;
	unsigned int val = 0;

	if (!of_property_read_u32(dev->of_node, "kinetic,current-num-sinks", &val))
		regmap_write(ktz->regmap, BL_EN, BIT(val) - 1);
	else
		regmap_write(ktz->regmap, BL_EN, BIT(6) - 1);

	if (!of_property_read_u32(dev->of_node, "kinetic,current-ramp-delay-ms", &val)) {
		if (val <= 128)
			regmap_write(ktz->regmap, BL_CFG2, BIT(7) | (ilog2(val) << 3) | PWM_HYST);
		else
			regmap_write(ktz->regmap, BL_CFG2, BIT(7) | ((5 + val / 64) << 3) | PWM_HYST);
	}

	if (!of_property_read_u32(dev->of_node, "kinetic,led-enable-ramp-delay-ms", &val)) {
		if (val == 0) {
			regmap_write(ktz->regmap, BL_DIMMING, 0);
		} else {
			unsigned int off = ilog2(val) + 1;

			regmap_write(ktz->regmap, BL_DIMMING, (off << 4) | off);
		}
	}

	if (of_property_read_bool(dev->of_node, "kinetic,enable-lcd-bias"))
		regmap_write(ktz->regmap, LCD_BIAS_CFG1, LCD_BIAS_EN);
}

static int ktz8869_probe(struct i2c_client *client)
{
	struct backlight_device *bl;
	struct backlight_properties props;
	struct ktz8869 *ktz;
	unsigned int id = 0;
	u32 def_brt;
	int ret;

	ktz = devm_kzalloc(&client->dev, sizeof(*ktz), GFP_KERNEL);
	if (!ktz)
		return -ENOMEM;
	ktz->client = client;

	ktz->regmap = devm_regmap_init_i2c(client, &ktz8869_regmap_config);
	if (IS_ERR(ktz->regmap))
		return dev_err_probe(&client->dev, PTR_ERR(ktz->regmap), "regmap init failed\n");

	ktz->enable_gpio = devm_gpiod_get_optional(&client->dev, "enable", GPIOD_OUT_HIGH);
	if (IS_ERR(ktz->enable_gpio))
		return dev_err_probe(&client->dev, PTR_ERR(ktz->enable_gpio), "enable gpio\n");

	if (!regmap_read(ktz->regmap, DEVICE_ID, &id))
		dev_info(&client->dev, "KTZ8869 id=0x%02x\n", id);

	memset(&props, 0, sizeof(props));
	props.type = BACKLIGHT_RAW;
	props.max_brightness = MAX_BRIGHTNESS;
	props.brightness = DEFAULT_BRIGHTNESS;
	props.scale = BACKLIGHT_SCALE_LINEAR;

	/* DT 可覆盖默认亮度 */
	if (!of_property_read_u32(client->dev.of_node, "default-brightness-level",
				  &def_brt))
		props.brightness = min_t(u32, def_brt, MAX_BRIGHTNESS);

	bl = devm_backlight_device_register(&client->dev, "ktz8869-backlight",
					    &client->dev, ktz,
					    &ktz8869_backlight_ops, &props);
	if (IS_ERR(bl))
		return dev_err_probe(&client->dev, PTR_ERR(bl), "backlight register failed\n");

	ktz8869_init(ktz);
	i2c_set_clientdata(client, bl);
	backlight_update_status(bl);

	dev_info(&client->dev, "KTZ8869 backlight ready (max %d)\n", MAX_BRIGHTNESS);
	return 0;
}

static void ktz8869_remove(struct i2c_client *client)
{
	struct backlight_device *bl = i2c_get_clientdata(client);

	bl->props.brightness = 0;
	backlight_update_status(bl);
}

static const struct i2c_device_id ktz8869_ids[] = {
	{ .name = "ktz8869" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ktz8869_ids);

static const struct of_device_id ktz8869_match[] = {
	{ .compatible = "ktz,ktz8869a" },
	{ .compatible = "ktz,ktz8869b" },
	{ .compatible = "kinetic,ktz8869" },
	{ }
};
MODULE_DEVICE_TABLE(of, ktz8869_match);

static struct i2c_driver ktz8869_driver = {
	.driver = {
		.name = "ktz8869-backlight",
		.of_match_table = ktz8869_match,
	},
	.probe = ktz8869_probe,
	.remove = ktz8869_remove,
	.id_table = ktz8869_ids,
};
module_i2c_driver(ktz8869_driver);

MODULE_DESCRIPTION("Kinetic KTZ8869 backlight (Lenovo Legion Y900 13)");
MODULE_LICENSE("GPL");
