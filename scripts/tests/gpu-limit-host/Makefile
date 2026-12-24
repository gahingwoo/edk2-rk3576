# SPDX-License-Identifier: BSD-2-Clause-Patent
# RK3576Dxe's GPU clock limit (GpuClockLimit.h) on the host.  `make run`.
CC ?= gcc
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror
HDR = ../../../Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/GpuClockLimit.h

gpu-limit-host: test.c $(HDR)
	$(CC) $(CFLAGS) -o $@ test.c

run: gpu-limit-host
	./gpu-limit-host

clean:
	rm -f gpu-limit-host
