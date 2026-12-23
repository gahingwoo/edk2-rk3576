# SPDX-License-Identifier: BSD-2-Clause-Patent
# ExitBootServicesHookDxe's OS identification (PeIdentify.h) on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
ALL_CFLAGS = $(CFLAGS) -std=gnu11 -Wall -Wextra -Werror
HDR = ../../../Silicon/Rockchip/Drivers/ExitBootServicesHookDxe/PeIdentify.h

osid-host: test.c $(HDR)
	$(CC) $(ALL_CFLAGS) -o $@ test.c

run: osid-host
	./osid-host

clean:
	rm -f osid-host
