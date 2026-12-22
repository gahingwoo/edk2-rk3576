/*
 * Host test of rk3576_cppc_core.h, the code BL31 moves the CPU clocks with.
 * A simulated rail and clock check after every single step that the clock
 * never has less than its operating point's voltage, whatever fails.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rk3576_cppc_core.h"

#define CHECK(c) do { if (!(c)) { \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint32_t hw_uv, hw_mhz;
static uint32_t uv_max_ok;
static int fail_uv, fail_mhz;		/* 1: no effect, 2: takes effect */
static unsigned int uv_writes, checks;

static uint32_t need_uv(const struct cppc_domain *d, uint32_t mhz)
{
	for (uint32_t i = 0; i < d->opp_count; i++) {
		if (d->opps[i].mhz == mhz) {
			return d->opps[i].uv;
		}
	}
	CHECK(!"clock is a point of the table");
	return 0;
}

static void invariant(const struct cppc_domain *d)
{
	checks++;
	CHECK(hw_uv >= need_uv(d, hw_mhz));
	CHECK(hw_uv <= uv_max_ok);
	CHECK(hw_uv <= CPPC_UV_LIMIT);
	CHECK(hw_mhz <= d->opps[d->top].mhz);
}

static int sim_uv(struct cppc_domain *d, uint32_t uv)
{
	uint8_t sel;
	uint32_t back;

	uv_writes++;
	CHECK(uv >= d->uv_floor);
	CHECK(cppc_uv_to_sel(uv, &sel) == 0);
	CHECK(cppc_sel_to_uv(sel, &back) == 0 && back == uv);
	if (fail_uv != 1) {
		hw_uv = uv;
	}
	invariant(d);
	return fail_uv ? -EIO : 0;
}

static int sim_mhz(struct cppc_domain *d, uint32_t mhz)
{
	if (fail_mhz != 1) {
		hw_mhz = mhz;
	}
	invariant(d);
	return fail_mhz ? -EIO : 0;
}

static const struct cppc_ops ops = { .set_uv = sim_uv, .set_mhz = sim_mhz };

static struct cppc_domain make(int big)
{
	struct cppc_domain d = {
		.name = big ? "A72" : "A53",
		.opps = big ? cppc_opps_big : cppc_opps_lit,
		.opp_count = big ? CPPC_OPP_COUNT(cppc_opps_big)
				 : CPPC_OPP_COUNT(cppc_opps_lit),
		.uv_floor = big ? CPPC_UV_FLOOR_BIG : CPPC_UV_FLOOR_LIT,
	};
	return d;
}

/* As the firmware leaves a cluster: point `top`, rail `uv`. */
static void boot(struct cppc_domain *d, uint32_t top, uint32_t uv)
{
	hw_mhz = d->opps[top].mhz;
	hw_uv = uv;
	uv_max_ok = uv;
	fail_uv = 0;
	fail_mhz = 0;
	CHECK(cppc_domain_init(d, hw_mhz, uv) == 0);
	CHECK(d->top == top);
	invariant(d);
}

static void test_tables(void)
{
	for (int big = 0; big < 2; big++) {
		struct cppc_domain d = make(big);

		for (uint32_t i = 0; i < d.opp_count; i++) {
			CHECK(d.opps[i].uv <= CPPC_UV_LIMIT);
			CHECK((d.opps[i].uv - RK806_BUCK_UV_BASE) %
			      RK806_BUCK_UV_STEP == 0);
			if (i > 0) {
				CHECK(d.opps[i].mhz > d.opps[i - 1].mhz);
				CHECK(d.opps[i].uv >= d.opps[i - 1].uv);
			}
		}
		/* A reset at any moment leaves enough for the boot clock. */
		CHECK(d.uv_floor == need_uv(&d, 1608));
	}
}

static void test_init(void)
{
	struct cppc_domain d = make(1);

	CHECK(cppc_domain_init(&d, 1608, 737500) == 0);
	CHECK(cppc_domain_init(&d, 1608, 731250) != 0);	/* rail too low */
	CHECK(cppc_domain_init(&d, 1608, 956250) != 0);	/* above the board */
	CHECK(cppc_domain_init(&d, 2208, 850000) != 0);
	CHECK(cppc_domain_init(&d, 1700, 850000) != 0);	/* not a point */
	CHECK(cppc_domain_init(&d, 0, 850000) != 0);
}

static void test_pick(void)
{
	for (int big = 0; big < 2; big++) {
		struct cppc_domain d = make(big);

		for (uint32_t top = 4; top < d.opp_count; top++) {
			boot(&d, top, 950000);
			for (uint32_t want = 0; want < 3000; want++) {
				const struct cppc_opp *o = cppc_pick(&d, want);

				CHECK(o->mhz >= want || o == &d.opps[top]);
				CHECK(o <= &d.opps[top]);
				CHECK(o == d.opps || (o - 1)->mhz < want);
			}
			CHECK(cppc_pick(&d, UINT32_MAX) == &d.opps[top]);

			d.rail_errors = CPPC_RAIL_ERRORS_MAX;
			CHECK(cppc_pick(&d, UINT32_MAX)->mhz == 1608);
			CHECK(cppc_pick(&d, 0)->mhz == 816);
		}
	}
}

/* Every point to every other, with every combination of failures. */
static void test_moves(void)
{
	for (int big = 0; big < 2; big++) {
		struct cppc_domain d0 = make(big);
		uint32_t top = d0.opp_count - 1;

		for (uint32_t a = 0; a <= top; a++) {
			for (uint32_t b = 0; b <= top; b++) {
				for (int f = 0; f < 9; f++) {
					struct cppc_domain d = d0;
					int ret;

					boot(&d, top, d.opps[top].uv);
					CHECK(cppc_move(&d, &d.opps[a], &ops) == 0);
					CHECK(hw_mhz == d.opps[a].mhz);
					CHECK(hw_uv == cppc_opp_uv(&d, &d.opps[a]));

					fail_uv = f % 3;
					fail_mhz = f / 3;
					ret = cppc_move(&d, &d.opps[b], &ops);
					if (f == 0) {
						CHECK(ret == 0);
						CHECK(hw_mhz == d.opps[b].mhz);
						CHECK(hw_uv == cppc_opp_uv(&d, &d.opps[b]));
					}
					invariant(&d);

					/* And it recovers. */
					fail_uv = 0;
					fail_mhz = 0;
					CHECK(cppc_move(&d, &d.opps[0], &ops) == 0);
					CHECK(cppc_move(&d, &d.opps[top], &ops) == 0);
					CHECK(hw_mhz == d.opps[top].mhz);
					CHECK(hw_uv == d.opps[top].uv);
				}
			}
		}
	}
}

/* From the power-on 850 mV, capped at 1608 MHz, as with the default setup. */
static void test_default_cap(void)
{
	for (int big = 0; big < 2; big++) {
		struct cppc_domain d = make(big);

		boot(&d, 4, 850000);
		CHECK(cppc_move(&d, cppc_pick(&d, 816), &ops) == 0);
		uv_writes = 0;
		for (uint32_t want = 0; want < 3000; want += 7) {
			CHECK(cppc_move(&d, cppc_pick(&d, want), &ops) == 0);
			CHECK(hw_uv == d.uv_floor);
		}
		CHECK(hw_mhz == 1608);
		CHECK(uv_writes == 0);	/* the rail is written once */
	}
}

static void test_random(void)
{
	srand(1);
	for (int run = 0; run < 400; run++) {
		struct cppc_domain d = make(run & 1);
		uint32_t top = 4 + (uint32_t)rand() % (d.opp_count - 4);
		uint32_t uv = (top == 4) ? 850000 : d.opps[top].uv;
		int rate = (run % 4 == 3) ? 2 : 30;	/* one failure in n */

		boot(&d, top, uv);
		for (int i = 0; i < 2000; i++) {
			fail_uv = (rand() % rate == 0) ? 1 + rand() % 2 : 0;
			fail_mhz = (rand() % 50 == 0) ? 1 : 0;
			cppc_move(&d, cppc_pick(&d, (uint32_t)rand() % 2600), &ops);
			invariant(&d);
		}
	}
}

static void test_ramp(void)
{
	CHECK(cppc_ramp_us(900000, 737500) == 0);
	CHECK(cppc_ramp_us(737500, 925000) == 110);
	CHECK(cppc_ramp_us(0, 925000) == 186);
}

static void test_poll(void)
{
	struct cppc_poll_watch w = { 0 };
	uint64_t now = 1000000;
	int i;

	/* One late tick now and then, for ever: goes on. */
	for (i = 0; i < 100000; i++) {
		now += (i % 5) ? 12000 : 100;
		CHECK(cppc_poll_check(&w, now, i % 3 == 0, 2400) == 0);
	}
	memset(&w, 0, sizeof(w));
	w.last = now;
	/* A status that never clears stops it, after 1000 ticks. */
	for (i = 1; ; i++) {
		now += 12000;
		if (cppc_poll_check(&w, now, true, 2400) != 0) {
			break;
		}
	}
	CHECK(i == 1001);
	memset(&w, 0, sizeof(w));
	w.last = now;
	for (i = 1; ; i++) {
		now += 100;
		if (cppc_poll_check(&w, now, false, 2400) == 2) {
			break;
		}
	}
	CHECK(i == 1001);
}

int main(void)
{
	test_tables();
	test_init();
	test_pick();
	test_moves();
	test_default_cap();
	test_random();
	test_ramp();
	test_poll();
	printf("cppc-host: ok, %u steps checked\n", checks);
	return 0;
}
