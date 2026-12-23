# SPDX-License-Identifier: BSD-2-Clause-Patent
# The stored Display Mode (DisplayModeMigrate.h) and what a monitor can show (EdidLimits.h), on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror
S = ../../../Silicon/Rockchip
HDR = $(S)/RK3576/Drivers/RK3576Dxe/DisplayModeMigrate.h $(S)/Drivers/LcdGraphicsOutputDxe/EdidLimits.h \
      $(S)/Drivers/LcdGraphicsOutputDxe/DisplayPolicy.h

display-mode-host: test.c $(HDR)
	$(CC) $(CFLAGS) -o $@ test.c

run: display-mode-host
	./display-mode-host

clean:
	rm -f display-mode-host
