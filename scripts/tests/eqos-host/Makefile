# SPDX-License-Identifier: BSD-2-Clause-Patent
# DwcEqosSnpDxe's EqosUtil.c against a made-up register file. `make run`.
# The EDK2 headers come from ../fwcheck (EDK2_DIR to use a tree you have).
DRV   = ../../../Silicon/Synopsys/DesignWare/Drivers/DwcEqosSnpDxe
EDK2 := $(shell python3 -B ../fwcheck/acpi.py headers)
ARCH := $(if $(filter aarch64 arm64,$(shell uname -m)),AArch64,X64)
CFLAGS = -std=gnu11 -O1 -g -w -DMDEPKG_NDEBUG -fshort-wchar -fno-builtin \
	-include Uefi.h -include Library/PcdLib.h -include Library/DebugLib.h -include pcd.h -ffunction-sections -fdata-sections \
	-I$(DRV) -I$(DRV)/../../Include -I$(DRV)/../../../../../Rockchip/Include \
	-I$(EDK2)/MdePkg/Include -I$(EDK2)/MdePkg/Include/$(ARCH) \
	-I$(EDK2)/MdeModulePkg/Include -I$(EDK2)/EmbeddedPkg/Include -I$(EDK2)/NetworkPkg/Include

run: eqos-host
	./eqos-host

# Only the functions the test calls are linked; the rest needs EDK2.
eqos-host: test.c pcd.h $(DRV)/EqosUtil.c
	$(CC) $(CFLAGS) -Wl,--gc-sections -o $@ test.c $(DRV)/EqosUtil.c

pcd.h: ../fwcheck/config.toml
	python3 -B ../fwcheck/acpi.py pcds tspi3m > $@

clean:
	rm -f eqos-host pcd.h
