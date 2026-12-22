# RK3576 CPU DVFS: the operating points and the voltage/clock order of BL31's
# rk3576_cppc_core.h on the host. `make run`.
# `make run DTSI=path/to/rk3576.dtsi` also compares the tables with mainline.
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS += -std=gnu11 -Wall -Wextra -Werror
CORE = ../../../tfa/files/plat/rockchip/rk3576/drivers/cppc

cppc-host: test.c $(CORE)/rk3576_cppc_core.h
	$(CC) $(CFLAGS) -I$(CORE) -o $@ test.c

run: cppc-host
	./cppc-host
	python3 check_tables.py $(DTSI)

clean:
	rm -f cppc-host
