# Where OnScreenKeyboardDxe puts its toggle key (ToggleLayout.h), on the host. `make run`.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror
HDR = ../../../Silicon/Rockchip/Drivers/OnScreenKeyboardDxe/ToggleLayout.h

osk-toggle-host: test.c $(HDR)
	$(CC) $(CFLAGS) -o $@ test.c

run: osk-toggle-host
	./osk-toggle-host

clean:
	rm -f osk-toggle-host
