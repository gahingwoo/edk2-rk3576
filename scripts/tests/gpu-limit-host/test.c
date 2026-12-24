// SPDX-License-Identifier: BSD-2-Clause-Patent
// GpuClockLimit.h: the limit never leaves the operating points, the
// regulator's range or the 775 mV this firmware writes at most.
#include <stdio.h>

#include "../../../Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/GpuClockLimit.h"

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf ("FAIL: " __VA_ARGS__); printf ("\n"); } } while (0)

static unsigned int
Need (
  unsigned int  Mhz
  )
{
  for (unsigned int i = 0; i < GPU_LIMIT_OPP_COUNT; i++) {
    if (mGpuLimitOpps[i].Mhz >= Mhz) {
      return mGpuLimitOpps[i].Uv;
    }
  }

  return 0;
}

int
main (
  void
  )
{
  CHECK (GPU_LIMIT_OPP_COUNT == 8 && mGpuLimitOpps[7].Mhz == GPU_LIMIT_TABLE_MAX_MHZ &&
         mGpuLimitOpps[7].Uv == GPU_LIMIT_TABLE_MAX_UV, "mainline's table ends at 950 MHz, 850 mV");
  CHECK (GPU_LIMIT_TABLE_MAX_UV <= GPU_LIMIT_REG_MAX_UV, "the table is inside the regulator's range");
  CHECK (GPU_LIMIT_HARD_MAX_UV <= GPU_LIMIT_TABLE_MAX_UV && GPU_LIMIT_HARD_MAX_MHZ <= GPU_LIMIT_TABLE_MAX_MHZ,
         "the firmware's own ceiling is inside the table");
  CHECK (Need (GPU_LIMIT_HARD_MAX_MHZ) == GPU_LIMIT_HARD_MAX_UV, "800 MHz is the 775 mV point");
  CHECK (500000 + 0x2C * 6250 == GPU_LIMIT_HARD_MAX_UV, "BUCK5 0x2C is the ceiling");

  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_STANDARD, 1, 1, 750000) == 600, "standard at 750 mV: 600");
  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_STANDARD, 1, 1, 775000) == 600, "standard on a raised rail: 600");
  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_MHZ_800, 1, 1, 775000) == 800, "800 at 775 mV");
  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_MHZ_800, 1, 1, 750000) == 700, "the raise failed: 700 by the table");
  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_MHZ_800, 0, 1, 775000) == 600, "rail not read: 600");
  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_MHZ_800, 1, 0, 775000) == 600, "not a plain RK3576: 600");
  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_MHZ_800, 1, 1, 781250) == 600, "a rail above what we write: 600");
  CHECK (GpuClockLimitMhz (GPU_CLOCK_LIMIT_MHZ_800, 1, 1, 0) == 600, "zero: 600");
  CHECK (GpuClockLimitMhz (7, 1, 1, 775000) == 600, "an unknown option is standard");

  for (unsigned int opt = 0; opt < 4; opt++) {
    for (unsigned int uv = 0; uv <= 1200000; uv += 6250) {
      for (int f = 0; f < 4; f++) {
        unsigned int  m = GpuClockLimitMhz (opt, f & 1, f >> 1, uv);

        CHECK (m >= GPU_LIMIT_DEFAULT_MHZ && m <= GPU_LIMIT_HARD_MAX_MHZ, "opt %u uv %u: %u MHz", opt, uv, m);
        CHECK (m == GPU_LIMIT_DEFAULT_MHZ || (Need (m) != 0 && Need (m) <= uv && uv <= GPU_LIMIT_HARD_MAX_UV),
               "opt %u uv %u: %u MHz not covered", opt, uv, m);
      }
    }
  }

  printf (fails ? "gpu-limit-host: %d FAILED\n" : "gpu-limit-host: ok\n", fails);
  return fails != 0;
}
