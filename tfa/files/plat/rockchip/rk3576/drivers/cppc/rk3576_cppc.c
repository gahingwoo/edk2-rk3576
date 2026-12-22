/*
 * Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

/*
 * RK3576 CPU DVFS for an ACPI OS: the platform side of CPPC (ACPI 6.5,
 * 8.4.6) with its registers in a PCC subspace (ACPI 6.5, 14).  Taken from
 * the RK3588 service of the same author and reduced to what this SoC needs.
 *
 * Why BL31
 * --------
 * Both CPU clocks are PVTPLLs, ring oscillators in the cores' own supply:
 * rk3576_clk.c has one ring length for 1608 to 2112 MHz on the A72, so up
 * there the voltage alone sets the frequency.  The two rails are BUCK1
 * (vdd_cpu_big_s0) and BUCK3 (vdd_cpu_lit_s0) of an RK806 at 0x23 on I2C1,
 * on the ArmSoM CM5, the Radxa ROCK 4D and the LCKFB TaishanPi 3M alike.
 *
 * Who owns I2C1
 * -------------
 * BL31, from the moment the poll timer is started to the reset.  The
 * firmware starts it at ExitBootServices, for Windows only, and hides the
 * I2C1 controller from the OS in the same place; two masters programming one
 * controller could write a wrong byte to the PMIC.
 *
 * The interface
 * -------------
 * One PCC subspace (type 1, polled, no platform interrupt), one block of
 * 0x20 bytes per clock domain (0: CPU0-3, A53; 1: CPU4-7, A72):
 *
 *   +0x00  Desired Performance      u32  OS writes, MHz
 *   +0x04  Performance Limited      u32  platform sets bit 0, OS clears
 *   +0x08  Reference Perf. Counter  u64  platform, nominal MHz x ticks
 *   +0x10  Delivered Perf. Counter  u64  platform, current MHz x ticks
 *
 * The OS writes the registers, puts the command in the header (0 Read,
 * 1 Write), clears Command Complete and rings the doorbell.  Nothing rings
 * here: the doorbell is a spare register of a timer channel nobody uses, and
 * a poll timer finds the command (on RK3588 Windows' doorbell writes never
 * raised the mailbox interrupt, so the poll carried that one too).  After
 * each answer the command byte is set to 0xff, so that a new command can be
 * told from an old one.
 *
 * The poll timer is NSTIMER1 channel 0 (interrupt 83), a Group 0 interrupt to
 * the boot core only: with GICv2 an interrupt aimed at every core wakes every
 * core.  Every 500 us while commands arrive, every 2 ms after 32 ms without
 * one (ACPI.sys fails a command after six checks NominalLatency, 1 ms,
 * apart).  The boot core must not be powered down, so the firmware offers
 * this only with the WFI-only idle table.
 *
 * Highest performance is the clock the firmware left, so its own "CPU
 * Maximum Frequency" setting and its check of the chip variant stay in
 * charge.
 */

#include <errno.h>
#include <stdbool.h>

#include <arch_helpers.h>
#include <bl31/interrupt_mgmt.h>
#include <common/debug.h>
#include <drivers/arm/gic_common.h>
#include <drivers/arm/gicv2.h>
#include <drivers/delay_timer.h>
#include <lib/mmio.h>
#include <lib/spinlock.h>
#include <lib/utils.h>
#include <plat/common/platform.h>
#include <platform_def.h>

#include <plat_private.h>
#include <rk3576_clk.h>
#include <rk_i2c.h>
#include <scmi_clock.h>
#include <soc.h>

#include "rk3576_cppc.h"
#include "rk3576_cppc_core.h"

#define PCC_BASE		CPPC_PCC_PAGE_BASE
#define PCC_SIZE		0x100U
#define PCC_SIGNATURE		0x50434300U	/* "PCC" | subspace 0 */
#define PCC_HDR_SIGNATURE	0x0U
#define PCC_HDR_COMMAND		0x4U
#define PCC_HDR_STATUS		0x6U
#define PCC_COMM_SPACE		0x8U

#define PCC_CMD_READ		0x00U
#define PCC_CMD_WRITE		0x01U
#define PCC_CMD_NONE		0xffU
#define PCC_STATUS_COMPLETE	(1U << 0)
#define PCC_STATUS_ERROR	(1U << 2)

#define DOM_BLOCK(d)		(PCC_BASE + PCC_COMM_SPACE + (d) * 0x20U)
#define DOM_DESIRED		0x00U
#define DOM_LIMITED		0x04U
#define DOM_REF_CTR		0x08U
#define DOM_DEL_CTR		0x10U
#define PERF_LIMITED_DESIRED	(1U << 0)

/*
 * Diagnostics, u32 fields in a device-mapped page the OS may read
 * (AcpiTables/CppcDiag.asl):
 *   0x00 magic "CPDG"          0x04 version
 *   0x08 poll timer ticks      0x0c Read commands     0x10 Write commands
 *   0x14 other commands        0x18 regulator/clock errors
 *   0x1c late ticks            0x20 why the timer was stopped, 0 while it runs
 *   0x24 + 4*d MHz set, 0x2c + 4*d MHz measured, 0x34 + 4*d uV set
 *   0x3c + 4*d last request, MHz
 */
#define DIAG(off)		(CPPC_DIAG_PAGE_BASE + (off))
#define DIAG_MAGIC_VALUE	0x47445043U
#define DIAG_MAGIC		0x00U
#define DIAG_VERSION		0x04U
#define DIAG_TICKS		0x08U
#define DIAG_READS		0x0cU
#define DIAG_WRITES		0x10U
#define DIAG_OTHERS		0x14U
#define DIAG_ERRORS		0x18U
#define DIAG_LATE		0x1cU
#define DIAG_STOPPED		0x20U
#define DIAG_SET_MHZ(d)		(0x24U + 4U * (d))
#define DIAG_REAL_MHZ(d)	(0x2cU + 4U * (d))
#define DIAG_UV(d)		(0x34U + 4U * (d))
#define DIAG_DESIRED(d)		(0x3cU + 4U * (d))

/* Rockchip timer (TRM 14.4), free running: reloads by itself */
#define POLL_TIMER		NSTIMER1_CHN_BASE(0)
#define POLL_IRQ		83U	/* irq_timer_ns_1_ch0 */
#define DOORBELL		(NSTIMER1_CHN_BASE(1) + TIMER_LOAD_COUNT1)
#define TIMER_INT_EN		(1U << 2)
#define POLL_FAST_US		500U
#define POLL_SLOW_US		2000U
#define POLL_BUSY_US		32000U
#define POLL_MIN_GAP_US		100U

/* CRU gates, high disables (clk-rk3576.c PCLK_BUSTIMER1, CLK_TIMER1_ROOT,
 * CLK_TIMER6, PCLK_I2C1, CLK_I2C1).  All are open out of reset.
 */
#define GATE_PCLK_BUSTIMER1	4
#define GATE_CLK_TIMER1_ROOT	10
#define GATE_CLK_TIMER6		11
#define GATE_PCLK_I2C1		0
#define GATE_CLK_I2C1		12

#define PVTPLL_GCK_CNT_AVG	0x54U	/* pulses per GCK_CAL_CNT = 1 us */

/* RK806 (Linux include/linux/mfd/rk808.h) */
#define RK806_BUS		1U
#define RK806_ADDR		0x23U
#define RK806_CHIP_NAME		0x5aU
#define RK806_CHIP_VER		0x5bU
#define RK806_ID		0x8060U
#define RK806_ID_MASK		0xfff0U
#define RK806_BUCK1_ON_VSEL	0x1aU
#define RK806_BUCK3_ON_VSEL	0x1cU

/*
 * What both rails are at after a power cycle (read on the TaishanPi 3M).  A
 * boot after a reset BL31 did not see can find them lower; they go back to
 * this, not to that, before the next reset.
 */
#define RAIL_POWER_ON_UV	850000U

#define DOM_LIT			0U
#define DOM_BIG			1U
#define DOM_COUNT		2U

static struct cppc_domain domains[DOM_COUNT] = {
	[DOM_LIT] = {
		.name = "A53",
		.opps = cppc_opps_lit,
		.opp_count = CPPC_OPP_COUNT(cppc_opps_lit),
		.uv_floor = CPPC_UV_FLOOR_LIT,
	},
	[DOM_BIG] = {
		.name = "A72",
		.opps = cppc_opps_big,
		.opp_count = CPPC_OPP_COUNT(cppc_opps_big),
		.uv_floor = CPPC_UV_FLOOR_BIG,
	},
};

static const uint32_t dom_clk[DOM_COUNT] = { ARMCLK_L, ARMCLK_B };
static const uint8_t dom_vsel[DOM_COUNT] = {
	RK806_BUCK3_ON_VSEL, RK806_BUCK1_ON_VSEL
};
static const uintptr_t dom_pvtpll[DOM_COUNT] = {
	PVTPLL_LITCORE_BASE, PVTPLL_BIGCORE_BASE
};

static spinlock_t cppc_lock;
static bool cppc_enabled;
static volatile bool cppc_polling;
static uint32_t ticks_per_us;	/* poll timer */
static uint32_t poll_period;
static struct cppc_poll_watch watch;
static uint64_t last_cnt;
static uint64_t last_cmd_cnt;
static uint32_t boot_uv[DOM_COUNT];
static uint32_t desired[DOM_COUNT];
static uint64_t ref_ctr[DOM_COUNT];
static uint64_t del_ctr[DOM_COUNT];

static void diag_inc(uint32_t off)
{
	mmio_write_32(DIAG(off), mmio_read_32(DIAG(off)) + 1U);
}

static uint64_t us_to_cnt(uint32_t us)
{
	return ((uint64_t)read_cntfrq_el0() / 1000000U) * us;
}

static int rail_write(uint32_t dom, uint32_t from_uv, uint32_t uv)
{
	uint8_t sel;
	int ret;

	ret = cppc_uv_to_sel(uv, &sel);
	if (ret == 0) {
		ret = rk_i2c_write_reg(I2C1_BASE, RK806_ADDR, dom_vsel[dom], sel);
	}
	if (ret == 0) {
		udelay(cppc_ramp_us(from_uv, uv));
	}
	return ret;
}

static int op_set_uv(struct cppc_domain *d, uint32_t uv)
{
	return rail_write((uint32_t)(d - domains), d->cur_uv, uv);
}

static int op_set_mhz(struct cppc_domain *d, uint32_t mhz)
{
	rk_scmi_clock_t *clk = rockchip_scmi_get_clock(0, dom_clk[d - domains]);

	if ((clk == NULL) || (clk->clk_ops == NULL) ||
	    (clk->clk_ops->set_rate(clk, (unsigned long)mhz * MHz) != 0)) {
		return -EIO;
	}
	return 0;
}

static const struct cppc_ops ops = {
	.set_uv = op_set_uv,
	.set_mhz = op_set_mhz,
};

/* The A72 cluster's CRU is not to be touched while the cluster is off. */
static bool dom_is_off(uint32_t dom)
{
	return (dom == DOM_BIG) && rk3576_cpub_is_suspended();
}

static void update_counters(void)
{
	uint64_t now = read_cntpct_el0();
	uint64_t dt = now - last_cnt;
	uint32_t i;

	last_cnt = now;

	for (i = 0U; i < DOM_COUNT; i++) {
		const struct cppc_domain *d = &domains[i];

		ref_ctr[i] += dt * d->opps[d->top].mhz;
		del_ctr[i] += dt * d->cur_mhz;
		mmio_write_64(DOM_BLOCK(i) + DOM_REF_CTR, ref_ctr[i]);
		mmio_write_64(DOM_BLOCK(i) + DOM_DEL_CTR, del_ctr[i]);
	}
}

static void update_diag(void)
{
	uint32_t i;

	for (i = 0U; i < DOM_COUNT; i++) {
		mmio_write_32(DIAG(DIAG_SET_MHZ(i)), domains[i].cur_mhz);
		mmio_write_32(DIAG(DIAG_UV(i)), domains[i].cur_uv);
		if (!dom_is_off(i)) {
			mmio_write_32(DIAG(DIAG_REAL_MHZ(i)),
				      mmio_read_32(dom_pvtpll[i] +
						   PVTPLL_GCK_CNT_AVG));
		}
	}
}

static void apply_requests(void)
{
	uint32_t i;

	for (i = 0U; i < DOM_COUNT; i++) {
		struct cppc_domain *d = &domains[i];
		uint32_t want = mmio_read_32(DOM_BLOCK(i) + DOM_DESIRED);

		if ((want == desired[i]) || dom_is_off(i)) {
			continue;
		}

		if (cppc_move(d, cppc_pick(d, want), &ops) != 0) {
			diag_inc(DIAG_ERRORS);
			mmio_write_32(DOM_BLOCK(i) + DOM_LIMITED,
				      mmio_read_32(DOM_BLOCK(i) + DOM_LIMITED) |
				      PERF_LIMITED_DESIRED);
		}

		/* A failed request is tried again when the OS changes it. */
		desired[i] = want;
		mmio_write_32(DIAG(DIAG_DESIRED(i)), want);
	}
}

static void pcc_answer(uint16_t status)
{
	dsbsy();
	mmio_write_16(PCC_BASE + PCC_HDR_COMMAND, PCC_CMD_NONE);
	dsbsy();
	mmio_write_16(PCC_BASE + PCC_HDR_STATUS, status);
	flush_dcache_range(PCC_BASE, PCC_SIZE);
	dsbsy();
}

static void service_command(void)
{
	static bool half_written;
	uint16_t status = PCC_STATUS_COMPLETE;
	uint32_t cmd;

	/* Drop any stale copy before reading what the OS wrote. */
	flush_dcache_range(PCC_BASE, PCC_SIZE);

	cmd = mmio_read_16(PCC_BASE + PCC_HDR_COMMAND) & 0xffU;
	if (cmd == PCC_CMD_NONE) {
		return;
	}

	/*
	 * The OS writes the command, then clears Command Complete, then rings
	 * the doorbell.  A tick can fall between the first two, and an answer
	 * given there would be wiped out by the second.  Give it until the
	 * next tick, 500 us away.
	 */
	if (((mmio_read_16(PCC_BASE + PCC_HDR_STATUS) & PCC_STATUS_COMPLETE) != 0U) &&
	    !half_written) {
		half_written = true;
		last_cmd_cnt = read_cntpct_el0();
		return;
	}
	half_written = false;

	/* Account the time spent at the old rates before changing them. */
	update_counters();

	if (cmd == PCC_CMD_WRITE) {
		diag_inc(DIAG_WRITES);
		apply_requests();
		update_counters();
	} else if (cmd == PCC_CMD_READ) {
		diag_inc(DIAG_READS);
	} else {
		diag_inc(DIAG_OTHERS);
		status |= PCC_STATUS_ERROR;
	}

	pcc_answer(status);
	last_cmd_cnt = read_cntpct_el0();
}

static void timer_stop(void)
{
	mmio_write_32(POLL_TIMER + TIMER_CONTROL_REG, TIMER_DIS);
	mmio_write_32(POLL_TIMER + TIMER_INTSTATUS, 1U);
}

/* The timer takes a new count only while it is off (TRM 14.5.1). */
static void timer_start(uint32_t us)
{
	timer_stop();
	mmio_write_32(POLL_TIMER + TIMER_LOAD_COUNT0, us * ticks_per_us);
	mmio_write_32(POLL_TIMER + TIMER_LOAD_COUNT1, 0U);
	mmio_write_32(POLL_TIMER + TIMER_CONTROL_REG,
		      TIMER_EN | TIMER_FMODE | TIMER_INT_EN);
	poll_period = us;
}

static void poll_stop(uint32_t why)
{
	cppc_polling = false;
	timer_stop();
	gicv2_disable_interrupt(POLL_IRQ);
	mmio_write_32(DIAG(DIAG_STOPPED), why);
}

static void poll_tick(void)
{
	uint64_t now = read_cntpct_el0();
	bool pending;
	uint32_t want;
	uint32_t why;

	mmio_write_32(POLL_TIMER + TIMER_INTSTATUS, 1U);
	dsbsy();
	pending = (mmio_read_32(POLL_TIMER + TIMER_INTSTATUS) & 1U) != 0U;

	/* prepare_reset() on another core may have the lock for good. */
	while (!spin_trylock(&cppc_lock)) {
		if (!cppc_polling) {
			return;
		}
	}

	if (cppc_polling) {
		diag_inc(DIAG_TICKS);
		if (pending) {
			diag_inc(DIAG_LATE);
		}

		why = cppc_poll_check(&watch, now, pending,
				      us_to_cnt(POLL_MIN_GAP_US));
		if (why != 0U) {
			poll_stop(why);
		} else {
			service_command();
			if ((mmio_read_32(DIAG(DIAG_TICKS)) % 64U) == 0U) {
				update_diag();
			}

			want = ((read_cntpct_el0() - last_cmd_cnt) <
				us_to_cnt(POLL_BUSY_US)) ? POLL_FAST_US :
							  POLL_SLOW_US;
			if (want != poll_period) {
				timer_start(want);
			}
		}
	}

	spin_unlock(&cppc_lock);
}

static uint64_t cppc_interrupt(uint32_t id, uint32_t flags, void *handle,
			       void *cookie)
{
	uint32_t iar = plat_ic_acknowledge_interrupt();
	uint32_t irq = iar & 0x3ffU;	/* the rest is the sending core */

	if (irq == GIC_SPURIOUS_INTERRUPT) {
		return 0U;
	}
	if (irq == POLL_IRQ) {
		poll_tick();
	}

	plat_ic_end_of_interrupt(iar);
	return 0U;
}

/* 24 or 100 MHz, by the CRU's choice: measured against the system counter. */
static int timer_calibrate(void)
{
	uint32_t count;

	timer_stop();
	mmio_write_32(POLL_TIMER + TIMER_LOAD_COUNT0, UINT32_MAX);
	mmio_write_32(POLL_TIMER + TIMER_LOAD_COUNT1, 0U);
	mmio_write_32(POLL_TIMER + TIMER_CONTROL_REG, TIMER_EN | TIMER_FMODE);
	udelay(10);
	count = mmio_read_32(POLL_TIMER + TIMER_CURRENT_VALUE0);
	udelay(200);
	count = mmio_read_32(POLL_TIMER + TIMER_CURRENT_VALUE0) - count;
	timer_stop();

	/* Some versions count down. */
	if (count > (UINT32_MAX / 2U)) {
		count = 0U - count;
	}

	ticks_per_us = (count + 100U) / 200U;
	return ((ticks_per_us < 20U) || (ticks_per_us > 110U)) ? -EIO : 0;
}

static int find_rails(void)
{
	uint8_t name;
	uint8_t ver;
	uint32_t i;

	if ((rk_i2c_read_reg(I2C1_BASE, RK806_ADDR, RK806_CHIP_NAME, &name) != 0) ||
	    (rk_i2c_read_reg(I2C1_BASE, RK806_ADDR, RK806_CHIP_VER, &ver) != 0) ||
	    (((((uint32_t)name << 8) | ver) & RK806_ID_MASK) != RK806_ID)) {
		return CPPC_E_PMIC;
	}

	for (i = 0U; i < DOM_COUNT; i++) {
		rk_scmi_clock_t *clk = rockchip_scmi_get_clock(0, dom_clk[i]);
		uint32_t uv;
		uint8_t sel;

		if (rk_i2c_read_reg(I2C1_BASE, RK806_ADDR, dom_vsel[i], &sel) != 0) {
			return CPPC_E_PMIC;
		}

		if (dom_is_off(i) || (clk == NULL) || (clk->clk_ops == NULL) ||
		    (cppc_sel_to_uv(sel, &uv) != 0) ||
		    (cppc_domain_init(&domains[i],
				      (uint32_t)(clk->clk_ops->get_rate(clk) / MHz),
				      uv) != 0)) {
			return CPPC_E_RAIL;
		}

		boot_uv[i] = (uv > RAIL_POWER_ON_UV) ? uv : RAIL_POWER_ON_UV;
	}

	return 0;
}

static void pcc_init(void)
{
	uint32_t i;

	zeromem((void *)CPPC_DIAG_PAGE_BASE, 0x100U);
	zeromem((void *)PCC_BASE, PCC_SIZE);

	for (i = 0U; i < DOM_COUNT; i++) {
		/* None applied yet: the OS's first request always is. */
		desired[i] = UINT32_MAX;
		mmio_write_32(DOM_BLOCK(i) + DOM_DESIRED,
			      domains[i].opps[domains[i].top].mhz);
	}

	last_cnt = read_cntpct_el0();
	last_cmd_cnt = last_cnt;
	update_counters();
	update_diag();
	mmio_write_32(DIAG(DIAG_VERSION), 1U);
	mmio_write_32(DIAG(DIAG_MAGIC), DIAG_MAGIC_VALUE);

	mmio_write_32(PCC_BASE + PCC_HDR_SIGNATURE, PCC_SIGNATURE);
	pcc_answer(PCC_STATUS_COMPLETE);
}

static int enable_locked(void)
{
	uint32_t flags = 0U;
	uint8_t this_cpu;
	int ret;

	mmio_write_32(CRU_BASE + CRU_CLKGATE_CON(17),
		      BITS_WITH_WMASK(0U, 1U, GATE_PCLK_BUSTIMER1));
	mmio_write_32(CRU_BASE + CRU_CLKGATE_CON(18),
		      BITS_WITH_WMASK(0U, 3U, GATE_CLK_TIMER1_ROOT));
	mmio_write_32(CRU_BASE + CRU_CLKGATE_CON(12),
		      BITS_WITH_WMASK(0U, 1U, GATE_PCLK_I2C1));
	mmio_write_32(CRU_BASE + CRU_CLKGATE_CON(12),
		      BITS_WITH_WMASK(0U, 1U, GATE_CLK_I2C1));
	dsbsy();

	ret = find_rails();
	if (ret != 0) {
		return ret;
	}

	if (timer_calibrate() != 0) {
		return CPPC_E_TIMER;
	}

	set_interrupt_rm_flag(flags, NON_SECURE);
	if (register_interrupt_type_handler(INTR_TYPE_EL3, cppc_interrupt,
					    flags) != 0) {
		return CPPC_E_IRQ;
	}

	/*
	 * This core only.  gicv2_set_spi_routing() needs target masks this
	 * platform does not have; the first ITARGETSR reads as the mask of
	 * the core that reads it.
	 */
	this_cpu = mmio_read_8(PLAT_GICD_BASE + GICD_ITARGETSR);
	gicv2_disable_interrupt(POLL_IRQ);
	gicv2_set_interrupt_group(POLL_IRQ, GICV2_INTR_GROUP0);
	gicv2_set_interrupt_priority(POLL_IRQ, GIC_HIGHEST_SEC_PRIORITY);
	mmio_write_8(PLAT_GICD_BASE + GICD_ITARGETSR + POLL_IRQ, this_cpu);

	pcc_init();
	return 0;
}

int rk3576_cppc_enable(uint32_t pmic, uint64_t *base, uint64_t *doorbell,
		       uint64_t *top)
{
	int ret = 0;

	if (pmic != ((RK806_BUS << 8) | RK806_ADDR)) {
		return CPPC_E_PARAM;
	}
	if (plat_my_core_pos() != 0U) {
		return CPPC_E_CPU;
	}

	spin_lock(&cppc_lock);
	if (!cppc_enabled) {
		ret = enable_locked();
		cppc_enabled = (ret == 0);
	}
	spin_unlock(&cppc_lock);

	*base = PCC_BASE;
	*doorbell = DOORBELL;
	*top = ((uint64_t)domains[DOM_BIG].opps[domains[DOM_BIG].top].mhz << 16) |
	       domains[DOM_LIT].opps[domains[DOM_LIT].top].mhz;
	return ret;
}

int rk3576_cppc_status(uint64_t *ticks, uint64_t *cmds, uint64_t *rails)
{
	if (!cppc_enabled) {
		return CPPC_E_NOT_READY;
	}

	*ticks = ((uint64_t)mmio_read_32(DIAG(DIAG_STOPPED)) << 32) |
		 mmio_read_32(DIAG(DIAG_TICKS));
	*cmds = ((uint64_t)mmio_read_32(DIAG(DIAG_WRITES)) << 32) |
		mmio_read_32(DIAG(DIAG_READS));
	*rails = ((uint64_t)boot_uv[DOM_BIG] << 32) | boot_uv[DOM_LIT];
	return 0;
}

int rk3576_cppc_poll(uint32_t on)
{
	if (!cppc_enabled) {
		return CPPC_E_NOT_READY;
	}

	spin_lock(&cppc_lock);
	if (on != 0U) {
		zeromem(&watch, sizeof(watch));
		last_cmd_cnt = read_cntpct_el0();
		mmio_write_32(DIAG(DIAG_STOPPED), 0U);
		cppc_polling = true;
		gicv2_enable_interrupt(POLL_IRQ);
		timer_start(POLL_FAST_US);
	} else {
		poll_stop(0U);
	}
	spin_unlock(&cppc_lock);

	return 0;
}

void rk3576_cppc_prepare_reset(void)
{
	uint32_t i;
	uint32_t t;

	if (!cppc_enabled) {
		return;
	}

	/* Only the firmware's boot state is wanted now: no new requests. */
	cppc_polling = false;
	dsbsy();

	/* The boot core may be in a voltage step: a few ms at the most. */
	for (t = 0U; !spin_trylock(&cppc_lock); t++) {
		if (t >= 50000U) {
			return;
		}
		udelay(1);
	}

	timer_stop();

	/* Up only, so no clock has to move first. */
	for (i = 0U; i < DOM_COUNT; i++) {
		if (domains[i].cur_uv < boot_uv[i]) {
			(void)rail_write(i, domains[i].cur_uv, boot_uv[i]);
		}
	}
	/* The lock stays taken: nothing may move the rails again. */
}
