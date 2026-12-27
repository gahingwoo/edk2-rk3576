# SPDX-License-Identifier: BSD-2-Clause-Patent
# Which Armbian is listed, is the default and is started (ArmbianPlan.h), on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror -I$(S)
S = ../../../Silicon/Rockchip/Include

armbian-plan-host: test.c $(S)/ArmbianPlan.h
	$(CC) $(CFLAGS) -o $@ test.c

run: armbian-plan-host
	./armbian-plan-host

clean:
	rm -f armbian-plan-host
