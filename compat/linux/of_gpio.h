/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MT6768_OF_GPIO_H
#define MT6768_OF_GPIO_H

#include <linux/gpio.h>
#include <linux/gpio/driver.h>
#include <linux/of.h>

/* Preserve the vendor's numeric GPIO interface for its legacy DT properties. */
static inline int of_get_named_gpio(const struct device_node *np,
				    const char *property, int index)
{
	struct of_phandle_args spec;
	struct gpio_device *gdev;
	struct gpio_chip *chip;
	struct gpio_desc *desc;
	u32 flags;
	int ret;

	ret = of_parse_phandle_with_args(np, property, "#gpio-cells", index, &spec);
	if (ret)
		return ret;
	gdev = gpio_device_find_by_fwnode(of_fwnode_handle(spec.np));
	if (!gdev) {
		of_node_put(spec.np);
		return -EPROBE_DEFER;
	}
	chip = gpio_device_get_chip(gdev);
	ret = chip && chip->of_xlate ? chip->of_xlate(chip, &spec, &flags) : -ENODEV;
	if (ret >= 0) {
		desc = gpio_device_get_desc(gdev, ret);
		ret = IS_ERR(desc) ? PTR_ERR(desc) : desc_to_gpio(desc);
	}
	gpio_device_put(gdev);
	of_node_put(spec.np);
	return ret;
}
#endif
