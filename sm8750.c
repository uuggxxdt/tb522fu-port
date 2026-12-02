// SPDX-License-Identifier: GPL-2.0-only
/*
 * sm8750.c - ASoC machine driver for Lenovo Legion Y900 13" (TB522FU)
 *
 * 链路：LPASS WSA macro -> WSA884x x2（SoundWire 功放）-> 扬声器
 *
 * 与最初版本的差异（依据 armada-os/linux master 的 soc.h / soc-core.c 审计）：
 *   - 删除不存在的 .dpcm_playback（编译错误）
 *   - CPU DAI 名用 "wsa_macro_rx1"（lpass-wsa-macro 注册的真实 DAI 名）
 *   - codec DAI 名用 "SPKR"（wsa884x 注册的真实 DAI 名）
 *   - codec/cpu 组件改用 DT phandle 定位，避免猜 SoundWire 设备名
 *     （sound-name-prefix 只设 name_prefix，不改变 component->name）
 *   - card->dev 在 snd_soc_of_parse_card_name() 之前赋值
 *   - compatible 改为 "qcom,tb522fu-sndcard"，避免与 sc8280xp.c 的
 *     "qcom,sm8750-sndcard" 抢绑
 *
 * DT 需要：
 *   sound {
 *       compatible = "qcom,tb522fu-sndcard";
 *       model = "Lenovo Legion Y900 13";
 *       qcom,wsa-macro = <&lpass_wsa_macro>;
 *       qcom,wsa-codec = <&wsa884x_1>, <&wsa884x_2>;
 *   };
 */

#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <sound/pcm.h>
#include <sound/soc.h>
#include <sound/soc-dai.h>
#include <sound/soc-dapm.h>

#define DRIVER_NAME "tb522fu-sndcard"

static struct snd_soc_dai_link_component wsa_cpus[] = {
	{ .dai_name = "wsa_macro_rx1" },
};

static struct snd_soc_dai_link_component wsa_codecs[] = {
	{ .dai_name = "SPKR" },
	{ .dai_name = "SPKR" },
};

static struct snd_soc_dai_link tb522fu_dai_links[] = {
	{
		.name = "WSA Speaker",
		.stream_name = "Speaker Playback",
		.id = 0,
		.trigger_stop = SND_SOC_TRIGGER_ORDER_LDC,
		.playback_only = 1,
		.no_pcm = 0,
		.cpus = wsa_cpus,
		.num_cpus = ARRAY_SIZE(wsa_cpus),
		.codecs = wsa_codecs,
		.num_codecs = ARRAY_SIZE(wsa_codecs),
	},
};

/*
 * DAPM 路由：把 LPASS WSA macro 的两个输出端点接到两颗功放的输入。
 *
 * 依据（armada-os/linux master 源码）：
 *   - lpass-wsa-macro.c 的输出 widget 是 "WSA_SPK1 OUT" / "WSA_SPK2 OUT"
 *   - wsa884x.c 只有两个 widget："IN" 和 "SPKR"，内部已连好 {"SPKR", NULL, "IN"}
 *   - 前缀来自 DT 的 sound-name-prefix（soc_set_name_prefix → component->name_prefix），
 *     所以 route 里必须写全 "wsa884x-1 IN"，不能只写 "IN"
 *
 * .control 留 NULL：只有当汇点是 MUX/MIXER 时才需要填控件名，否则会报
 * "Control not supported for path ..."。
 */
static const struct snd_soc_dapm_route tb522fu_routes[] = {
	{ "wsa884x-1 IN", NULL, "WSA_SPK1 OUT" },
	{ "wsa884x-2 IN", NULL, "WSA_SPK2 OUT" },
};

static struct snd_soc_card tb522fu_card = {
	.name = "tb522fu",
	.owner = THIS_MODULE,
	.dai_link = tb522fu_dai_links,
	.num_links = ARRAY_SIZE(tb522fu_dai_links),
	.dapm_routes = tb522fu_routes,
	.num_dapm_routes = ARRAY_SIZE(tb522fu_routes),
	/* 先保持 0：macro 内部还有一堆 widget，全路由校验过严会让 probe 失败 */
	.fully_routed = 0,
};

static int tb522fu_platform_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct snd_soc_card *card = &tb522fu_card;
	struct device_node *node;
	int ret;

	/* card->dev 必须先赋值，snd_soc_of_parse_card_name() 依赖它 */
	card->dev = dev;

	ret = snd_soc_of_parse_card_name(card, "model");
	if (ret) {
		dev_err(dev, "无法解析 model 属性: %d\n", ret);
		return ret;
	}

	/* CPU 侧：LPASS WSA macro */
	node = of_parse_phandle(np, "qcom,wsa-macro", 0);
	if (!node) {
		dev_err(dev, "缺少 qcom,wsa-macro 属性\n");
		return -EINVAL;
	}
	wsa_cpus[0].of_node = node;

	/* Codec 侧：两颗 WSA884x */
	node = of_parse_phandle(np, "qcom,wsa-codec", 0);
	if (!node) {
		dev_err(dev, "缺少 qcom,wsa-codec 属性\n");
		return -EINVAL;
	}
	wsa_codecs[0].of_node = node;

	node = of_parse_phandle(np, "qcom,wsa-codec", 1);
	if (!node) {
		dev_err(dev, "qcom,wsa-codec 需要两个 phandle\n");
		return -EINVAL;
	}
	wsa_codecs[1].of_node = node;

	platform_set_drvdata(pdev, card);

	ret = devm_snd_soc_register_card(dev, card);
	if (ret)
		return dev_err_probe(dev, ret, "注册声卡失败\n");

	return 0;
}

static const struct of_device_id tb522fu_of_match[] = {
	{ .compatible = "qcom,tb522fu-sndcard" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, tb522fu_of_match);

static struct platform_driver tb522fu_driver = {
	.driver = {
		.name = DRIVER_NAME,
		.of_match_table = tb522fu_of_match,
		.pm = &snd_soc_pm_ops,
	},
	.probe = tb522fu_platform_probe,
};
module_platform_driver(tb522fu_driver);

MODULE_AUTHOR("TB522FU port");
MODULE_DESCRIPTION("ASoC machine driver for Lenovo Legion Y900 13 (SM8750)");
MODULE_LICENSE("GPL");
