# The boot progress bar of PlatformBootManagerLib (BootProgress.h) on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror
HDR = ../../../Silicon/Rockchip/Library/PlatformBootManagerLib/BootProgress.h

bootprogress-host: test.c $(HDR)
	$(CC) $(CFLAGS) -o $@ test.c

run: bootprogress-host
	./bootprogress-host

clean:
	rm -f bootprogress-host
