# SPDX-License-Identifier: BSD-2-Clause-Patent
# Which remembered boot target is a Windows (WindowsBootPlan.h), on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror -I$(S)
S = ../../../Silicon/Rockchip/Library/PlatformBootManagerLib

windows-target-host: test.c $(S)/WindowsBootPlan.h
	$(CC) $(CFLAGS) -o $@ test.c

run: windows-target-host
	./windows-target-host

clean:
	rm -f windows-target-host
