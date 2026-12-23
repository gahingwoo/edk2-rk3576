# SPDX-License-Identifier: BSD-2-Clause-Patent
# FdtPlatformDxe's device tree fix-ups and the EFI_DT_FIXUP_PROTOCOL buffer
# handling (FdtPlatformFixups.h) on the host, against the firmware's own
# trees and mainline kernel DTBs.
#
#   make run LINUX=/path/to/linux
#
# LINUX: a kernel tree (or the CI sparse checkout) with include/dt-bindings,
# include/uapi/linux and arch/arm64/boot/dts/rockchip.  libfdt comes from
# the system (libfdt-dev), or from LIBFDT_SRC=<dir with libfdt.h and *.c>,
# e.g. the dtc tree (the kernel copy lacks fdt_check.c).
LINUX ?= $(error set LINUX=/path/to/a/linux/tree)
ROOT := ../../..
FDTDIR := $(ROOT)/Silicon/Rockchip/RK3576/Drivers/FdtPlatformDxe
DTS := $(LINUX)/arch/arm64/boot/dts/rockchip
FWDTS := $(ROOT)/devicetree/mainline

CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
ALL_CFLAGS = $(CFLAGS) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -I$(LINUX)/include

ifdef LIBFDT_SRC
ALL_CFLAGS += -I$(LIBFDT_SRC)
LIBFDT := $(wildcard $(LIBFDT_SRC)/fdt*.c)
else
LIBS := -lfdt
endif

# Mainline boards: the ones this firmware runs, and one it does not (a tree
# stubble could hand over on another RK3576 board).  Those the kernel tree
# does not have yet are skipped.
MAINLINE := $(basename $(notdir $(wildcard $(addprefix $(DTS)/,\
	rk3576-rock-4d.dts rk3576-armsom-cm5-io.dts rk3576-armsom-sige5.dts))))
FIRMWARE := $(patsubst $(FWDTS)/%.dts,%,$(wildcard $(FWDTS)/*-uefi.dts))
DTBS := $(MAINLINE:%=out/%.dtb) $(MAINLINE:%=out/%.sym.dtb) $(FIRMWARE:%=out/%.dtb)

CPP_DT = cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
	-I $(FWDTS) -I $(DTS) -I $(LINUX)/include -I $(LINUX)/include/uapi

out/%.dtb: $(DTS)/%.dts
	@mkdir -p out
	$(CPP_DT) $< | dtc -q -I dts -O dtb -o $@ -
# The same with __symbols__, as distributions build boards that have overlays.
out/%.sym.dtb: $(DTS)/%.dts
	@mkdir -p out
	$(CPP_DT) $< | dtc -q -@ -I dts -O dtb -o $@ -
out/%-uefi.dtb: $(FWDTS)/%-uefi.dts
	@mkdir -p out
	$(CPP_DT) $< | dtc -q -I dts -O dtb -o $@ -

dtfixup-host: test.c edk2shim.h $(FDTDIR)/FdtPlatformFixups.h
	$(CC) $(ALL_CFLAGS) -o $@ test.c $(if $(LIBFDT_SRC),$(LIBFDT),) $(LIBS)

run: dtfixup-host $(DTBS)
	./dtfixup-host $(DTBS) $(EXTRA_DTBS)

clean:
	rm -rf dtfixup-host out

.PHONY: run clean
