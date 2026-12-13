/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MT6768_MAINLINE_BOOT_H
#define MT6768_MAINLINE_BOOT_H

#include <linux/types.h>

bool mtk_mainline_auto_init(void);
bool mtk_mainline_boot_ready(void);
int mtk_mainline_boot_start(void);
void mtk_mainline_boot_stop(void);
int wmt_mainline_set_hif(unsigned long config);

#endif
