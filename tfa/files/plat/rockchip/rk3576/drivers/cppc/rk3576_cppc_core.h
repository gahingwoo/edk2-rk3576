/*
 * Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RK3576_CPPC_CORE_H
#define RK3576_CPPC_CORE_H

/*
 * RK3576 CPU DVFS: the operating points, the choice of one, and the order in
 * which a voltage and a clock move.  No register access, so that the host
 * test (scripts/tests/cppc-host) compiles exactly what BL31 runs.
 *
 * The points are mainline Linux's (rk3576.dtsi, cluster0_opp_table and
 * cluster1_opp_table, opp-microvolt target), from 816 MHz up: below that
 * rk3576_clk.c leaves the PVTPLL for GPLL.  The host test compares them with
 * the device tree.
 *
 * Two limits on top of the table:
 *
 *  - uv_floor: a rail never goes below mainline's voltage for 1608 MHz, the
 *    rate the firmware sets at every boot without touching the rails.  The
 *    RK806 keeps its selectors over a reset that BL31 does not see (the
 *    watchdog, the TSADC), and the next boot must find enough voltage.  A
 *    lower clock still slows the cores, since its PVTPLL ring is longer.
 *  - CPPC_UV_LIMIT: regulator-max-microvolt of both rails in all three
 *    boards' device trees.  No point asks for it.
 *
 * Rockchip's kernel has voltage bins (opp-microvolt-L0 to -L10) on top of
 * this, chosen by timing the PVTPLL.  mainline has one voltage per rate.
 * The clock is a ring oscillator in the core's own supply, so a chip that
 * would need a higher bin runs a little slower than the nominal rate here,
 * not out of its timing.
 */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CPPC_UV_LIMIT		950000U
#define CPPC_RAIL_ERRORS_MAX	8U

struct cppc_opp {
	uint32_t mhz;
	uint32_t uv;
};

/* rk3576.dtsi cluster0_opp_table (Cortex-A53) */
static const struct cppc_opp cppc_opps_lit[] = {
	{  816, 700000 },
	{ 1008, 700000 },
	{ 1200, 700000 },
	{ 1416, 725000 },
	{ 1608, 750000 },
	{ 1800, 825000 },
	{ 2016, 900000 },
};

/* rk3576.dtsi cluster1_opp_table (Cortex-A72) */
static const struct cppc_opp cppc_opps_big[] = {
	{  816, 700000 },
	{ 1008, 700000 },
	{ 1200, 700000 },
	{ 1416, 712500 },
	{ 1608, 737500 },
	{ 1800, 800000 },
	{ 2016, 862500 },
	{ 2208, 925000 },
};

#define CPPC_UV_FLOOR_LIT	750000U
#define CPPC_UV_FLOOR_BIG	737500U

#define CPPC_OPP_COUNT(t)	(sizeof(t) / sizeof((t)[0]))

struct cppc_domain {
	const char *name;
	const struct cppc_opp *opps;
	uint32_t opp_count;
	uint32_t uv_floor;

	uint32_t top;		/* index of the fastest point allowed */
	uint32_t cur_mhz;
	uint32_t cur_uv;	/* 0: not known (a write failed) */
	uint32_t rail_errors;	/* failed writes in a row */
};

/* Both return 0 or a negative errno; set_uv waits out a rising ramp. */
struct cppc_ops {
	int (*set_uv)(struct cppc_domain *d, uint32_t uv);
	int (*set_mhz)(struct cppc_domain *d, uint32_t mhz);
};

/* The voltage a point gets: the table's, but never below the floor. */
static inline uint32_t cppc_opp_uv(const struct cppc_domain *d,
				   const struct cppc_opp *opp)
{
	return (opp->uv > d->uv_floor) ? opp->uv : d->uv_floor;
}

/*
 * Allow points up to the clock the firmware left.  Fails when that clock is
 * not a point of the table, or the rail is outside what the point needs and
 * the board allows.
 */
static inline int cppc_domain_init(struct cppc_domain *d, uint32_t mhz,
				   uint32_t uv)
{
	uint32_t i;

	for (i = 0U; i < d->opp_count; i++) {
		if (d->opps[i].mhz == mhz) {
			break;
		}
	}

	if ((i == d->opp_count) || (uv < d->opps[i].uv) ||
	    (uv > CPPC_UV_LIMIT)) {
		return -ERANGE;
	}

	d->top = i;
	d->cur_mhz = mhz;
	d->cur_uv = uv;
	d->rail_errors = 0U;
	return 0;
}

/*
 * The slowest point at or above the request, so as not to under-deliver.
 * With a regulator that keeps failing, only points the floor covers.
 */
static inline const struct cppc_opp *cppc_pick(const struct cppc_domain *d,
					       uint32_t desired)
{
	uint32_t top = d->top;
	uint32_t i;

	while ((d->rail_errors >= CPPC_RAIL_ERRORS_MAX) && (top > 0U) &&
	       (d->opps[top].uv > d->uv_floor)) {
		top--;
	}

	for (i = 0U; i < top; i++) {
		if (d->opps[i].mhz >= desired) {
			break;
		}
	}

	return &d->opps[i];
}

/*
 * Move to a point.  Clock down first, then the voltage, then the clock up:
 * at no moment does the clock have less than its point's voltage.  A voltage
 * that could not be set never lets the clock rise.
 */
static inline int cppc_move(struct cppc_domain *d, const struct cppc_opp *to,
			    const struct cppc_ops *ops)
{
	uint32_t uv = cppc_opp_uv(d, to);
	int uv_ret = 0;
	int ret;

	if (uv > CPPC_UV_LIMIT) {
		return -ERANGE;
	}

	if (to->mhz < d->cur_mhz) {
		ret = ops->set_mhz(d, to->mhz);
		if (ret != 0) {
			return ret;
		}
		d->cur_mhz = to->mhz;
	}

	if ((uv != d->cur_uv) && (d->rail_errors < CPPC_RAIL_ERRORS_MAX)) {
		uv_ret = ops->set_uv(d, uv);
		if (uv_ret == 0) {
			d->cur_uv = uv;
			d->rail_errors = 0U;
		} else {
			d->cur_uv = 0U;
			d->rail_errors++;
		}
	}

	if (to->mhz > d->cur_mhz) {
		if (uv_ret != 0) {
			return uv_ret;
		}
		/*
		 * After an error it may run at either rate.  Take it for the
		 * faster one, so that the voltage does not go down before the
		 * clock has been told to.
		 */
		ret = ops->set_mhz(d, to->mhz);
		d->cur_mhz = to->mhz;
		if (ret != 0) {
			return ret;
		}
	}

	return uv_ret;
}

/* RK806 BUCK selectors: 500 mV + 6.25 mV per step, 0 to 159. */
#define RK806_BUCK_UV_BASE	500000U
#define RK806_BUCK_UV_STEP	6250U
#define RK806_BUCK_SEL_MAX	159U

static inline int cppc_uv_to_sel(uint32_t uv, uint8_t *sel)
{
	uint32_t s;

	if ((uv < RK806_BUCK_UV_BASE) || (uv > CPPC_UV_LIMIT)) {
		return -ERANGE;
	}

	/* Round up: never below the point's voltage. */
	s = (uv - RK806_BUCK_UV_BASE + RK806_BUCK_UV_STEP - 1U) /
	    RK806_BUCK_UV_STEP;
	*sel = (uint8_t)s;
	return 0;
}

static inline int cppc_sel_to_uv(uint8_t sel, uint32_t *uv)
{
	if (sel > RK806_BUCK_SEL_MAX) {
		return -ERANGE;
	}

	*uv = RK806_BUCK_UV_BASE + (uint32_t)sel * RK806_BUCK_UV_STEP;
	return 0;
}

/*
 * Time for a rail to rise: 3125 uV/us, slower than every ramp BUCKn_CONFIG
 * can select short of its three slowest, and a fixed margin.  From the
 * bottom of the range when the start is not known.
 */
static inline uint32_t cppc_ramp_us(uint32_t from_uv, uint32_t to_uv)
{
	if (from_uv == 0U) {
		from_uv = RK806_BUCK_UV_BASE;
	}

	return (to_uv > from_uv) ? ((to_uv - from_uv) / 3125U + 50U) : 0U;
}

/*
 * Poll timer supervision.  A late tick can clear the timer's status just
 * before the next period ends and read the new one, and two ticks can come
 * close together after a long voltage step, so a single bad reading says
 * nothing: only CPPC_BAD_TICKS of them in a row stop the timer.  (On RK3588
 * the first one did, and the clocks then stayed where they were until the
 * next reset.)
 */
#define CPPC_BAD_TICKS		1000U

struct cppc_poll_watch {
	uint64_t last;
	uint32_t stuck;
	uint32_t fast;
};

/* 0 to go on, 1 the status does not clear, 2 ticking too fast. */
static inline uint32_t cppc_poll_check(struct cppc_poll_watch *w, uint64_t now,
				       bool still_pending, uint64_t min_gap)
{
	w->stuck = still_pending ? (w->stuck + 1U) : 0U;
	w->fast = ((now - w->last) < min_gap) ? (w->fast + 1U) : 0U;
	w->last = now;

	if (w->stuck > CPPC_BAD_TICKS) {
		return 1U;
	}

	return (w->fast > CPPC_BAD_TICKS) ? 2U : 0U;
}

#endif /* RK3576_CPPC_CORE_H */
