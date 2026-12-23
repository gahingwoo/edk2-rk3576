# SPDX-License-Identifier: BSD-2-Clause-Patent
# The Recovery key logic of the SPL (dnl-key.h, inside the U-Boot patch) on the
# host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror -I.
PATCH = ../../../uboot/v2026.10/0004-rockchip-spl-enter-download-mode-when-a-key-is-held.patch

dnl-key-host: test.c dnl-key.h
	$(CC) $(CFLAGS) -o $@ test.c

dnl-key.h: $(PATCH)
	awk '/^diff --git/{on=($$4=="b/arch/arm/mach-rockchip/dnl-key.h")} on && /^\+/ && !/^\+\+\+/{print substr($$0,2)}' $< > $@
	test -s $@

run: dnl-key-host
	./dnl-key-host

clean:
	rm -f dnl-key-host dnl-key.h
