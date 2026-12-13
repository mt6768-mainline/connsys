/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MT6768_MAINLINE_CLKBUF_H
#define MT6768_MAINLINE_CLKBUF_H

#include <linux/types.h>

struct platform_device;
struct regmap;
int mtk_mainline_clkbuf_init(struct platform_device *pdev, struct regmap *pmic);
int mtk_mainline_clkbuf_ctrl(bool enable);

#endif
