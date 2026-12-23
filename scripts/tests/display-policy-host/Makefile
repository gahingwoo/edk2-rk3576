# SPDX-License-Identifier: BSD-2-Clause-Patent
# Which connector and which mode the firmware picks (DisplayPolicy.h, HdmiHpd.h), on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror
S = ../../../Silicon/Rockchip
HDR = $(S)/Drivers/LcdGraphicsOutputDxe/DisplayPolicy.h $(S)/Library/DisplayLib/HdmiHpd.h

display-policy-host: test.c $(HDR)
	$(CC) $(CFLAGS) -o $@ test.c

run: display-policy-host
	./display-policy-host

clean:
	rm -f display-policy-host
