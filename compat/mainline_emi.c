// SPDX-License-Identifier: GPL-2.0
/* MT6768 SiP ABI: see MediaTek emi_legacy_v1/emimpu.c and mpu_v1.c. */
#include <linux/arm-smccc.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/sizes.h>
#include "mainline_emi.h"

#define MT6768_SIP_EMIMPU ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL, \
		ARM_SMCCC_SMC_64, ARM_SMCCC_OWNER_SIP, 0x50b)
#define MT6768_SIP_EMIMPU_READ ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL, \
		ARM_SMCCC_SMC_64, ARM_SMCCC_OWNER_SIP, 0x261)
#define MT6768_SIP_EMIMPU_SET ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL, \
		ARM_SMCCC_SMC_64, ARM_SMCCC_OWNER_SIP, 0x262)
#define MPU_SET 0
#define MPU_READ 2
#define MPU_READ_START 0
#define MPU_READ_END 1
#define MPU_READ_APC 2
#define MPU_DRAM_BASE 0x40000000ULL

static u32 mpu_read(bool legacy, unsigned int region, unsigned int type,
		    unsigned int group)
{
	struct arm_smccc_res res;
	u32 offset;

	if (legacy) {
		offset = 0x100 + region * 4;
		if (type == MPU_READ_END)
			offset += 0x100;
		else if (type == MPU_READ_APC)
			offset += 0x200 + group * 0x100;
		arm_smccc_smc(MT6768_SIP_EMIMPU_READ, offset, 0, 0, 0,
			      0, 0, 0, &res);
	} else {
		arm_smccc_smc(MT6768_SIP_EMIMPU, MPU_READ, type, region, group,
			      0, 0, 0, &res);
	}
	return (u32)res.a0;
}

static bool mpu_matches(bool legacy, struct reserved_mem *rmem, unsigned int region,
			u32 apc0, u32 apc1)
{
	return mpu_read(legacy, region, MPU_READ_START, 0) ==
			(rmem->base - MPU_DRAM_BASE) >> 16 &&
	       mpu_read(legacy, region, MPU_READ_END, 0) ==
			(rmem->base + rmem->size - 1 - MPU_DRAM_BASE) >> 16 &&
	       (mpu_read(legacy, region, MPU_READ_APC, 0) & 0xffffff) == apc0 &&
	       (mpu_read(legacy, region, MPU_READ_APC, 1) & 0xffffff) == apc1;
}

static int mpu_configure(struct device *dev, struct reserved_mem *rmem,
			 unsigned int region, bool lock, bool legacy)
{
	struct arm_smccc_res res;
	u32 apc[2] = {};
	u32 start, end;
	int domain, group;

	if (rmem->base < MPU_DRAM_BASE || !IS_ALIGNED(rmem->base, SZ_16M) ||
	    !rmem->size || !IS_ALIGNED(rmem->size, SZ_64K) ||
	    rmem->base + rmem->size > BIT_ULL(32))
		return dev_err_probe(dev, -EINVAL, "invalid EMI MPU region %u\n", region);

	/* AP (domain 0) and CONN (domain 2) share memory; all others are denied. */
	for (domain = 0; domain < 16; domain++) {
		if (domain != 0 && domain != 2)
			apc[domain / 8] |= 5 << (3 * (domain % 8));
	}
	/* A previous module load may already have locked the same reservation. */
	if (mpu_matches(legacy, rmem, region, apc[0], apc[1]))
		return 0;

	start = (u32)(rmem->base >> 16) | region << 24;
	for (group = 1; group >= 0; group--) {
		u32 permission = apc[group];

		end = (u32)((rmem->base + rmem->size - 1) >> 16) | group << 24;
		if (!group && lock)
			permission |= BIT(31);
		if (legacy)
			arm_smccc_smc(MT6768_SIP_EMIMPU_SET, start, end, permission,
				      0, 0, 0, 0, &res);
		else
			arm_smccc_smc(MT6768_SIP_EMIMPU, MPU_SET, start, end, permission,
				      0, 0, 0, &res);
		if (res.a0)
			return dev_err_probe(dev, -EACCES,
				"EMI MPU region %u rejected by firmware: %#lx\n",
				region, res.a0);
	}
	if (!mpu_matches(legacy, rmem, region, apc[0], apc[1]))
		return dev_err_probe(dev, -EIO, "EMI MPU region %u readback failed\n", region);
	return 0;
}

int mtk_mainline_emi_setup(struct platform_device *pdev)
{
	struct device_node *wifi, *np;
	struct reserved_mem *wmt_mem, *wifi_mem;
	bool legacy;
	int ret;

	np = of_parse_phandle(pdev->dev.of_node, "memory-region", 0);
	wmt_mem = np ? of_reserved_mem_lookup(np) : NULL;
	of_node_put(np);
	wifi = of_find_compatible_node(NULL, NULL, "mediatek,wifi");
	if (!wifi)
		return -ENODEV;
	np = of_parse_phandle(wifi, "memory-region", 0);
	wifi_mem = np ? of_reserved_mem_lookup(np) : NULL;
	of_node_put(np);
	of_node_put(wifi);
	if (!wmt_mem || !wifi_mem)
		return -EINVAL;
	/* Stock Merlin uses the older individual READ/SET services. */
	legacy = mpu_read(false, 26, MPU_READ_START, 0) == U32_MAX;
	if (legacy && mpu_read(true, 26, MPU_READ_START, 0) == U32_MAX)
		return dev_err_probe(&pdev->dev, -EOPNOTSUPP,
				     "firmware does not provide EMI MPU services\n");
	ret = mpu_configure(&pdev->dev, wmt_mem, 26, false, legacy);
	if (ret)
		return ret;
	return mpu_configure(&pdev->dev, wifi_mem, 29, true, legacy);
}
