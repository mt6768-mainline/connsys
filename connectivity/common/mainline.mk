# SPDX-License-Identifier: GPL-2.0
# Include after the vendor Kbuild, which initializes ccflags-y itself.
ccflags-y += -I$(src)/../../compat
ccflags-y += -I$(src)/../../btif/inc
ccflags-y += -include $(src)/../../compat/mainline.h
ccflags-y += -DCONFIG_MTK_COMBO=1 -DCONFIG_MTK_BTIF=1
ccflags-y += -DCONFIG_MTK_COMBO_CHIP_CONSYS_6768=1
ccflags-y += -DCONFIG_MTK_COMBO_GPS=1
ccflags-y += -DCONFIG_MTK_WCN_MAINLINE=1
ccflags-y += -Wno-unused-function -Wno-unused-variable
ccflags-y += -Wno-missing-prototypes -Wno-macro-redefined

wmt_drv-y += ../../compat/wmt_build_in_adapter.o
wmt_drv-y += ../../compat/connectivity_adapter.o
wmt_drv-y += ../../compat/mainline_emi.o
wmt_drv-y += ../../compat/mainline_clkbuf.o
wmt_drv-y += ../../compat/mainline_boot.o
wmt_drv-y += ../../compat/mainline_firmware.o
