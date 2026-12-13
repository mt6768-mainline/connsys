/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MT6768_MAINLINE_FIRMWARE_H
#define MT6768_MAINLINE_FIRMWARE_H

#include <linux/types.h>

struct firmware;

int mtk_mainline_firmware_search(void);
int mtk_mainline_firmware_get_patch_num(u32 *num);
int mtk_mainline_firmware_get_patch_info(u32 seq, u8 *name, u8 *address);
int mtk_mainline_firmware_get_rom_info(u32 type, u32 ip_version,
				       u32 fw_version, u8 *name, u8 *address);
/* Caller owns a fresh firmware reference. Other basenames use the normal loader. */
int mtk_mainline_firmware_get(const char *name, const struct firmware **fw);
void mtk_mainline_firmware_log_versions(void);
/* Call after stopping firmware users, before wmt_lib_deinit() clears gDevWmt. */
void mtk_mainline_firmware_deinit(void);

#endif
