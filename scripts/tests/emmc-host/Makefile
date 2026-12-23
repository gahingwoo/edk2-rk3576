# SPDX-License-Identifier: BSD-2-Clause-Patent
# EmmcDxe's block reads and writes against a model of an eMMC that fails, on
# an AArch64 host.  `make run EDK2=<EDK2 with the patches of patches/>`.
CC ?= gcc
EDK2 ?= ../../../third_party/edk2
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Werror -Wno-address-of-packed-member -Wno-unused-function \
	-fshort-wchar -ffunction-sections -Wl,--gc-sections \
	-I$(EDK2)/MdePkg/Include -I$(EDK2)/MdePkg/Include/AArch64 -I$(EDK2)/MdeModulePkg/Include
SRC = $(EDK2)/MdeModulePkg/Bus/Sd/EmmcDxe/EmmcBlockIo.c

emmc-host: test.c $(SRC)
	$(CC) $(CFLAGS) -I$(dir $(SRC)) -DEMMC_BLOCK_IO='"$(abspath $(SRC))"' -o $@ test.c

run: emmc-host
	./emmc-host

clean:
	rm -f emmc-host
