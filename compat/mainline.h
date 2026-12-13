/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MT6768_MAINLINE_H
#define MT6768_MAINLINE_H

#include <linux/version.h>
#include <linux/string.h>
#include <linux/timer.h>
#include <linux/platform_device.h>
#include <linux/io.h>

static inline void __iomem *mtk_devm_iomap(struct platform_device *pdev, int index)
{
	struct resource *res = platform_get_resource(pdev, IORESOURCE_MEM, index);

	if (!res)
		return NULL;
	/* Several vendor windows share registers with mainline syscon drivers. */
	return devm_ioremap(&pdev->dev, res->start, resource_size(res));
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 15, 0)
#define del_timer timer_delete
#define del_timer_sync timer_delete_sync
#define from_timer(var, callback_timer, timer_fieldname) \
	container_of(callback_timer, typeof(*var), timer_fieldname)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 17, 0) && \
	defined(CONFIG_GPIOLIB) && !defined(CONFIG_GPIOLIB_LEGACY)
#include <linux/gpio/consumer.h>

static inline bool gpio_is_valid(int number)
{
	return number >= 0;
}

static inline int gpio_direction_input(unsigned int gpio)
{
	return gpiod_direction_input(gpio_to_desc(gpio));
}

static inline int gpio_direction_output(unsigned int gpio, int value)
{
	return gpiod_direction_output_raw(gpio_to_desc(gpio), value);
}

static inline int gpio_get_value_cansleep(unsigned int gpio)
{
	return gpiod_get_raw_value_cansleep(gpio_to_desc(gpio));
}

static inline int gpio_get_value(unsigned int gpio)
{
	return gpiod_get_raw_value(gpio_to_desc(gpio));
}

static inline void gpio_set_value(unsigned int gpio, int value)
{
	gpiod_set_raw_value(gpio_to_desc(gpio), value);
}

static inline int gpio_to_irq(unsigned int gpio)
{
	return gpiod_to_irq(gpio_to_desc(gpio));
}
#endif

/* strlcpy reports the source length, including when the copy is truncated. */
static inline size_t mtk_strlcpy(char *dst, const char *src, size_t size)
{
	size_t len = strlen(src);

	if (size) {
		size_t copied = min(len, size - 1);

		memcpy(dst, src, copied);
		dst[copied] = '\0';
	}
	return len;
}
#define strlcpy mtk_strlcpy

static inline char *mtk_strncpy(char *dst, const char *src, size_t size)
{
	size_t copied = strnlen(src, size);

	memcpy(dst, src, copied);
	memset(dst + copied, 0, size - copied);
	return dst;
}
#define strncpy mtk_strncpy

#endif
