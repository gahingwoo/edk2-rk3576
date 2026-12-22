/*
 * Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <errno.h>

#include <drivers/delay_timer.h>
#include <lib/mmio.h>

#include "rk_i2c.h"

#define I2C_CON			0x000
#define I2C_CLKDIV		0x004
#define I2C_MRXADDR		0x008
#define I2C_MRXRADDR		0x00c
#define I2C_MTXCNT		0x010
#define I2C_MRXCNT		0x014
#define I2C_IEN			0x018
#define I2C_IPD			0x01c
#define I2C_TXDATA0		0x100
#define I2C_RXDATA0		0x200

#define I2C_CON_EN		(1U << 0)
#define I2C_CON_MOD_TX		(0U << 1)
#define I2C_CON_MOD_TRX		(1U << 1)
#define I2C_CON_START		(1U << 3)
#define I2C_CON_STOP		(1U << 4)
#define I2C_CON_LASTACK		(1U << 5)
#define I2C_CON_ACTACK		(1U << 6)
/* 1 cycle of data hold/setup and of START setup: what EDK2 and Linux use */
#define I2C_CON_TIMING		((1U << 8) | (1U << 12))

/* The timing half of CON, which the normal world's driver may have set */
#define I2C_CON_CFG		0xff00U

#define I2C_IPD_MBTF		(1U << 2)
#define I2C_IPD_MBRF		(1U << 3)
#define I2C_IPD_START		(1U << 4)
#define I2C_IPD_STOP		(1U << 5)
#define I2C_IPD_NAKRCV		(1U << 6)
#define I2C_IPD_ALL		0x7fU

#define I2C_ADDR_VALID		(1U << 24)

/*
 * 100 kHz from the 198 MHz (GPLL / 6) an RK3576 I2C controller runs at
 * out of reset: div = clk / (8 * 100 kHz) - 2 = 245, split
 * evenly.  Should the clock be slower, the bus is only slower.
 */
#define I2C_CLKDIV_100K		((122U << 16) | 123U)

/* A byte takes 90 us at 100 kHz, the longest phase here 270 us. */
#define I2C_TIMEOUT_US		2000U

static int rk_i2c_wait(uintptr_t base, uint32_t bit)
{
	uint32_t ipd;
	uint32_t t;

	for (t = 0; t < I2C_TIMEOUT_US; t++) {
		ipd = mmio_read_32(base + I2C_IPD);
		if ((ipd & I2C_IPD_NAKRCV) != 0U) {
			mmio_write_32(base + I2C_IPD, I2C_IPD_NAKRCV);
			return -EIO;
		}
		if ((ipd & bit) != 0U) {
			mmio_write_32(base + I2C_IPD, bit);
			return 0;
		}
		udelay(1);
	}

	return -ETIMEDOUT;
}

static int rk_i2c_start(uintptr_t base, uint32_t mode)
{
	int ret;

	mmio_write_32(base + I2C_IPD, I2C_IPD_ALL);
	mmio_write_32(base + I2C_CON, I2C_CON_EN | I2C_CON_START |
		      I2C_CON_ACTACK | mode | I2C_CON_TIMING);
	ret = rk_i2c_wait(base, I2C_IPD_START);
	mmio_write_32(base + I2C_CON,
		      mmio_read_32(base + I2C_CON) & ~I2C_CON_START);
	return ret;
}

static void rk_i2c_stop(uintptr_t base)
{
	mmio_write_32(base + I2C_IPD, I2C_IPD_ALL);
	mmio_write_32(base + I2C_CON, I2C_CON_EN | I2C_CON_STOP |
		      I2C_CON_TIMING);
	(void)rk_i2c_wait(base, I2C_IPD_STOP);
	mmio_write_32(base + I2C_IPD, I2C_IPD_ALL);
	mmio_write_32(base + I2C_CON, 0);
}

struct rk_i2c_saved {
	uint32_t clkdiv;
	uint32_t con;
	uint32_t ien;
};

static void rk_i2c_begin(uintptr_t base, struct rk_i2c_saved *old)
{
	old->clkdiv = mmio_read_32(base + I2C_CLKDIV);
	old->con = mmio_read_32(base + I2C_CON) & I2C_CON_CFG;
	old->ien = mmio_read_32(base + I2C_IEN);

	mmio_write_32(base + I2C_CON, 0);
	mmio_write_32(base + I2C_IEN, 0);
	mmio_write_32(base + I2C_IPD, I2C_IPD_ALL);
	mmio_write_32(base + I2C_CLKDIV, I2C_CLKDIV_100K);
}

/*
 * Leave the controller as it was found.  The firmware's own PMIC accesses
 * at ExitBootServices take the timing bits of CON from the register, and a
 * register address left in MRXRADDR would be sent before someone else's
 * read.
 */
static void rk_i2c_end(uintptr_t base, const struct rk_i2c_saved *old)
{
	rk_i2c_stop(base);
	mmio_write_32(base + I2C_MRXADDR, 0);
	mmio_write_32(base + I2C_MRXRADDR, 0);
	if (old->clkdiv != 0U) {
		mmio_write_32(base + I2C_CLKDIV, old->clkdiv);
	}
	mmio_write_32(base + I2C_CON, old->con);
	mmio_write_32(base + I2C_IEN, old->ien);
}

int rk_i2c_write_reg(uintptr_t base, uint8_t addr, uint8_t reg, uint8_t val)
{
	struct rk_i2c_saved old;
	int ret;

	rk_i2c_begin(base, &old);

	mmio_write_32(base + I2C_TXDATA0, ((uint32_t)addr << 1) |
		      ((uint32_t)reg << 8) | ((uint32_t)val << 16));
	ret = rk_i2c_start(base, I2C_CON_MOD_TX);
	if (ret == 0) {
		mmio_write_32(base + I2C_MTXCNT, 3);
		ret = rk_i2c_wait(base, I2C_IPD_MBTF);
	}

	rk_i2c_end(base, &old);
	return ret;
}

int rk_i2c_read_reg(uintptr_t base, uint8_t addr, uint8_t reg, uint8_t *val)
{
	struct rk_i2c_saved old;
	int ret;

	rk_i2c_begin(base, &old);

	/* TRX: address + register, repeated START, address | R, one byte */
	mmio_write_32(base + I2C_MRXADDR,
		      I2C_ADDR_VALID | ((uint32_t)addr << 1) | 1U);
	mmio_write_32(base + I2C_MRXRADDR, I2C_ADDR_VALID | reg);
	ret = rk_i2c_start(base, I2C_CON_MOD_TRX | I2C_CON_LASTACK);
	if (ret == 0) {
		mmio_write_32(base + I2C_MRXCNT, 1);
		ret = rk_i2c_wait(base, I2C_IPD_MBRF);
		if (ret == 0) {
			*val = (uint8_t)(mmio_read_32(base + I2C_RXDATA0) &
					 0xffU);
		}
	}

	rk_i2c_end(base, &old);
	return ret;
}
