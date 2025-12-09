# SPDX-License-Identifier: GPL-2.0-only
#
# Makefile for Sony IMX296 sensor driver
#
# Build as out-of-tree module for NVIDIA Jetson Orin Nano Super
#

obj-m := imx296.o

KERNEL_SRC ?= /lib/modules/$(shell uname -r)/build
NVIDIA_OOT ?= /usr/src/nvidia/nvidia-oot
PWD := $(shell pwd)

ccflags-y += -I$(NVIDIA_OOT)/include
ccflags-y += -I$(NVIDIA_OOT)/include/media
ccflags-y += -I$(NVIDIA_OOT)/include/uapi
ccflags-y += -DCONFIG_VIDEO_IMX296=m

all: modules dtbo

modules:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) \
		KBUILD_EXTRA_SYMBOLS=$(NVIDIA_OOT)/Module.symvers \
		modules

dtbo: tegra234-p3767-camera-imx296.dtbo

tegra234-p3767-camera-imx296.dtbo: tegra234-p3767-camera-imx296.dts
	dtc -@ -I dts -O dtb -o $@ $<

install: modules dtbo
	@echo "Installing IMX296 driver..."
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) modules_install
	@echo "Installing device tree overlay..."
	sudo cp tegra234-p3767-camera-imx296.dtbo /boot/
	@echo ""
	@echo "Installation complete!"
	@echo ""
	@echo "To enable the overlay, add to /boot/extlinux/extlinux.conf:"
	@echo "    OVERLAYS /boot/tegra234-p3767-camera-imx296.dtbo"
	@echo ""
	@echo "Then reboot your system."

load: modules
	sudo insmod imx296.ko

unload:
	sudo rmmod imx296 || true

reload: unload load

clean:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) clean
	rm -f *.dtbo

.PHONY: all modules dtbo install load unload reload clean
