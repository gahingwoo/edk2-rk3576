/*
 * Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RK3576_CPPC_H
#define RK3576_CPPC_H

#include <stdint.h>

/*
 * CPU DVFS for an ACPI OS through CPPC (_CPC) registers in a PCC subspace.
 * See rk3576_cppc.c.
 */

/*
 * RK_SIP_CPPC_ENABLE: x1 = (I2C bus << 8) | address of the RK806.  Checks
 * the PMIC and the clocks and sets the subspace up; moves nothing, and the
 * poll timer stays off.  Returns 0 and in x1..x3 the subspace's base, the
 * doorbell register and (A72 MHz << 16) | A53 MHz, the highest performance,
 * or a negative CPPC_E_*.
 */
int rk3576_cppc_enable(uint32_t pmic, uint64_t *base, uint64_t *doorbell,
		       uint64_t *top);

#define CPPC_E_PARAM		(-1)	/* also what an unknown call returns */
#define CPPC_E_NOT_READY	(-2)	/* not enabled */
#define CPPC_E_PMIC		(-3)	/* the RK806 does not answer */
#define CPPC_E_RAIL		(-4)	/* a clock or a rail is not as expected */
#define CPPC_E_TIMER		(-5)	/* the poll timer does not count */
#define CPPC_E_IRQ		(-6)	/* no EL3 interrupt handler */
#define CPPC_E_CPU		(-7)	/* not called from the boot core */

/*
 * RK_SIP_CPPC_STATUS: x1 = why the poll timer was stopped << 32 | its ticks,
 * x2 = Write << 32 | Read commands, x3 = A72 << 32 | A53 rail voltage found
 * at RK_SIP_CPPC_ENABLE, uV.  Touches no hardware.
 */
int rk3576_cppc_status(uint64_t *ticks, uint64_t *cmds, uint64_t *rails);

/* RK_SIP_CPPC_POLL: x1 = 1 starts answering commands, 0 stops. */
int rk3576_cppc_poll(uint32_t on);

/*
 * Before a system reset: stop, and put both rails back to what the firmware
 * had, since the RK806 keeps its settings over the reset.
 */
void rk3576_cppc_prepare_reset(void);

#endif /* RK3576_CPPC_H */
