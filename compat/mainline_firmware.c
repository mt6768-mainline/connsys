// SPDX-License-Identifier: GPL-2.0
/* Explicit MT6768 firmware selection; payload download remains in WMT. */
#include <linux/firmware.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#include "wmt_core.h"
#include "wmt_lib.h"
#include "mainline_firmware.h"

#define MT6768_FW_COUNT 4
#define MT6768_PATCH_CHECKSUM_SIZE 2

static char *patch_mcu = "soc1_0_patch_mcu_1a_1_hdr.bin";
module_param(patch_mcu, charp, 0444);
MODULE_PARM_DESC(patch_mcu, "MT6768 MCU patch firmware basename");
static char *ram_bt = "soc1_0_ram_bt_1a_1_hdr.bin";
module_param(ram_bt, charp, 0444);
MODULE_PARM_DESC(ram_bt, "MT6768 Bluetooth ROM firmware basename");
static char *ram_wifi = "soc1_0_ram_wifi_1a_1_hdr.bin";
module_param(ram_wifi, charp, 0444);
MODULE_PARM_DESC(ram_wifi, "MT6768 Wi-Fi ROM firmware basename");
static char *ram_mcu = "soc1_0_ram_mcu_1a_1_hdr.bin";
module_param(ram_mcu, charp, 0444);
MODULE_PARM_DESC(ram_mcu, "MT6768 MCU ROM firmware basename");

MODULE_FIRMWARE("soc1_0_patch_mcu_1a_1_hdr.bin");
MODULE_FIRMWARE("soc1_0_ram_bt_1a_1_hdr.bin");
MODULE_FIRMWARE("soc1_0_ram_wifi_1a_1_hdr.bin");
MODULE_FIRMWARE("soc1_0_ram_mcu_1a_1_hdr.bin");

struct mt6768_fw_metadata {
	u8 address[4];
	u8 build_time[16];
	u16 hw_version;
	u16 fw_version;
	size_t payload_size;
};

static DEFINE_MUTEX(firmware_lock);
static struct mt6768_fw_metadata active[MT6768_FW_COUNT];
/* This allocation is ours; wmt_dev.c's launcher allocation remains separate. */
static WMT_PATCH_INFO *native_patch;
static bool patch_valid;
static bool rom_valid;

static const char *mt6768_fw_name(unsigned int index)
{
	switch (index) {
	case 0:
		return patch_mcu;
	case 1:
		return ram_bt;
	case 2:
		return ram_wifi;
	case 3:
		return ram_mcu;
	default:
		return NULL;
	}
}

static unsigned int mt6768_fw_type(unsigned int index)
{
	static const unsigned int types[] = {
		WMTDRV_TYPE_WMT, WMTDRV_TYPE_BT,
		WMTDRV_TYPE_WIFI, WMTDRV_TYPE_WMT,
	};

	return types[index];
}

static int mt6768_fw_basename(const char *name)
{
	size_t length;

	if (!name)
		return -EINVAL;
	length = strnlen(name, sizeof(native_patch->patchName));
	if (!length || length == sizeof(native_patch->patchName) ||
	    strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, ".."))
		return -EINVAL;
	return 0;
}

static int mt6768_fw_parse(const struct firmware *fw, unsigned int index,
			   u32 version, struct mt6768_fw_metadata *metadata)
{
	const u8 *data = fw->data;
	size_t header_size = index ? sizeof(struct wmt_rom_patch) :
				     sizeof(WMT_PATCH) + MT6768_PATCH_CHECKSUM_SIZE;
	u32 offset;

	if (!data || fw->size <= header_size)
		return -EINVAL;
	/* The launcher compares only the low byte of the big-endian SW version. */
	if ((get_unaligned_be16(data + 22) ^ version) & 0xff)
		return -ENOEXEC;

	memset(metadata, 0, sizeof(*metadata));
	memcpy(metadata->build_time, data, sizeof(metadata->build_time));
	metadata->hw_version = get_unaligned_be16(data + 20);
	metadata->fw_version = get_unaligned_be16(data + 22);
	metadata->payload_size = fw->size - header_size;
	memcpy(metadata->address, data + 24, sizeof(metadata->address));
	/* Byte 24 carries metadata, not the low byte of the download address. */
	metadata->address[0] = 0;

	if (!index) {
		/* One explicitly named patch must advertise count=1 and sequence=1. */
		if ((data[24] >> 4) != 1 || (data[24] & 0xf) != 1 || data[27])
			return -EINVAL;
	} else {
		/* ROM types are big endian; MT6768 maps CONN's 0xf0xxxxxx to EMI. */
		if (get_unaligned_be32(data + 28) != mt6768_fw_type(index) ||
		    data[27] != 0xf0)
			return -EINVAL;
	}
	offset = metadata->address[1] << 8 | metadata->address[2] << 16;
	/* Match the vendor download's strict end < emi_size test, without wrap. */
	if (offset >= SZ_4M || metadata->payload_size >= SZ_4M - offset)
		return -EFBIG;
	return 0;
}

static int mt6768_fw_read(unsigned int index, u32 version,
			  struct mt6768_fw_metadata *metadata)
{
	const struct firmware *fw;
	const char *name = mt6768_fw_name(index);
	int ret;

	ret = mt6768_fw_basename(name);
	if (ret)
		return ret;
	ret = request_firmware(&fw, name, NULL);
	if (ret) {
		pr_err("mt6768: required firmware %s: %d\n", name, ret);
		return ret;
	}
	ret = mt6768_fw_parse(fw, index, version, metadata);
	release_firmware(fw);
	if (ret)
		pr_err("mt6768: invalid firmware %s for version %#x: %d\n",
		       name, version, ret);
	return ret;
}

static int mt6768_fw_install_patch(const struct mt6768_fw_metadata *metadata)
{
	if (!native_patch) {
		native_patch = kzalloc_obj(*native_patch);
		if (!native_patch)
			return -ENOMEM;
	}
	native_patch->dowloadSeq = 1;
	memcpy(native_patch->addRess, metadata->address, sizeof(native_patch->addRess));
	strscpy(native_patch->patchName, patch_mcu, sizeof(native_patch->patchName));
	wmt_lib_set_patch_info(native_patch);
	wmt_lib_set_patch_num(1);
	active[0] = *metadata;
	patch_valid = true;
	return 0;
}

/* Called for type BT, the first ROM lookup on every power-on, including retries. */
static int mt6768_fw_refresh(u32 version)
{
	struct mt6768_fw_metadata metadata[MT6768_FW_COUNT];
	struct wmt_rom_patch_info *rom[MT6768_FW_COUNT] = {};
	unsigned int index, type;
	int ret;

	patch_valid = false;
	rom_valid = false;
	wmt_lib_set_patch_num(0);
	for (index = 0; index < MT6768_FW_COUNT; index++) {
		ret = mt6768_fw_read(index, version, &metadata[index]);
		if (ret)
			goto free_rom;
		if (!index)
			continue;
		rom[index] = kzalloc_obj(*rom[index]);
		if (!rom[index]) {
			ret = -ENOMEM;
			goto free_rom;
		}
		rom[index]->type = mt6768_fw_type(index);
		memcpy(rom[index]->addRess, metadata[index].address, 4);
		strscpy(rom[index]->patchName, mt6768_fw_name(index),
			sizeof(rom[index]->patchName));
	}
	ret = mt6768_fw_install_patch(&metadata[0]);
	if (ret)
		goto free_rom;
	/* WMT owns these independent allocations and frees them at library exit. */
	for (type = 0; type < WMTDRV_TYPE_ANT; type++) {
		kfree(gDevWmt.pWmtRomPatchInfo[type]);
		gDevWmt.pWmtRomPatchInfo[type] = NULL;
	}
	for (index = 1; index < MT6768_FW_COUNT; index++) {
		type = mt6768_fw_type(index);
		gDevWmt.pWmtRomPatchInfo[type] = rom[index];
		rom[index] = NULL;
	}
	memcpy(active, metadata, sizeof(active));
	rom_valid = true;
	return 0;

free_rom:
	for (index = 1; index < MT6768_FW_COUNT; index++)
		kfree(rom[index]);
	return ret;
}

int mtk_mainline_firmware_search(void)
{
	struct mt6768_fw_metadata metadata;
	int ret;

	mutex_lock(&firmware_lock);
	patch_valid = false;
	wmt_lib_set_patch_num(0);
	ret = mt6768_fw_read(0, gDevWmt.fw_ver, &metadata);
	if (!ret)
		ret = mt6768_fw_install_patch(&metadata);
	mutex_unlock(&firmware_lock);
	return ret;
}

int mtk_mainline_firmware_get_patch_num(u32 *num)
{
	if (!num)
		return -EINVAL;
	mutex_lock(&firmware_lock);
	*num = patch_valid ? 1 : 0;
	mutex_unlock(&firmware_lock);
	return 0;
}

int mtk_mainline_firmware_get_patch_info(u32 seq, u8 *name, u8 *address)
{
	int ret = 0;

	if (!name || !address || seq != 1)
		return -EINVAL;
	mutex_lock(&firmware_lock);
	if (!patch_valid) {
		ret = -ENOENT;
	} else {
		memcpy(name, native_patch->patchName, sizeof(native_patch->patchName));
		memcpy(address, native_patch->addRess, sizeof(native_patch->addRess));
	}
	mutex_unlock(&firmware_lock);
	return ret;
}

int mtk_mainline_firmware_get_rom_info(u32 type, u32 ip_version,
				       u32 fw_version, u8 *name, u8 *address)
{
	struct wmt_rom_patch_info *info;
	int ret = 0;

	if (!name || !address || type > WMTDRV_TYPE_ANT)
		return -EINVAL;
	mutex_lock(&firmware_lock);
	gDevWmt.ip_ver = ip_version;
	gDevWmt.fw_ver = fw_version;
	/* MT6768 supplies BT, Wi-Fi and MCU; FM, GPS and ANT are optional. */
	if (type == WMTDRV_TYPE_FM || type == WMTDRV_TYPE_GPS ||
	    type == WMTDRV_TYPE_ANT) {
		name[0] = '\0';
		memset(address, 0, 4);
		ret = 1;
		goto unlock;
	}
	if (type == WMTDRV_TYPE_BT || !rom_valid ||
	    ((active[1].fw_version ^ fw_version) & 0xff)) {
		ret = mt6768_fw_refresh(fw_version);
		if (ret)
			goto unlock;
	}
	info = gDevWmt.pWmtRomPatchInfo[type];
	if (!info) {
		ret = -ENOENT;
		goto unlock;
	}
	memcpy(name, info->patchName, sizeof(info->patchName));
	memcpy(address, info->addRess, sizeof(info->addRess));
unlock:
	mutex_unlock(&firmware_lock);
	return ret;
}

int mtk_mainline_firmware_get(const char *name, const struct firmware **fw)
{
	struct mt6768_fw_metadata metadata;
	unsigned int index;
	int ret = -ENOENT;

	if (!fw)
		return -EINVAL;
	*fw = NULL;
	ret = mt6768_fw_basename(name);
	if (ret)
		return ret;
	mutex_lock(&firmware_lock);
	for (index = 0; index < MT6768_FW_COUNT; index++) {
		if (!strcmp(name, mt6768_fw_name(index)))
			break;
	}
	/* WMT configuration and calibration also use wmt_dev_patch_get(). */
	if (index == MT6768_FW_COUNT) {
		ret = request_firmware(fw, name, NULL);
		goto unlock;
	}
	if (index ? !rom_valid : !patch_valid) {
		ret = -ENOENT;
		goto unlock;
	}
	ret = request_firmware(fw, name, NULL);
	if (ret)
		goto unlock;
	/* Recheck the actual download buffer: the on-disk file may have changed. */
	ret = mt6768_fw_parse(*fw, index, gDevWmt.fw_ver, &metadata);
	if (!ret && (metadata.payload_size != active[index].payload_size ||
		     metadata.hw_version != active[index].hw_version ||
		     metadata.fw_version != active[index].fw_version ||
		     memcmp(metadata.address, active[index].address, 4) ||
		     memcmp(metadata.build_time, active[index].build_time, 16)))
		ret = -ESTALE;
	if (ret) {
		release_firmware(*fw);
		*fw = NULL;
	}
unlock:
	if (ret)
		pr_err("mt6768: firmware download request %s: %d\n", name, ret);
	mutex_unlock(&firmware_lock);
	return ret;
}

void mtk_mainline_firmware_log_versions(void)
{
	unsigned int index;

	mutex_lock(&firmware_lock);
	for (index = 0; index < MT6768_FW_COUNT; index++) {
		if (index ? !rom_valid : !patch_valid)
			continue;
		pr_info("mt6768: %s build %.16s HW %#x SW %#x\n",
			mt6768_fw_name(index), active[index].build_time,
			active[index].hw_version, active[index].fw_version);
	}
	wmt_lib_set_need_update_patch_version(0);
	mutex_unlock(&firmware_lock);
}

void mtk_mainline_firmware_deinit(void)
{
	mutex_lock(&firmware_lock);
	if (gDevWmt.pWmtPatchInfo == native_patch) {
		wmt_lib_set_patch_info(NULL);
		wmt_lib_set_patch_num(0);
	}
	kfree(native_patch);
	native_patch = NULL;
	patch_valid = false;
	rom_valid = false;
	memset(active, 0, sizeof(active));
	mutex_unlock(&firmware_lock);
}
