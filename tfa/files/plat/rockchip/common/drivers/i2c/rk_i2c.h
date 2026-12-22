/*
 * Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RK_I2C_H
#define RK_I2C_H

#include <stdint.h>

/*
 * Single-register access on a Rockchip RK3x I2C controller (v1, RK3399 and
 * later), polled, one byte at a time.  For BL31 use on a bus no other agent
 * drives at the same time.  The speed, the timing bits and the interrupt mask
 * are put back afterwards, so a driver in the normal world keeps its own.
 */
int rk_i2c_read_reg(uintptr_t base, uint8_t addr, uint8_t reg, uint8_t *val);
int rk_i2c_write_reg(uintptr_t base, uint8_t addr, uint8_t reg, uint8_t val);

#endif /* RK_I2C_H */
