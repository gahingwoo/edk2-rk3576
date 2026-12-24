/** @file
 *
 *  The GPU clock limit the firmware tells the OS, from the rail it read
 *  back.  Decisions only, no EDK2 header: scripts/tests/gpu-limit-host
 *  builds this file on the host.
 *
 *  The table is mainline Linux rk3576.dtsi gpu_opp_table; the range is
 *  vdd_gpu_s0 (RK806 dcdc-reg5) in the TaishanPi 3M, CM5 and ROCK 4D device
 *  trees: regulator-min-microvolt 550000, regulator-max-microvolt 900000.
 *  The rail feeds the GPU alone (mali-supply); no memory supply hangs on it.
 *
 *  The limit goes into the _DSD of GPU0 (Gpu.asl) as "gpu-clock-limit-mhz"
 *  with "gpu-supply-microvolt"; wddm-mali reads it (gpufw_calc.h) and checks
 *  it against the same table again.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef RK3576_GPU_CLOCK_LIMIT_H_
#define RK3576_GPU_CLOCK_LIMIT_H_

//
// Values of the "GPU clock limit" setup option.  STANDARD is the rail as the
// PMIC powers it up and no point above 600 MHz; MHZ_800 is the 775 mV raise
// (GpuRail.c, RaiseRail), which covers SPLL / 1 = 702 MHz.  There is no
// higher value: 900 and 950 MHz exist in the table, but the CRU has no
// source for them that is the GPU's own (GPLL and CPLL undivided are above
// 950 MHz, AUPLL is audio's, LPLL the A53 cluster's); they need the GPU's
// PVTPLL, which only BL31 sets (SCMI_CLK_GPU).  More voltage without a
// faster clock is only heat.
//
#define GPU_CLOCK_LIMIT_STANDARD  0
#define GPU_CLOCK_LIMIT_MHZ_800   1

#define GPU_LIMIT_DEFAULT_MHZ     600
#define GPU_LIMIT_HARD_MAX_MHZ    800       // the highest this firmware ever names
#define GPU_LIMIT_HARD_MAX_UV     775000    // the highest it ever writes (BUCK5 0x2C)
#define GPU_LIMIT_TABLE_MAX_MHZ   950
#define GPU_LIMIT_TABLE_MAX_UV    850000
#define GPU_LIMIT_REG_MIN_UV      550000
#define GPU_LIMIT_REG_MAX_UV      900000

typedef struct {
  unsigned short    Mhz;
  unsigned int      Uv;
} GPU_LIMIT_OPP;

static const GPU_LIMIT_OPP  mGpuLimitOpps[] = {
  { 300, 700000 }, { 400, 700000 }, { 500, 700000 }, { 600, 700000 },
  { 700, 725000 }, { 800, 775000 }, { 900, 825000 }, { 950, 850000 },
};

#define GPU_LIMIT_OPP_COUNT  (sizeof (mGpuLimitOpps) / sizeof (mGpuLimitOpps[0]))

/**
  The limit to name: the highest operating point the rail covers, not above
  what the option asks for, and never above GPU_LIMIT_HARD_MAX_MHZ.

  @param[in] Option      GPU_CLOCK_LIMIT_*; anything else counts as STANDARD.
  @param[in] RailValid   The rail was read back and is on.
  @param[in] PlainChip   OTP specification of a plain RK3576 (not J, M or S).
  @param[in] RailUv      BUCK5 as read back after any raise.

  @return MHz; GPU_LIMIT_DEFAULT_MHZ whenever anything does not hold.
**/
static inline unsigned int
GpuClockLimitMhz (
  unsigned int  Option,
  int           RailValid,
  int           PlainChip,
  unsigned int  RailUv
  )
{
  unsigned int  Ask;
  unsigned int  Limit;
  unsigned int  Index;

  Ask = (Option == GPU_CLOCK_LIMIT_MHZ_800) ? GPU_LIMIT_HARD_MAX_MHZ : GPU_LIMIT_DEFAULT_MHZ;
  if (!RailValid || !PlainChip || (RailUv < GPU_LIMIT_REG_MIN_UV) || (RailUv > GPU_LIMIT_HARD_MAX_UV)) {
    return GPU_LIMIT_DEFAULT_MHZ;
  }

  Limit = GPU_LIMIT_DEFAULT_MHZ;
  for (Index = 0; Index < GPU_LIMIT_OPP_COUNT; Index++) {
    if ((mGpuLimitOpps[Index].Mhz <= Ask) && (mGpuLimitOpps[Index].Uv <= RailUv) &&
        (mGpuLimitOpps[Index].Mhz > Limit))
    {
      Limit = mGpuLimitOpps[Index].Mhz;
    }
  }

  return Limit;
}

#endif // RK3576_GPU_CLOCK_LIMIT_H_
