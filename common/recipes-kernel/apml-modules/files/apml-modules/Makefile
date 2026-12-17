# SPDX-License-Identifier: GPL-2.0
#
# Makefile for AMD APML (SBRMI and SBTSI) drivers
#
# Copyright (C) 2022 Advanced Micro Devices, Inc.
#

# If KDIR is not specified, assume the development source link
# is in the modules directory for the running kernel
obj-m += apml_common.o
obj-m += apml_sbrmi.o
apml_sbrmi-objs := sbrmi.o sbrmi-common.o

obj-m += apml_sbtsi.o

obj-m += apml_alertl.o

ccflags-y += -I$(KERNEL_EXTRA_HEADER_PATH)

SRC := $(shell pwd)

all:
	$(MAKE) -C $(KERNEL_SRC) M=$(SRC)

modules_install:
	$(MAKE) -C $(KERNEL_SRC) M=$(SRC) modules_install

clean:
	rm -f *.o *~ core .depend .*.cmd *.ko *.mod.c *.mod
	rm -f Module.markers Module.symvers modules.order
	rm -rf .tmp_versions Modules.symvers	
