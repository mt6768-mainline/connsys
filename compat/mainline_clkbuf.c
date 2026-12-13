// SPDX-License-Identifier: GPL-2.0
/* MT6358 EXTBUF2: vendor CLK_BUF_CONN FORCE_ON, restored on power-off. */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mutex.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include "mainline_clkbuf.h"

#define MT6358_DCXO_CW00 0x788
#define MT6358_WCN_MODE GENMASK(4, 3)
#define MT6358_WCN_EN BIT(5)
#define MT6358_WCN_MASK (MT6358_WCN_MODE | MT6358_WCN_EN)
#define MT6768_DCXO_ENABLE 0x190
#define MT6768_DCXO_CONN BIT(1)

static DEFINE_MUTEX(clkbuf_lock);
static struct regmap *clkbuf_pmic;
static void __iomem *clkbuf_auto;
static u32 saved_wcn, saved_auto;
static bool clkbuf_owned;
static bool clkbuf_enabled;

static int clkbuf_restore(void)
{
	int ret;
	u32 value;

	ret = regmap_update_bits(clkbuf_pmic, MT6358_DCXO_CW00,
				 MT6358_WCN_MASK, saved_wcn);
	if (ret)
		return ret;
	/* Restore automatic CONN ownership after restoring the PMIC fields. */
	value = readl(clkbuf_auto);
	writel((value & ~MT6768_DCXO_CONN) | saved_auto, clkbuf_auto);
	clkbuf_owned = false;
	clkbuf_enabled = false;
	return 0;
}

int mtk_mainline_clkbuf_ctrl(bool enable)
{
	u32 value;
	int ret = 0;

	mutex_lock(&clkbuf_lock);
	if (!clkbuf_pmic || !clkbuf_auto) {
		ret = -ENODEV;
		goto out;
	}
	if (!enable) {
		if (clkbuf_owned)
			ret = clkbuf_restore();
		goto out;
	}
	if (clkbuf_owned) {
		if (clkbuf_enabled)
			goto out;
		/* A failed enable may retain ownership until its rollback succeeds. */
		ret = clkbuf_restore();
		if (ret)
			goto out;
	}
	ret = regmap_read(clkbuf_pmic, MT6358_DCXO_CW00, &value);
	if (ret)
		goto out;
	saved_wcn = value & MT6358_WCN_MASK;
	value = readl(clkbuf_auto);
	saved_auto = value & MT6768_DCXO_CONN;
	clkbuf_owned = true;
	writel(value & ~MT6768_DCXO_CONN, clkbuf_auto);
	/* Stop automatic commands before switching EXTBUF2 to manual-on. */
	readl(clkbuf_auto);
	ret = regmap_update_bits(clkbuf_pmic, MT6358_DCXO_CW00,
				 MT6358_WCN_MODE, 0);
	if (!ret)
		ret = regmap_update_bits(clkbuf_pmic, MT6358_DCXO_CW00,
					 MT6358_WCN_EN, MT6358_WCN_EN);
	if (!ret) {
		usleep_range(400, 500);
		ret = regmap_read(clkbuf_pmic, MT6358_DCXO_CW00, &value);
		if (!ret && (value & MT6358_WCN_MASK) != MT6358_WCN_EN)
			ret = -EIO;
	}
	if (ret) {
		if (clkbuf_restore())
			pr_err("mt6768: failed to restore WCN clock buffer after error\n");
	} else {
		clkbuf_enabled = true;
		pr_info("mt6768: WCN reference clock enabled (EXTBUF2 manual mode)\n");
	}
out:
	mutex_unlock(&clkbuf_lock);
	return ret;
}

static void clkbuf_release(void *data)
{
	int ret = mtk_mainline_clkbuf_ctrl(false);

	if (ret)
		pr_err("mt6768: WCN clock-buffer cleanup failed: %d\n", ret);
	mutex_lock(&clkbuf_lock);
	clkbuf_auto = NULL;
	clkbuf_pmic = NULL;
	mutex_unlock(&clkbuf_lock);
}

int mtk_mainline_clkbuf_init(struct platform_device *pdev, struct regmap *pmic)
{
	struct device_node *node;
	struct resource resource;
	void __iomem *control;
	int ret;

	node = of_find_compatible_node(NULL, NULL, "mediatek,mt6768-pwrap");
	if (!node)
		return -ENODEV;
	ret = of_address_to_resource(node, 0, &resource);
	of_node_put(node);
	if (ret)
		return ret;
	if (resource_size(&resource) < MT6768_DCXO_ENABLE + sizeof(u32))
		return -EINVAL;
	/* This register is shared with PWRAP; only the CONN-enable bit is owned. */
	control = devm_ioremap(&pdev->dev, resource.start + MT6768_DCXO_ENABLE,
			       sizeof(u32));
	if (!control)
		return -ENOMEM;
	mutex_lock(&clkbuf_lock);
	clkbuf_pmic = pmic;
	clkbuf_auto = control;
	clkbuf_owned = false;
	clkbuf_enabled = false;
	mutex_unlock(&clkbuf_lock);
	return devm_add_action_or_reset(&pdev->dev, clkbuf_release, NULL);
}
