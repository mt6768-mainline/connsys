# SPDX-License-Identifier: GPL-2.0
KDIR ?= $(abspath ../linux)
ARCH ?= arm64
LLVM ?= 1
CROSS_COMPILE ?= aarch64-linux-gnu-
DTC ?= dtc
FDTOVERLAY ?= fdtoverlay
DT_CPP ?= $(if $(filter 1,$(LLVM)),clang,$(CROSS_COMPILE)gcc) -E -nostdinc -I$(KDIR)/include -undef -D__DTS__ -x assembler-with-cpp
DTB ?= mediatek/mt6768-realme-monet.dtb
OVERLAY_DTSO := mt6768-wifi-vendor.dtso
OVERLAY_DTBO := mt6768-wifi-vendor.dtbo
OVERLAY_OUT ?= $(notdir $(DTB:.dtb=-wifi.dtb))

.PHONY: all modules modules_install dtbo dtb clean
all: modules

modules modules_install:
	$(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=$(ARCH) LLVM=$(LLVM) $@

$(OVERLAY_DTBO): $(OVERLAY_DTSO)
	$(DT_CPP) $< | $(DTC) -I dts -O dtb -@ -Wno-interrupts_property -o $@ -

dtbo: $(OVERLAY_DTBO)

dtb: $(OVERLAY_DTBO)
	$(MAKE) -C $(KDIR) ARCH=$(ARCH) LLVM=$(LLVM) DTC_FLAGS=-@ $(DTB)
	$(FDTOVERLAY) -i $(KDIR)/arch/$(ARCH)/boot/dts/$(DTB) -o $(OVERLAY_OUT) $(OVERLAY_DTBO)

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=$(ARCH) LLVM=$(LLVM) clean
	$(RM) -r bin $(OVERLAY_DTBO) *-wifi.dtb
