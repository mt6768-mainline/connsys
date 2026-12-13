// SPDX-License-Identifier: GPL-2.0
/* Replace the MT6768 loader's chip setup and the launcher's BTIF setup. */
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include "wmt_detect.h"
#include "wmt_dev.h"
#include "wmt_plat.h"
#include "mtk_wcn_consys_hw.h"
#include "mainline_boot.h"

static bool auto_init = true;
module_param(auto_init, bool, 0444);
MODULE_PARM_DESC(auto_init, "Initialize MT6768 WMT and BTIF without userspace tools");
MODULE_FIRMWARE("WMT_SOC.cfg");

static DEFINE_MUTEX(boot_lock);
static bool boot_ready;

bool mtk_mainline_auto_init(void)
{
	return auto_init;
}

bool mtk_mainline_boot_ready(void)
{
	return READ_ONCE(boot_ready);
}

int mtk_mainline_boot_start(void)
{
	struct device_node *node;
	int ret, chip_id;

	if (!auto_init)
		return 0;
	mutex_lock(&boot_lock);
	if (boot_ready) {
		ret = 0;
		goto out;
	}
	node = of_find_compatible_node(NULL, NULL, "mediatek,mt6768-consys");
	if (!node) {
		ret = -ENODEV;
		goto out;
	}
	of_node_put(node);
	ret = wmt_plat_consys_hw_init();
	if (ret)
		goto out;
	chip_id = wmt_plat_get_soc_chipid();
	if (chip_id != 0x6768) {
		pr_err("mt6768: unsupported automatic WMT chip %#x\n", chip_id);
		ret = -ENODEV;
		goto deinit_hw;
	}
	mtk_wcn_wmt_set_chipid(chip_id);
	wmt_detect_set_chip_type(chip_id);
	ret = sdio_detect_exit();
	if (ret)
		goto deinit_hw;
	ret = mtk_wcn_common_drv_init();
	if (ret)
		goto deinit_hw;
	/* Same packed HIF configuration as launcher BTIF=3, FM common=2. */
	ret = wmt_mainline_set_hif(STP_BTIF_FULL | (2 << 4));
	if (ret)
		goto deinit_common;
	WRITE_ONCE(boot_ready, true);
	pr_info("mt6768: WMT ready with in-kernel firmware loading and BTIF\n");
	goto out;

deinit_common:
	mtk_wcn_common_drv_exit();
deinit_hw:
	mtk_wcn_consys_hw_deinit();
out:
	mutex_unlock(&boot_lock);
	return ret;
}

void mtk_mainline_boot_stop(void)
{
	mutex_lock(&boot_lock);
	if (boot_ready) {
		mtk_wcn_common_drv_exit();
		mtk_wcn_consys_hw_deinit();
		WRITE_ONCE(boot_ready, false);
	}
	mutex_unlock(&boot_lock);
}
