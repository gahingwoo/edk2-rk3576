# SPDX-License-Identifier: BSD-2-Clause-Patent
# Where the logo goes above the list of systems (LogoLayout.h), on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror -I$(L)
L = ../../../Silicon/Rockchip/Library/PlatformBootManagerLib

run: logo-layout-host
	./logo-layout-host

logo-layout-host: test.c $(L)/LogoLayout.h
	$(CC) $(CFLAGS) -o $@ test.c

clean:
	rm -f logo-layout-host
