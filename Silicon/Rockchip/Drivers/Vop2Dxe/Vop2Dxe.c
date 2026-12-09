/** @file
  Vop2 DXE Driver, install RK_CRTC_PROTOCOL.

  Copyright (c) 2022 Rockchip Electronics Co. Ltd.

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/RockchipDisplayLib.h>
#include <Library/CruLib.h>
#include <Library/FdtLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiLib.h>

#include <Library/MediaBusFormat.h>
#include <Library/DrmModes.h>

#include <Guid/Fdt.h>

#include <Protocol/ExitBootServicesOsNotify.h>
#include <Protocol/RockchipCrtcProtocol.h>

#include "Vop2Dxe.h"
#include "Vop2Rk3576.h"

//
// Heavy debug instrumentation tags for the RK3576 VOP2 bring-up.
// All traces emitted at DEBUG_INFO so they survive RELEASE builds.
//
#define VOP2_TRACE(Fmt, ...)  \
  DEBUG ((DEBUG_INFO, "[RK3576-VOP2] " Fmt, ##__VA_ARGS__))
//
// VOP2 register reads: the standing belief in this tree has been that a plain
// MmioRead32() of a VOP2 OVL/VP/IF register during or after Vop2Enable is not
// side-effect free (that it perturbs the live overlay and drops HDMI sync),
// so VOP2_DUMP_REG was compiled out in 2a1ee1d.
//
// That belief is now in doubt, and it matters because it is the reason we are
// blind:
//
//   - The symptom it was blamed for (no-signal) is INTERMITTENT, and it is
//     still intermittent with every one of those reads removed.  A cause that
//     is gone while the effect remains is not the cause.
//   - The one hard piece of evidence for "reads are dangerous" was a Shell
//     `dmem` of 0x27D01810 taking a synchronous external abort.  dmem reads at
//     byte/64-bit width; the VOP2 APB only answers 32-bit aligned accesses, so
//     that abort says something about dmem, not about VOP2.
//
// So make it a switch instead of a verdict.  Build once each way and compare:
// if the intermittency tracks this flag, the original diagnosis was right and
// this comment is wrong.  If it does not, we get our register dumps back.
//
#ifndef RK_VOP2_DIAG_READS
#define RK_VOP2_DIAG_READS  0
#endif

#if RK_VOP2_DIAG_READS
#define VOP2_DUMP_REG(Tag, Addr) \
  VOP2_TRACE ("  %a [0x%08x] = 0x%08x\n", (Tag), (UINT32)(UINTN)(Addr), MmioRead32 (Addr))
#else
#define VOP2_DUMP_REG(Tag, Addr)  do { (VOID)(Tag); (VOID)(Addr); } while (FALSE)
#endif

STATIC VPS_CONFIG  mVpsConfigs[][VOP2_VP_MAX] = {
  {
    {
      .PlaneMask    = (1 << ROCKCHIP_VOP2_CLUSTER0 | 1 << ROCKCHIP_VOP2_ESMART0),
      .PrimaryPlane = ROCKCHIP_VOP2_ESMART0,
    },
    {
      .PlaneMask    = (1 << ROCKCHIP_VOP2_CLUSTER1 | 1 << ROCKCHIP_VOP2_ESMART1),
      .PrimaryPlane = ROCKCHIP_VOP2_ESMART1,
    },
    {
      .PlaneMask    = (1 << ROCKCHIP_VOP2_CLUSTER2 | 1 << ROCKCHIP_VOP2_ESMART2),
      .PrimaryPlane = ROCKCHIP_VOP2_ESMART2,
    },
    {
      .PlaneMask    = (1 << ROCKCHIP_VOP2_CLUSTER3 | 1 << ROCKCHIP_VOP2_ESMART3),
      .PrimaryPlane = ROCKCHIP_VOP2_ESMART3,
    },
  },
  {
    {
      .PlaneMask    = 0,
      .PrimaryPlane = 0,
    },
    {
      .PlaneMask = (1 << ROCKCHIP_VOP2_CLUSTER0 | 1 << ROCKCHIP_VOP2_ESMART0 |
        1 << ROCKCHIP_VOP2_CLUSTER1 | 1 << ROCKCHIP_VOP2_ESMART1),
      .PrimaryPlane = ROCKCHIP_VOP2_ESMART1,
    },
    {
      .PlaneMask = (1 << ROCKCHIP_VOP2_CLUSTER2 | 1 << ROCKCHIP_VOP2_ESMART2 |
        1 << ROCKCHIP_VOP2_CLUSTER3 | 1 << ROCKCHIP_VOP2_ESMART3),
      .PrimaryPlane = ROCKCHIP_VOP2_ESMART2,
    },
    {
      .PlaneMask    = 0,
      .PrimaryPlane = 0,
    },
  },
};

STATIC UINT32  mVpsConfigsSize = ARRAY_SIZE (mVpsConfigs);

STATIC CONST INT32  mSinTable[] = {
  0x00000000, 0x023be165, 0x04779632, 0x06b2f1d2, 0x08edc7b6, 0x0b27eb5c,
  0x0d61304d, 0x0f996a26, 0x11d06c96, 0x14060b67, 0x163a1a7d, 0x186c6ddd,
  0x1a9cd9ac, 0x1ccb3236, 0x1ef74bf2, 0x2120fb82, 0x234815ba, 0x256c6f9e,
  0x278dde6e, 0x29ac379f, 0x2bc750e8, 0x2ddf003f, 0x2ff31bdd, 0x32037a44,
  0x340ff241, 0x36185aee, 0x381c8bb5, 0x3a1c5c56, 0x3c17a4e7, 0x3e0e3ddb,
  0x3fffffff, 0x41ecc483, 0x43d464fa, 0x45b6bb5d, 0x4793a20f, 0x496af3e1,
  0x4b3c8c11, 0x4d084650, 0x4ecdfec6, 0x508d9210, 0x5246dd48, 0x53f9be04,
  0x55a6125a, 0x574bb8e5, 0x58ea90c2, 0x5a827999, 0x5c135399, 0x5d9cff82,
  0x5f1f5ea0, 0x609a52d1, 0x620dbe8a, 0x637984d3, 0x64dd894f, 0x6639b039,
  0x678dde6d, 0x68d9f963, 0x6a1de735, 0x6b598ea1, 0x6c8cd70a, 0x6db7a879,
  0x6ed9eba0, 0x6ff389de, 0x71046d3c, 0x720c8074, 0x730baeec, 0x7401e4bf,
  0x74ef0ebb, 0x75d31a5f, 0x76adf5e5, 0x777f903b, 0x7847d908, 0x7906c0af,
  0x79bc384c, 0x7a6831b8, 0x7b0a9f8c, 0x7ba3751c, 0x7c32a67c, 0x7cb82884,
  0x7d33f0c8, 0x7da5f5a3, 0x7e0e2e31, 0x7e6c924f, 0x7ec11aa3, 0x7f0bc095,
  0x7f4c7e52, 0x7f834ecf, 0x7fb02dc4, 0x7fd317b3, 0x7fec09e1, 0x7ffb025e,
  0x7fffffff
};



static VOP2_POWER_DOMAIN_DATA  mCluster0PdDataRK3588 = {
  .PdEnShift         = RK3588_CLUSTER0_PD_EN_SHIFT,
  .PdStatusShift     = RK3588_CLUSTER0_PD_STATUS_SHIFT,
  .PmuStatusShift    = RK3588_PD_CLUSTER0_PWR_STAT_SHIFI,
  .BisrEnStatusShift = RK3588_PD_CLUSTER0_REPAIR_EN_SHIFT,
};

static VOP2_POWER_DOMAIN_DATA  mCluster1PdDataRK3588 = {
  .PdEnShift         = RK3588_CLUSTER1_PD_EN_SHIFT,
  .PdStatusShift     = RK3588_CLUSTER1_PD_STATUS_SHIFT,
  .PmuStatusShift    = RK3588_PD_CLUSTER1_PWR_STAT_SHIFI,
  .BisrEnStatusShift = RK3588_PD_CLUSTER1_REPAIR_EN_SHIFT,
  .ParentPdData      = &mCluster0PdDataRK3588,
};

static VOP2_POWER_DOMAIN_DATA  mCluster2PdDataRK3588 = {
  .PdEnShift         = RK3588_CLUSTER2_PD_EN_SHIFT,
  .PdStatusShift     = RK3588_CLUSTER2_PD_STATUS_SHIFT,
  .PmuStatusShift    = RK3588_PD_CLUSTER2_PWR_STAT_SHIFI,
  .BisrEnStatusShift = RK3588_PD_CLUSTER2_REPAIR_EN_SHIFT,
  .ParentPdData      = &mCluster0PdDataRK3588,
};

static VOP2_POWER_DOMAIN_DATA  mCluster3PdDataRK3588 = {
  .PdEnShift         = RK3588_CLUSTER3_PD_EN_SHIFT,
  .PdStatusShift     = RK3588_CLUSTER3_PD_STATUS_SHIFT,
  .PmuStatusShift    = RK3588_PD_CLUSTER3_PWR_STAT_SHIFI,
  .BisrEnStatusShift = RK3588_PD_CLUSTER3_REPAIR_EN_SHIFT,
  .ParentPdData      = &mCluster0PdDataRK3588,
};

static VOP2_POWER_DOMAIN_DATA  mEsmartPdDataRK3588 = {
  .PdEnShift         = RK3588_ESMART_PD_EN_SHIFT,
  .PdStatusShift     = RK3588_ESMART_PD_STATUS_SHIFT,
  .PmuStatusShift    = RK3588_PD_ESMART_PWR_STAT_SHIFI,
  .BisrEnStatusShift = RK3588_PD_ESMART_REPAIR_EN_SHIFT,
};

static VOP2_POWER_DOMAIN_DATA  mDsc8KPdDataRK3588 = {
  .PdEnShift         = RK3588_DSC_8K_PD_EN_SHIFT,
  .PdStatusShift     = RK3588_DSC_8K_PD_STATUS_SHIFT,
  .PmuStatusShift    = RK3588_PD_DSC_8K_PWR_STAT_SHIFI,
  .BisrEnStatusShift = RK3588_PD_DSC_8K_REPAIR_EN_SHIFT,
};

static VOP2_POWER_DOMAIN_DATA  mDsc4KPdDataRK3588 = {
  .PdEnShift         = RK3588_DSC_4K_PD_EN_SHIFT,
  .PdStatusShift     = RK3588_DSC_4K_PD_STATUS_SHIFT,
  .PmuStatusShift    = RK3588_PD_DSC_4K_PWR_STAT_SHIFI,
  .BisrEnStatusShift = RK3588_PD_DSC_4K_REPAIR_EN_SHIFT,
};

static VOP2_WIN_DATA  mWinDataRK3588[8] = {
  {
    .Name             = "Cluster0",
    .PhysID           = ROCKCHIP_VOP2_CLUSTER0,
    .Type             = CLUSTER_LAYER,
    .WinSelPortOffset = 0,
    .LayerSelWinID    = 0,
    .RegOffset        = 0,
    .PdData           = &mCluster0PdDataRK3588,
  },

  {
    .Name             = "Cluster1",
    .PhysID           = ROCKCHIP_VOP2_CLUSTER1,
    .Type             = CLUSTER_LAYER,
    .WinSelPortOffset = 1,
    .LayerSelWinID    = 1,
    .RegOffset        = 0x200,
    .PdData           = &mCluster1PdDataRK3588,
  },

  {
    .Name             = "Cluster2",
    .PhysID           = ROCKCHIP_VOP2_CLUSTER2,
    .Type             = CLUSTER_LAYER,
    .WinSelPortOffset = 2,
    .LayerSelWinID    = 4,
    .RegOffset        = 0x400,
    .PdData           = &mCluster2PdDataRK3588,
  },

  {
    .Name             = "Cluster3",
    .PhysID           = ROCKCHIP_VOP2_CLUSTER3,
    .Type             = CLUSTER_LAYER,
    .WinSelPortOffset = 3,
    .LayerSelWinID    = 5,
    .RegOffset        = 0x600,
    .PdData           = &mCluster3PdDataRK3588,
  },

  {
    .Name             = "Esmart0",
    .PhysID           = ROCKCHIP_VOP2_ESMART0,
    .Type             = ESMART_LAYER,
    .WinSelPortOffset = 4,
    .LayerSelWinID    = 2,
    .RegOffset        = 0,
    .PdData           = &mEsmartPdDataRK3588,
  },

  {
    .Name             = "Esmart1",
    .PhysID           = ROCKCHIP_VOP2_ESMART1,
    .Type             = ESMART_LAYER,
    .WinSelPortOffset = 5,
    .LayerSelWinID    = 3,
    .RegOffset        = 0x200,
    .PdData           = &mEsmartPdDataRK3588,
  },

  {
    .Name             = "Esmart2",
    .PhysID           = ROCKCHIP_VOP2_ESMART2,
    .Type             = ESMART_LAYER,
    .WinSelPortOffset = 6,
    .LayerSelWinID    = 6,
    .RegOffset        = 0x400,
    .PdData           = &mEsmartPdDataRK3588,
  },

  {
    .Name             = "Esmart3",
    .PhysID           = ROCKCHIP_VOP2_ESMART3,
    .Type             = ESMART_LAYER,
    .WinSelPortOffset = 7,
    .LayerSelWinID    = 7,
    .RegOffset        = 0x600,
    .PdData           = &mEsmartPdDataRK3588,
  },
};

STATIC VOP2_DSC_DATA  mDscDataRK3588[] = {
  {
    .id                   = ROCKCHIP_VOP2_DSC_8K,
    .PdData               = &mDsc8KPdDataRK3588,
    .max_slice_num        = 8,
    .max_linebuf_depth    = 11,
    .min_bits_per_pixel   = 8,
    .dsc_txp_clk_src_name = "dsc_8k_txp_clk_src",
    .dsc_txp_clk_name     = "dsc_8k_txp_clk",
    .dsc_pxl_clk_name     = "dsc_8k_pxl_clk",
    .dsc_cds_clk_name     = "dsc_8k_cds_clk",
  },

  {
    .id                   = ROCKCHIP_VOP2_DSC_4K,
    .PdData               = &mDsc4KPdDataRK3588,
    .max_slice_num        = 2,
    .max_linebuf_depth    = 11,
    .min_bits_per_pixel   = 8,
    .dsc_txp_clk_src_name = "dsc_4k_txp_clk_src",
    .dsc_txp_clk_name     = "dsc_4k_txp_clk",
    .dsc_pxl_clk_name     = "dsc_4k_pxl_clk",
    .dsc_cds_clk_name     = "dsc_4k_cds_clk",
  },
};


//
// RK3576 has 3 video ports (vs 4 on RK3588) and a smaller window set
// (2 cluster + 4 esmart). The window/PD/DSC tables are reused from
// the RK3588 layout where they overlap. NOTE: Many register offsets
// inside this driver are RK3588-specific and the RK3576 hardware
// layout differs; this table is the minimum needed to compile and
// to bring the driver up structurally for ROCK 4D. Real bring-up of
// the RK3576 VOP2 register programming is still required.
//

/*
 * RK3576 plane mask.
 *
 * This firmware draws one image on one video port.  Attaching windows it
 * never enables is not free: each attached layer takes a mixer layer, so
 * listing four of them put the only window we do enable (Esmart0) on
 * mixer layer 2, blending over two mixers whose sources (Cluster0, Cluster1)
 * are disabled, with whatever alpha configuration RK3576's per-VP mixers
 * happen to reset to.  Mainline never produces that arrangement: with one
 * plane, normalized_zpos is 0, only nibble 0 of OVL_LAYER_SEL is filled, and
 * vop2_setup_alpha() skips zpos 0 entirely (rockchip_vop2_reg.c:1974).
 *
 * Esmart1 was also not a legal choice for VP0 in the first place.  mainline
 * rk3576_vop_win_data gives Esmart1 possible_vp_mask = BIT(1) | BIT(2) and
 * layer_sel_id[vp0] = 0xf (rockchip_vop2_reg.c:904-918), so on RK3576 that
 * window cannot feed VP0 at all.  The vendor BSP has an explicit quirk for
 * exactly this request, forcing Esmart1/Esmart3 to VP1 (rockchip_drm_vop2.c
 * :6747).
 *
 * So: one layer for the one display, and for the two-display policy the
 * second port gets Esmart1, which is a port it is allowed to feed.
 * Cluster0/Cluster1 stay out because nothing here configures a cluster
 * window.
 */
STATIC VOP2_VP_PLANE_MASK  mVpPlaneMaskRK3576[VOP2_VP_MAX][VOP2_VP_MAX] = {
  { /* one display policy */
    { /* main display */
      .PrimaryPlaneId   = ROCKCHIP_VOP2_ESMART0,
      .AttachedLayersNr = 1,
      .AttachedLayers   = { ROCKCHIP_VOP2_ESMART0 },
    },
    { /* second display */ },
    { /* third  display */ },
    { /* fourth display */ },
  },
  { /* two display policy */
    { /* main display */
      .PrimaryPlaneId   = ROCKCHIP_VOP2_ESMART0,
      .AttachedLayersNr = 1,
      .AttachedLayers   = { ROCKCHIP_VOP2_ESMART0 },
    },
    { /* second display */
      .PrimaryPlaneId   = ROCKCHIP_VOP2_ESMART1,
      .AttachedLayersNr = 1,
      .AttachedLayers   = { ROCKCHIP_VOP2_ESMART1 },
    },
    { /* third  display */ },
    { /* fourth display */ },
  },
  { /* three display policy (stub) */ },
  { /* four  display policy (stub) */ },
};

STATIC VOP2_VP_DATA  mVpDataRK3576[3] = {
  {
    .Feature       = VOP_FEATURE_OUTPUT_10BIT,
    .PreScanMaxDly = 42,
    .MaxDclk       = 600000,
    .MaxOutput     = { 4096, 2304 },
  },
  {
    .Feature       = VOP_FEATURE_OUTPUT_10BIT,
    .PreScanMaxDly = 40,
    .MaxDclk       = 600000,
    .MaxOutput     = { 2560, 1600 },
  },
  {
    .Feature       = 0,
    .PreScanMaxDly = 52,
    .MaxDclk       = 200000,
    .MaxOutput     = { 1920, 1080 },
  },
};

STATIC VOP2_DATA  mVop2RK3576 = {
  .Version   = VOP_VERSION_RK3576,
  .NrVps     = 3,
  .VpData    = mVpDataRK3576,
  .WinData   = mWinDataRK3588,
  .DscData   = mDscDataRK3588,
  /* Use the RK3576-specific plane mask that only references layers
   * findable within the first NrLayers=6 entries of mWinDataRK3588. */
  .PlaneMask = mVpPlaneMaskRK3576[0],
  .NrLayers  = 6,
  .NrMixers  = 5,
  .NrGammas  = 3,
  .NrDscs    = 2,
};

STATIC UINT8  RK3588Vop2VpPrimaryPlaneOrder[VOP2_VP_MAX] = {
  ROCKCHIP_VOP2_ESMART0,
  ROCKCHIP_VOP2_ESMART1,
  ROCKCHIP_VOP2_ESMART2,
  ROCKCHIP_VOP2_ESMART3,
};

STATIC UINT8  RK3568Vop2VpPrimaryPlaneOrder[VOP2_VP_MAX] = {
  ROCKCHIP_VOP2_SMART0,
  ROCKCHIP_VOP2_SMART1,
  ROCKCHIP_VOP2_ESMART1,
};

STATIC UINT32  mRegsBackup[RK3568_MAX_REG] = { 0 };

//
// Deferred writes to VP_DSP_CTRL.
//
// Configuring a video port touches ten-odd fields of VP_DSP_CTRL: out mode,
// two dither enables, the channel swaps, interlace, field polarity, P2I, R2Y.
// Each was a full 32-bit MmioWrite32 landing on a live register, so the port
// was walked through a dozen configurations nobody designed on the way to the
// one that was intended. Mainline builds the value in a local and writes it
// once (rockchip_drm_vop2.c, vop2_crtc_atomic_enable).
//
// Rather than rewrite the field computation (which is where the RK3588
// rework went wrong before), the writes are deferred: while armed, a write to
// the deferred offset updates the shadow cache and skips the bus. Vop2Init
// flushes it with a single write once every field is settled.
//
// mVpDeferOffset is the register offset being deferred, or the sentinel when
// deferral is off. Offset 0 is REG_CFG_DONE, so it cannot be the sentinel.
//
#define VOP2_DEFER_NONE  0xFFFFFFFFU
STATIC UINT32  mVpDeferOffset = VOP2_DEFER_NONE;

STATIC VOP2  *RockchipVop2;

INLINE
UINT32
LogCalculate (
  IN UINT32  Input
  )
{
  INT32  Count = -1;

  if (Input == 0) {
    return 0;
  }

  while (Input) {
    Input >>= 1;
    Count++;
  }

  return Count;
}

INLINE
VOID
Vop2MaskWrite (
  IN  UINTN    Address,
  IN  UINT32   Offset,
  IN  UINT32   Mask,
  IN  UINT32   Shift,
  IN  UINT32   Value,
  IN  BOOLEAN  WriteMask
  )
{
  UINT32  CachedVal;

  if (!Mask) {
    return;
  }

  if (WriteMask) {
    Value = ((Value & Mask) << Shift) | (Mask << (Shift + 16));
  } else {
    CachedVal = mRegsBackup[Offset >> 2];

    Value                    = (CachedVal & ~(Mask << Shift)) | ((Value & Mask) << Shift);
    mRegsBackup[Offset >> 2] = Value;

    if (Offset == mVpDeferOffset) {
      //
      // Field folded into the shadow copy; the bus write happens once, when
      // Vop2Init flushes.
      //
      return;
    }
  }

  MmioWrite32 (Address + Offset, Value);
}

INLINE
VOID
Vop2Writel (
  IN UINTN   Address,
  IN UINT32  Offset,
  IN UINT32  Value
  )
{
  mRegsBackup[Offset >> 2] = Value;

  if (Offset == mVpDeferOffset) {
    return;
  }

  MmioWrite32 (Address + Offset, Value);
}

INLINE
VOID
Vop2GrfWrite (
  IN  UINTN   Address,
  IN  UINT32  Offset,
  IN  UINT32  Mask,
  IN  UINT32  Shift,
  IN  UINT32  Value
  )
{
  UINT32  TempVal = 0;

  TempVal = (Value << Shift) | (Mask << (Shift + 16));
  MmioWrite32 (Address + Offset, TempVal);
}

INLINE
UINT32
Vop2GrfRead (
  IN  UINTN   Address,
  IN  UINT32  Offset,
  IN  UINT32  Mask,
  IN  UINT32  Shift
  )
{
  return (MmioRead32 (Address + Offset) >> Shift) & Mask;
}

INLINE
UINT32
GenericHWeight32 (
  IN  UINT32  W
  )
{
  UINT32  Res = (W & 0x55555555) + ((W >> 1) & 0x55555555);

  Res = (Res & 0x33333333) + ((Res >> 2) & 0x33333333);
  Res = (Res & 0x0F0F0F0F) + ((Res >> 4) & 0x0F0F0F0F);
  Res = (Res & 0x00FF00FF) + ((Res >> 8) & 0x00FF00FF);
  return (Res & 0x0000FFFF) + ((Res >> 16) & 0x0000FFFF);
}

INLINE
INT32
FFS (
  int  x
  )
{
  int  r = 1;

  if (!x) {
    return 0;
  }

  if (!(x & 0xffff)) {
    x >>= 16;
    r  += 16;
  }

  if (!(x & 0xff)) {
    x >>= 8;
    r  += 8;
  }

  if (!(x & 0xf)) {
    x >>= 4;
    r  += 4;
  }

  if (!(x & 3)) {
    x >>= 2;
    r  += 2;
  }

  if (!(x & 1)) {
    r += 1;
  }

  return r;
}

STATIC
INT32
Vop2GetPrimaryPlane (
  OUT VOP2    *Vop2,
  IN  UINT32  PlaneMask
  )
{
  UINT32  i = 0;
  UINT8   *Vop2VpPrimaryPlaneOrder;
  UINT8   DefaultPrimaryPlane;

  if ((Vop2->Version == VOP_VERSION_RK3588) || (Vop2->Version == VOP_VERSION_RK3576)) {
    /* RK3576 uses ESMART0/1 as primary overlay planes (same layout as RK3588).
     * SMART0/1 are RK3568-specific window IDs absent from the RK3576 win table,
     * so using the RK3568 order here causes Vop2FindWinByPhysID to return NULL. */
    Vop2VpPrimaryPlaneOrder = RK3588Vop2VpPrimaryPlaneOrder;
    DefaultPrimaryPlane     = ROCKCHIP_VOP2_ESMART0;
  } else {
    Vop2VpPrimaryPlaneOrder = RK3568Vop2VpPrimaryPlaneOrder;
    DefaultPrimaryPlane     = ROCKCHIP_VOP2_SMART0;
  }

  for (i = 0; i < Vop2->Data->NrVps; i++) {
    if (PlaneMask & BIT (Vop2VpPrimaryPlaneOrder[i])) {
      return Vop2VpPrimaryPlaneOrder[i];
    }
  }

  return DefaultPrimaryPlane;
}

STATIC
CHAR8 *
GetPlaneName (
  IN UINT32  PlaneID
  )
{
  CHAR8  *Name = NULL;

  switch (PlaneID) {
    case ROCKCHIP_VOP2_CLUSTER0:
      Name = "Cluster0";
      break;
    case ROCKCHIP_VOP2_CLUSTER1:
      Name = "Cluster1";
      break;
    case ROCKCHIP_VOP2_ESMART0:
      Name = "Esmart0";
      break;
    case ROCKCHIP_VOP2_ESMART1:
      Name = "Esmart1";
      break;
    case ROCKCHIP_VOP2_SMART0:
      Name = "Smart0";
      break;
    case ROCKCHIP_VOP2_SMART1:
      Name = "Smart1";
      break;
    case ROCKCHIP_VOP2_CLUSTER2:
      Name = "Cluster2";
      break;
    case ROCKCHIP_VOP2_CLUSTER3:
      Name = "Cluster3";
      break;
    case ROCKCHIP_VOP2_ESMART2:
      Name = "Esmart2";
      break;
    case ROCKCHIP_VOP2_ESMART3:
      Name = "Esmart3";
      break;
  }

  return Name;
}

VOID
Vop2DumpRegisters (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2_WIN_DATA  *WinData
  )
{
  CRTC_STATE  *CrtcState     = &DisplayState->CrtcState;
  VOP2        *Vop2          = CrtcState->Private;
  UINT32      VPOffset       = CrtcState->CrtcID * 0x100;
  UINT32      WinOffset      = 0;
  UINT8       PrimaryPlaneID = 0;
  INT32       i              = 0;
  UINT32      Reg            = 0;

  /* sys registers */
  Reg = RK3588_VOP2_REG_BASE;
  DEBUG ((DEBUG_WARN, "SYS:"));
  for (i = 0; i < 0x100; i += 4) {
    if (i % 0x10 == 0) {
      DEBUG ((DEBUG_WARN, "\n"));
      DEBUG ((DEBUG_WARN, "%x:", Reg + i));
    }

    DEBUG ((DEBUG_WARN, " %08x", MmioRead32 (Reg + i)));
  }

  DEBUG ((DEBUG_WARN, "\n"));
  DEBUG ((DEBUG_WARN, "\n"));

  /* ovl registers */
  Reg = RK3588_VOP2_REG_BASE + RK3568_OVL_CTRL;
  DEBUG ((DEBUG_WARN, "OVL:"));
  for (i = 0; i < 0x100; i += 4) {
    if (i % 0x10 == 0) {
      DEBUG ((DEBUG_WARN, "\n"));
      DEBUG ((DEBUG_WARN, "%x:", Reg + i));
    }

    DEBUG ((DEBUG_WARN, " %08x", MmioRead32 (Reg + i)));
  }

  DEBUG ((DEBUG_WARN, "\n"));
  DEBUG ((DEBUG_WARN, "\n"));

  /* hdr registers */
  Reg = RK3588_VOP2_REG_BASE + 0x2000;
  DEBUG ((DEBUG_WARN, "HDR:"));
  for (i = 0; i < 0x40; i += 4) {
    if (i % 0x10 == 0) {
      DEBUG ((DEBUG_WARN, "\n"));
      DEBUG ((DEBUG_WARN, "%x:", Reg + i));
    }

    DEBUG ((DEBUG_WARN, " %08x", MmioRead32 (Reg + i)));
  }

  DEBUG ((DEBUG_WARN, "\n"));
  DEBUG ((DEBUG_WARN, "\n"));

  /* vp registers */
  Reg = RK3588_VOP2_REG_BASE + RK3568_VP0_DSP_CTRL + VPOffset;
  DEBUG ((DEBUG_WARN, "VP%d:", CrtcState->CrtcID));
  for (i = 0; i < 0x100; i += 4) {
    if (i % 0x10 == 0) {
      DEBUG ((DEBUG_WARN, "\n"));
      DEBUG ((DEBUG_WARN, "%x:", Reg + i));
    }

    DEBUG ((DEBUG_WARN, " %08x", MmioRead32 (Reg + i)));
  }

  DEBUG ((DEBUG_WARN, "\n"));
  DEBUG ((DEBUG_WARN, "\n"));

  /* plane registers */
  if (WinData) {
    WinOffset = WinData->RegOffset;
    if (WinData->Type == CLUSTER_LAYER) {
      Reg = RK3588_VOP2_REG_BASE + RK3568_CLUSTER0_WIN0_CTRL0 + WinOffset;
    } else {
      Reg = RK3588_VOP2_REG_BASE + RK3568_ESMART0_CTRL0 + WinOffset;
    }

    PrimaryPlaneID = Vop2->VpPlaneMask[CrtcState->CrtcID].PrimaryPlaneId;

    DEBUG ((DEBUG_WARN, "%a:", GetPlaneName (PrimaryPlaneID)));
    for (i = 0; i < 0x100; i += 4) {
      if (i % 0x10 == 0) {
        DEBUG ((DEBUG_WARN, "\n"));
        DEBUG ((DEBUG_WARN, "%x:", Reg + i));
      }

      DEBUG ((DEBUG_WARN, " %08x", MmioRead32 (Reg + i)));
    }

    DEBUG ((DEBUG_WARN, "\n"));
    DEBUG ((DEBUG_WARN, "\n"));
  }
}

STATIC
VOP2_WIN_DATA *
Vop2FindWinByPhysID (
  OUT VOP2   *Vop2,
  IN  INT32  PhysID
  )
{
  INT32  i = 0;

  for (i = 0; i < Vop2->Data->NrLayers; i++) {
    if (Vop2->Data->WinData[i].PhysID == PhysID) {
      return &Vop2->Data->WinData[i];
    }
  }

  return NULL;
}

INLINE
BOOLEAN
IsHotPlugDevices (
  IN  INT32  OutputType
  )
{
  switch (OutputType) {
    case DRM_MODE_CONNECTOR_HDMIA:
    case DRM_MODE_CONNECTOR_HDMIB:
    case DRM_MODE_CONNECTOR_TV:
    case DRM_MODE_CONNECTOR_DisplayPort:
    case DRM_MODE_CONNECTOR_VGA:
    case DRM_MODE_CONNECTOR_Unknown:
      return TRUE;
    default:
      return FALSE;
  }
}

STATIC
VOID
Vop2GlobalInitial (
  OUT DISPLAY_STATE  *DisplayState
  )
{
  CRTC_STATE              *CrtcState = &DisplayState->CrtcState;
  VOP2                    *Vop2      = CrtcState->Private;
  ROCKCHIP_CRTC_PROTOCOL  *Crtc      = (ROCKCHIP_CRTC_PROTOCOL *)CrtcState->Crtc;
  VOP2_WIN_DATA           *WinData;
  VOP2_VP_PLANE_MASK      *PlaneMask;
  UINT32                  BakIndex;
  UINT32                  i = 0, j = 0;
  UINT32                  LayerNr = 0;
  UINT8                   Shift = 0, TotalUsedLayer = 0;
  INT32                   PortMux    = 0;
  INT32                   LayerPhyID = 0;

  if (Vop2->GlobalInit) {
    return;
  }

  /* open the vop global pd */
  MicroSecondDelay (10);

  if ((DisplayState->VpsConfigModeID < 0) || (DisplayState->VpsConfigModeID >= mVpsConfigsSize)) {
    INT32  MainVpIndex = -1;
    INT32  ActiveVpNum = 0;

    for (i = 0; i < Vop2->Data->NrVps; i++) {
      if (Crtc->Vps[i].Enable) {
        ActiveVpNum++;
      }
    }

    PlaneMask  = Vop2->Data->PlaneMask;
    PlaneMask += (ActiveVpNum - 1) * VOP2_VP_MAX;

    /* find the first enabled non-hotplug device and use it as main display.
     * Disabled VPs have OutputType=0 which IsHotPlugDevices() returns FALSE for,
     * so skip them explicitly to avoid selecting a disabled VP as main. */
    for (i = 0; i < Vop2->Data->NrVps; i++) {
      if (Crtc->Vps[i].Enable && !IsHotPlugDevices (Crtc->Vps[i].OutputType)) {
        Vop2->VpPlaneMask[i] = PlaneMask[0];
        MainVpIndex          = i;
        break;
      }
    }

    /* if no non-hotplug VP found (e.g. HDMI-only), fall back to VP0 as main.
     * Setting MainVpIndex=0 prevents the "other display" loop below from
     * overwriting VpPlaneMask[0] with an empty secondary slot. */
    if (MainVpIndex < 0) {
      ActiveVpNum          = 0;
      Vop2->VpPlaneMask[0] = PlaneMask[0];
      MainVpIndex          = 0;
    }

    /* plane_mask[0] store main display, so we from plane_mask[1] */
    j = 1;

    /* init other display except main display */
    for (i = 0; i < Vop2->Data->NrVps; i++) {
      if ((i == MainVpIndex) || !Crtc->Vps[i].Enable) {
        continue;
      }

      Vop2->VpPlaneMask[i] = PlaneMask[j++];
    }

    for (i = 0; i < Vop2->Data->NrVps; i++) {
      LayerNr = Vop2->VpPlaneMask[i].AttachedLayersNr;
      for (j = 0; j < LayerNr; j++) {
        LayerPhyID                      = Vop2->VpPlaneMask[i].AttachedLayers[j];
        Vop2->VpPlaneMask[i].PlaneMask |= BIT (LayerPhyID);
      }
    }
  } else {
    UINT32  PlaneMask;
    UINT32  PrimaryPlaneID;

    for (i = 0; i < Vop2->Data->NrVps; i++) {
      PlaneMask                             = mVpsConfigs[DisplayState->VpsConfigModeID][i].PlaneMask;
      Vop2->VpPlaneMask[i].PlaneMask        = PlaneMask;
      LayerNr                               = GenericHWeight32 (PlaneMask);
      Vop2->VpPlaneMask[i].AttachedLayersNr = LayerNr;
      PrimaryPlaneID                        = Vop2GetPrimaryPlane (Vop2, PlaneMask);
      Vop2->VpPlaneMask[i].PrimaryPlaneId   = PrimaryPlaneID;
      Vop2->VpPlaneMask[i].PlaneMask        = PlaneMask;
      for (j = 0; j < LayerNr; j++) {
        Vop2->VpPlaneMask[i].AttachedLayers[j] = FFS (PlaneMask) - 1;
        PlaneMask                             &= ~BIT(Vop2->VpPlaneMask[i].AttachedLayers[j]);
      }
    }
  }

  /* open the vop plane pd(esmart) */
  /* status checkout --- todo */
  MicroSecondDelay (10);

  /* vop2 regs backup */
  for (BakIndex = 0; BakIndex < (RK3568_MAX_REG >> 2); BakIndex++) {
    mRegsBackup[BakIndex] = MmioRead32 (Vop2->BaseAddress + 4 * BakIndex);
  }

  //
  // Both of these are RK3588 "make this register class take effect
  // immediately" bits, and neither register means the same thing on RK3576:
  //
  //   0x600 is RK3576_OVL_CTRL(0), VP0's own overlay control, whose only
  //         defined bit is YUV_MODE (mainline rockchip_drm_vop2.h:776).
  //         Bit 28 is reserved there.
  //   0x030 is RK3576_SYS_CLUSTER_PD_CTRL_IMD, not DSP_IF_POL
  //         (rockchip_drm_vop2.h:412-413); it holds the VOP-internal
  //         cluster power domain.  The write happens to be inert, because
  //         that register is HIWORD-masked and this is a plain
  //         read-modify-write, so bit 28 lands in the mask half and rewrites
  //         bit 12 with its own value.  Inert by accident is still a live
  //         hazard sitting on a power-domain register.
  //
  // RK3576 needs neither: its OVL_LAYER_SEL and the per-window port select
  // are already immediate (the "_IMD" in RK3576_SMART_PORT_SEL_IMD).
  //
  if (Vop2->Version != VOP_VERSION_RK3576) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_OVL_CTRL,
      EN_MASK,
      OVL_PORT_MUX_REG_DONE_IMD_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_POL,
      EN_MASK,
      IF_CTRL_REG_DONE_IMD_SHIFT,
      1,
      FALSE
      );
  }

  for (i = 0; i < Vop2->Data->NrVps; i++) {
    DEBUG ((DEBUG_INIT, "vp%d have layer nr:%d[", i, Vop2->VpPlaneMask[i].AttachedLayersNr));
    for (j = 0; j < Vop2->VpPlaneMask[i].AttachedLayersNr; j++) {
      DEBUG ((DEBUG_INIT, "%d ", Vop2->VpPlaneMask[i].AttachedLayers[j]));
    }

    DEBUG ((DEBUG_INIT, "], primary plane: %d\n", Vop2->VpPlaneMask[i].PrimaryPlaneId));
  }

  if (Vop2->Version == VOP_VERSION_RK3576) {
    //
    // RK3576 overlay routing is a different shape from RK3568/RK3588, not a
    // variation on it.  Each video port owns an OVL_LAYER_SEL at
    // 0x604 + vp * 0x100, there is no global OVL_PORT_SEL at 0x608 at all,
    // and a window says which video port it feeds from a register inside the
    // window (RK3576_*_PORT_SEL_IMD, written in Vop2SetSmartWin).
    //
    // So the RK3588 code below did three things here, and on this part all
    // three were writes into thin air: the layer-sel nibbles went into VP0's
    // register for every VP, and both the win->port and port-mux loops wrote
    // 0x608, which RK3576 does not map.
    //
    // mainline rk3576_vop2_setup_layer_mixer() (rockchip_vop2_reg.c:2384)
    // starts from 0xffff (0xf per nibble means "this mixer layer is
    // disabled") and fills in only the layers actually attached, so a
    // mixer layer is never left pointed at a window nobody configured.
    //
    for (i = 0; i < Vop2->Data->NrVps; i++) {
      UINT32  LayerSel = 0x0000FFFFU;

      LayerNr = Vop2->VpPlaneMask[i].AttachedLayersNr;
      for (j = 0; j < LayerNr; j++) {
        LayerPhyID = Vop2->VpPlaneMask[i].AttachedLayers[j];
        WinData    = Vop2FindWinByPhysID (Vop2, LayerPhyID);
        if (WinData == NULL) {
          continue;
        }

        LayerSel &= ~(LAYER_SEL_MASK << (j * 4));
        LayerSel |= (UINT32)WinData->LayerSelWinID << (j * 4);
      }

      Vop2Writel (
        Vop2->BaseAddress,
        RK3576_OVL_LAYER_SEL + i * RK3576_OVL_VP_OFFSET,
        LayerSel
        );

      //
      // bg_dly is a fixed per-VP pipeline constant on RK3576, not RK3588's
      // "max delay minus port-mux depth", so nothing needs to be carried out
      // of this loop.  See Vop2PostConfig.
      //
      Crtc->Vps[i].BgOvlDly = 0;
    }
  } else {
    Shift = 0;
    /* layer sel win id */
    for (i = 0; i < Vop2->Data->NrVps; i++) {
      LayerNr = Vop2->VpPlaneMask[i].AttachedLayersNr;
      for (j = 0; j < LayerNr; j++) {
        LayerPhyID = Vop2->VpPlaneMask[i].AttachedLayers[j];
        WinData    = Vop2FindWinByPhysID (Vop2, LayerPhyID);
        if (WinData == NULL) {
          /* Layer not found in this SoC's window table; skip to avoid NULL deref */
          Shift += 4;
          continue;
        }

        Vop2MaskWrite (
          Vop2->BaseAddress,
          RK3568_OVL_LAYER_SEL,
          LAYER_SEL_MASK,
          Shift,
          WinData->LayerSelWinID,
          FALSE
          );
        Shift += 4;
      }
    }

    /* win sel port */
    for (i = 0; i < Vop2->Data->NrVps; i++) {
      LayerNr = Vop2->VpPlaneMask[i].AttachedLayersNr;
      for (j = 0; j < LayerNr; j++) {
        if (!Vop2->VpPlaneMask[i].AttachedLayers[j]) {
          continue;
        }

        LayerPhyID = Vop2->VpPlaneMask[i].AttachedLayers[j];
        WinData    = Vop2FindWinByPhysID (Vop2, LayerPhyID);
        if (WinData == NULL) {
          continue;
        }

        Shift      = WinData->WinSelPortOffset * 2;
        Vop2MaskWrite (
          Vop2->BaseAddress,
          RK3568_OVL_PORT_SEL,
          LAYER_SEL_PORT_MASK,
          LAYER_SEL_PORT_SHIFT + Shift,
          i,
          FALSE
          );
      }
    }

    /*
     * port mux config
     */
    for (i = 0; i < Vop2->Data->NrVps; i++) {
      Shift = i * 4;
      if (Vop2->VpPlaneMask[i].AttachedLayersNr) {
        TotalUsedLayer += Vop2->VpPlaneMask[i].AttachedLayersNr;
        PortMux         = TotalUsedLayer - 1;
      } else {
        PortMux = 8;
      }

      if (i == (Vop2->Data->NrVps - 1)) {
        PortMux = Vop2->Data->NrMixers;
      }

      Crtc->Vps[i].BgOvlDly = (Vop2->Data->NrMixers - PortMux) << 1;
      Vop2MaskWrite (
        Vop2->BaseAddress,
        RK3568_OVL_PORT_SEL,
        PORT_MUX_MASK,
        PORT_MUX_SHIFT + Shift,
        PortMux,
        FALSE
        );
    }
  }

  Vop2->GlobalInit = TRUE;
}

STATIC
UINT64
Vop2CalcDclk (
  IN UINT32  ChildClk,
  IN UINT32  MaxDclk
  )
{
  if (ChildClk * 4 <= MaxDclk) {
    return ChildClk * 4;
  } else if (ChildClk * 2 <= MaxDclk) {
    return ChildClk * 2;
  } else if (ChildClk <= MaxDclk) {
    return ChildClk;
  } else {
    return 0;
  }
}

STATIC
UINT64
Vop2CalcCruConfig (
  IN  DISPLAY_STATE  *DisplayState,
  OUT UINT32         *DclkCoreDiv,
  OUT UINT32         *DclkOutDiv,
  OUT UINT32         *IfPixclkDiv,
  OUT UINT32         *IfDclkDiv
  )
{
  CONNECTOR_STATE   *ConnectorState = &DisplayState->ConnectorState;
  DRM_DISPLAY_MODE  *DisplayMode    = &ConnectorState->DisplayMode;
  CRTC_STATE        *CrtcState      = &DisplayState->CrtcState;
  VOP2              *Vop2           = CrtcState->Private;
  UINT64            VPixclk         = DisplayMode->Clock;
  /* RK3576 VOP2 processes 2 pixels per clock (not 4 like RK3588).
   * Linux reference: VP0_CLK_CTRL = 0x01 (÷2) when HDMI works.
   * Using >> 2 (÷4) causes garbled timing seen by HDMI TX. */
  UINT64            DclkCoreRate    = VPixclk >> 1;
  UINT64            DclkRate        = VPixclk;
  UINT64            IfDclkRate;
  UINT64            IfPixclkRate;
  UINT64            DclkOutRate;
  INT32             OutputType = ConnectorState->Type;
  INT32             OutputMode = ConnectorState->OutputMode;
  UINT8             K          = 1;

  if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE &&
      (OutputMode == ROCKCHIP_OUT_MODE_YUV420))
  {
    DEBUG ((DEBUG_ERROR, "Dual channel and YUV420 can't work together\n"));
    return -RETURN_INVALID_PARAMETER;
  }

  if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE ||
      (OutputMode == ROCKCHIP_OUT_MODE_YUV420))
  {
    K = 2;
  }

  if (OutputType == DRM_MODE_CONNECTOR_HDMIA) {
    /*
     * K = 2: dclk_core = if_pixclk_rate > if_dclk_rate
     * K = 1: dclk_core = hdmie_edp_dclk > if_pixclk_rate
     */
    if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE ||
        (OutputMode == ROCKCHIP_OUT_MODE_YUV420))
    {
      DclkRate = DclkRate >> 1;
      K        = 2;
    }

    IfPixclkRate = (DclkCoreRate << 1) / K;
    IfDclkRate   = DclkCoreRate / K;

    if (VPixclk > VOP2_MAX_DCLK_RATE) {
      DclkRate = Vop2CalcDclk (DclkCoreRate, Vop2->Data->VpData->MaxDclk);
    }

    if (!DclkRate) {
      DEBUG ((
        DEBUG_ERROR,
        "DP IfPixclkRate out of range(MaxDclk: %d KHZ, DclkCore: %lld KHZ)\n",
        Vop2->Data->VpData->MaxDclk,
        IfPixclkRate
        ));
      return -RETURN_INVALID_PARAMETER;
    }

    *IfPixclkDiv = DclkRate / IfPixclkRate;
    *IfDclkDiv   = DclkRate / IfDclkRate;
    *DclkCoreDiv = DclkRate / DclkCoreRate;
    DEBUG ((
      DEBUG_INFO,
      "DclkRate:%lu,IfPixclkDiv;%d,IfDclkDiv:%d\n",
      DclkRate,
      *IfPixclkDiv,
      *IfDclkDiv
      ));
  } else if (OutputType == DRM_MODE_CONNECTOR_eDP) {
    /* edp_pixclk = edp_dclk > dclk_core */
    IfPixclkRate = VPixclk / K;
    IfDclkRate   = VPixclk / K;
    DclkRate     = IfPixclkRate * K;
    *DclkCoreDiv = DclkRate / DclkCoreRate;
    *IfPixclkDiv = DclkRate / IfPixclkRate;
    *IfDclkDiv   = *IfPixclkDiv;
  } else if (OutputType == DRM_MODE_CONNECTOR_DisplayPort) {
    DclkOutRate = VPixclk >> 2;
    DclkOutRate = DclkOutRate / K;

    DclkRate = Vop2CalcDclk (
                 DclkOutRate,
                 Vop2->Data->VpData->MaxDclk
                 );
    if (!DclkRate) {
      DEBUG ((
        DEBUG_ERROR,
        "DP dclk_core out of range(max_dclk: %d KHZ, dclk_core: %ld KHZ)\n",
        Vop2->Data->VpData->MaxDclk,
        DclkCoreRate
        ));
      return EFI_INVALID_PARAMETER;
    }

    *DclkOutDiv  = DclkRate / DclkOutRate;
    *DclkCoreDiv = DclkRate / DclkCoreRate;
  } else if (OutputType == DRM_MODE_CONNECTOR_DSI) {
    if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE) {
      K = 2;
    }

    if (CrtcState->dsc_enable) {
      /* dsc output is 96bit, dsi input is 192 bit */
      IfPixclkRate = CrtcState->dsc_cds_clk_rate >> 1;
    } else {
      IfPixclkRate = DclkCoreRate / K;
    }

    /* dclk_core = dclk_out * K = if_pixclk * K = VPixclk / 4 */
    DclkOutRate = DclkCoreRate / K;
    /* DclkRate = N * DclkCoreRate N = (1,2,4 ), we get a little factor here */
    DclkRate = Vop2CalcDclk (
                 DclkOutRate,
                 Vop2->Data->VpData->MaxDclk
                 );
    if (!DclkRate) {
      DEBUG ((
        DEBUG_INFO,
        "MIPI dclk out of range(max_dclk: %d KHZ, DclkRate: %ld KHZ)\n",
        Vop2->Data->VpData->MaxDclk,
        DclkRate
        ));
      return -EINVAL;
    }

    if (CrtcState->dsc_enable) {
      DclkRate /= CrtcState->dsc_slice_num;
    }

    *DclkOutDiv  = DclkRate / DclkOutRate;
    *DclkCoreDiv = DclkRate / DclkCoreRate;
    *IfPixclkDiv = 1;       /*mipi pixclk == dclk_out*/
    if (CrtcState->dsc_enable) {
      *IfPixclkDiv = DclkOutRate * 1000LL / IfPixclkRate;
    }
  }

  *IfPixclkDiv = LogCalculate (*IfPixclkDiv);
  *IfDclkDiv   = LogCalculate (*IfDclkDiv);
  *DclkCoreDiv = LogCalculate (*DclkCoreDiv);
  *DclkOutDiv  = LogCalculate (*DclkOutDiv);

  DEBUG ((DEBUG_INFO, "[VOP2](CalcCru)DclkRate     = %ld(divide: %d)\n", DclkRate, *DclkOutDiv));
  DEBUG ((DEBUG_INFO, "               DclkCoreRate = %ld(divide: %d)\n", DclkCoreRate, *DclkCoreDiv));
  DEBUG ((DEBUG_INFO, "               IfDclkRate   = %ld(divide: %d)\n", IfDclkRate, *IfDclkDiv));
  DEBUG ((DEBUG_INFO, "               IfPixclkRate = %ld(divide: %d)\n", IfPixclkRate, *IfPixclkDiv));

  return DclkRate;
}

STATIC
EFI_STATUS
Vop2CalcDscClk (
  OUT DISPLAY_STATE  *DisplayState
  )
{
  CRTC_STATE        *CrtcState      = &DisplayState->CrtcState;
  CONNECTOR_STATE   *ConnectorState = &DisplayState->ConnectorState;
  DRM_DISPLAY_MODE  *DisplayMode    = &ConnectorState->DisplayMode;
  UINT64            VPixclk         = DisplayMode->CrtcClock * 1000LL; /* video timing pixclk */
  UINT8             K               = 1;

  if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE) {
    K = 2;
  }

  CrtcState->dsc_txp_clk_rate = VPixclk;
  do_div (CrtcState->dsc_txp_clk_rate, (CrtcState->dsc_pixel_num * K));

  CrtcState->dsc_pxl_clk_rate = VPixclk;
  do_div (CrtcState->dsc_pxl_clk_rate, (CrtcState->dsc_slice_num * K));

  /* dsc_cds = crtc_clock / (cds_dat_width / bits_per_pixel)
    * cds_dat_width = 96;
    * bits_per_pixel = [8-12];
    * As cds clk is div from txp clk and only support 1/2/4 div,
    * so when txp_clk is equal to VPixclk, we set dsc_cds = crtc_clock / 4,
    * otherwise dsc_cds = crtc_clock / 8;
    */
  CrtcState->dsc_cds_clk_rate = VPixclk / (CrtcState->dsc_txp_clk_rate == VPixclk ? 4 : 8);

  return 0;
}

STATIC
UINT32
Vop2IfConfig (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2           *Vop2
  )
{
  CRTC_STATE                    *CrtcState      = &DisplayState->CrtcState;
  CONNECTOR_STATE               *ConnectorState = &DisplayState->ConnectorState;
  DRM_DISPLAY_MODE              *DisplayMode    = &ConnectorState->DisplayMode;
  struct rockchip_dsc_sink_cap  *dsc_sink_cap   = &CrtcState->dsc_sink_cap;
  UINT32                        VPOffset        = CrtcState->CrtcID * 0x100;
  UINT32                        OutputIf        = ConnectorState->OutputInterface;
  UINT32                        DclkCoreDiv     = 0;
  UINT32                        DclkOutDiv      = 0;
  UINT32                        IfPixclkDiv     = 0;
  UINT32                        IfDclkDiv       = 0;
  UINT32                        DclkRate;
  UINT32                        Val;

  // PIN_POL for all interfaces (HDMI, DP, eDP, RGB):
  //   BIT(HSYNC_POSITIVE)=BIT(0) means OUTPUT positive H-sync
  //   BIT(VSYNC_POSITIVE)=BIT(1) means OUTPUT positive V-sync
  // Set the bit when mode sync is positive (+H or +V), clear when negative.
  // Matches U-Boot rockchip_vop2.c rk3576_set_intf_mux() non-MIPI branch:
  //   val = (NHSYNC) ? 0 : BIT(HSYNC_POSITIVE);
  //   val |= (NVSYNC) ? 0 : BIT(VSYNC_POSITIVE);
  // For 2560x1440@60Hz +H+V (flags=0x5, NHSYNC=0, NVSYNC=0):
  //   Val = BIT(0)|BIT(1) = 3 → bits[5:4]=0x30 → IF_CTRL=0x80000033
  Val  = (DisplayMode->Flags & DRM_MODE_FLAG_NHSYNC) ? 0 : BIT (HSYNC_POSITIVE);
  Val |= (DisplayMode->Flags & DRM_MODE_FLAG_NVSYNC) ? 0 : BIT (VSYNC_POSITIVE);

  if (CrtcState->dsc_enable) {
    UINT32  K = 1;

    if (!Vop2->Data->NrDscs) {
      DEBUG ((DEBUG_ERROR, "Unsupported DSC\n"));
      return 0;
    }

    if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE) {
      K = 2;
    }

    CrtcState->dsc_id        = OutputIf & (VOP_OUTPUT_IF_MIPI0 | VOP_OUTPUT_IF_HDMI0) ? 0 : 1;
    CrtcState->dsc_slice_num = DisplayMode->CrtcHDisplay / dsc_sink_cap->slice_width / K;
    CrtcState->dsc_pixel_num = CrtcState->dsc_slice_num > 4 ? 4 : CrtcState->dsc_slice_num;

    Vop2CalcDscClk (DisplayState);
    DEBUG ((
      DEBUG_INFO,
      "Enable DSC%d slice:%dx%d, slice num:%d\n",
      CrtcState->dsc_id,
      dsc_sink_cap->slice_width,
      dsc_sink_cap->slice_height,
      CrtcState->dsc_slice_num
      ));
  }

  DclkRate               = Vop2CalcCruConfig (DisplayState, &DclkCoreDiv, &DclkOutDiv, &IfPixclkDiv, &IfDclkDiv);
  CrtcState->DclkCoreDiv = DclkCoreDiv;
  CrtcState->DclkOutDiv  = DclkOutDiv;

  if (OutputIf & VOP_OUTPUT_IF_MIPI0) {
    /*
     * RK3576: MIPI DSI has its own interface register, RK3576_MIPI0_IF_CTRL,
     * with the layout of RK3576_HDMI0_IF_CTRL below.  The RK3588 code that
     * stood here wrote RK3568_DSP_IF_EN (0x28) and the VP's MIPI_CTRL, which
     * on RK3576 are other registers (0x28 is SYS_PORT_CTRL_IMD).
     *
     * Reference: the vendor 6.1 kernel driving the TaishanPi 3M's 800x1280
     * panel from VP2 reads MIPI0_IF_CTRL = 0x8010003b: CFG_DONE_IMD, PCLK_DIV
     * (set for a port with pixel rate 1, which VP2 is and VP0 is not),
     * PIN_POL 3, MUX 2, CLK_OUT_EN, EN.  The same without PCLK_DIV and with
     * the port number in MUX is written here.
     *
     * The pixel clock comes from the CRU, not from a PHY as with HDMI:
     * DCLK_VPx_SRC = CPLL / n (CLKSEL_CON145..147: mux [10:8], 1 = CPLL;
     * divider [7:0]), and DCLK_VPx takes it when its bit in CLKSEL_CON147
     * [11 + port] is 0.  Linux has CPLL / 15 = 66.67 MHz for the panel's
     * 71 MHz mode (it rounds down); do the same.
     */
    {
      UINT32  IfCtrl;
      UINT32  Vp      = CrtcState->CrtcID;
      UINT32  ClkKhz  = DisplayMode->CrtcClock ? DisplayMode->CrtcClock : DisplayMode->Clock;
      UINT32  Div;
      UINT32  SrcGate[3] = { 10, 11, 12 };            /* CLKGATE_CON61 */
      UINTN   Cru     = 0x27200000;

      if ((Vp > 2) || (ClkKhz == 0)) {
        return 0;
      }

      Div = (1000000 + ClkKhz - 1) / ClkKhz;          /* CPLL is 1000 MHz */
      if ((Div < 1) || (Div > 256)) {
        DEBUG ((DEBUG_ERROR, "VOP2: MIPI pixel clock %u kHz cannot be made from CPLL\n", ClkKhz));
        return 0;
      }

      /* DCLK_VPx_SRC: CPLL, divider Div */
      MmioWrite32 (Cru + 0x300 + (145 + Vp) * 4, (0x7FFU << 16) | (1U << 8) | (Div - 1));
      /* DCLK_VPx: take DCLK_VPx_SRC, not the HDMI PHY's pixel clock */
      MmioWrite32 (Cru + 0x300 + 147 * 4, (1U << (11 + Vp)) << 16);
      /* ungate DCLK_VPx_SRC (CON61 bits 10..12) and DCLK_VPx
         (VP0: CON61 bit 13, VP1: CON62 bit 0, VP2: CON62 bit 1) */
      MmioWrite32 (Cru + 0x800 + 61 * 4, (1U << SrcGate[Vp]) << 16);
      if (Vp == 0) {
        MmioWrite32 (Cru + 0x800 + 61 * 4, (1U << 13) << 16);
      } else {
        MmioWrite32 (Cru + 0x800 + 62 * 4, (1U << (Vp - 1)) << 16);
      }

      DEBUG ((
        DEBUG_INFO,
        "VOP2: MIPI0 on VP%u, dclk = CPLL/%u = %u kHz (mode %u kHz)\n",
        Vp,
        Div,
        1000000 / Div,
        ClkKhz
        ));

      IfCtrl  = (1U << RK3576_DSP_IF_EN_BIT) | (1U << RK3576_DSP_IF_CLK_OUT_EN_BIT);
      IfCtrl |= (1U << RK3576_DSP_IF_CFG_DONE_IMD_BIT);
      IfCtrl |= ((Vp & RK3576_DSP_IF_MUX_MASK) << RK3576_DSP_IF_MUX_SHIFT);
      IfCtrl |= (3U << RK3576_DSP_IF_DCLK_DIV_SHIFT);  /* PIN_POL as Linux has it */
      if (Vp == 2) {
        IfCtrl |= (1U << RK3576_DSP_IF_PCLK_DIV_BIT);
      }

      MmioWrite32 (Vop2->BaseAddress + RK3576_MIPI0_IF_CTRL, IfCtrl);
      DEBUG ((DEBUG_INFO, "VOP2: MIPI0_IF_CTRL = 0x%08x\n", IfCtrl));

      /*
       * Port clock dividers, as mainline's rk3576_set_intf_mux() has them
       * for anything that is not YUV420: the clock coming in is the pixel
       * clock, dclk_out is not divided, and dclk_core is divided by two on
       * a port that handles two pixels per clock (VP0) and not at all on
       * VP1 and VP2.  Vop2CalcCruConfig() above is RK3588 arithmetic: it
       * asked for twice the pixel clock and /4 on both, which with the
       * clock really supplied here leaves the port at a quarter of its rate.
       * (The vendor kernel on VP2 reads VP2_CLK_CTRL = 0.)
       */
      DclkCoreDiv            = (Vp == 0) ? 1 : 0;
      DclkOutDiv             = 0;
      CrtcState->DclkCoreDiv = DclkCoreDiv;
      CrtcState->DclkOutDiv  = DclkOutDiv;
      DEBUG ((DEBUG_INFO, "VOP2: VP%u_CLK_CTRL core div %u, out div %u\n", Vp, DclkCoreDiv, DclkOutDiv));
    }
  }

  if (OutputIf & VOP_OUTPUT_IF_MIPI1) {
    if (CrtcState->CrtcID == 2) {
      Val = 0;
    } else if (CrtcState->CrtcID == 3) {
      Val = 1;
    } else {
      Val = 3; /*VP1*/
    }

    if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_MIPI_DS_MODE) {
      Vop2MaskWrite (
        Vop2->BaseAddress,
        RK3568_DSP_IF_CTRL,
        EN_MASK,
        RK3588_MIPI_DSI1_MODE_SEL_SHIFT,
        1,
        FALSE
        );
    }

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      EN_MASK,
      RK3588_MIPI1_EN_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      IF_MUX_MASK,
      MIPI1_MUX_SHIFT,
      Val,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_CTRL,
      3,
      MIPI1_PIXCLK_DIV_SHIFT,
      IfPixclkDiv,
      FALSE
      );

    if (ConnectorState->hold_mode) {
      Vop2MaskWrite (
        Vop2->BaseAddress,
        RK3568_VP0_MIPI_CTRL + VPOffset,
        EN_MASK,
        EDPI_TE_EN,
        TRUE,
        FALSE
        );
      Vop2MaskWrite (
        Vop2->BaseAddress,
        RK3568_VP0_MIPI_CTRL + VPOffset,
        EN_MASK,
        EDPI_WMS_HOLD_EN,
        1,
        FALSE
        );
    }
  }

  if (OutputIf & VOP_OUTPUT_IF_EDP0) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      EN_MASK,
      RK3588_EDP0_EN_SHIFT,
      1,
      FALSE
      );
    /* temp eDP0 fixed vp2 */
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      IF_MUX_MASK,
      RK3588_HDMI_EDP0_MUX_SHIFT,
      CrtcState->CrtcID,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_CTRL,
      0x3,
      HDMI_EDP0_DCLK_DIV_SHIFT,
      IfDclkDiv,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_CTRL,
      0x3,
      HDMI_EDP0_PIXCLK_DIV_SHIFT,
      IfPixclkDiv,
      FALSE
      );
    Vop2GrfWrite (
      RK3588_VOP_GRF_BASE,
      RK3588_GRF_VOP_CON2,
      EN_MASK,
      RK3588_GRF_EDP0_ENABLE_SHIFT,
      1
      );
  }

  if (OutputIf & VOP_OUTPUT_IF_EDP1) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      EN_MASK,
      RK3588_EDP1_EN_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      IF_MUX_MASK,
      RK3588_HDMI_EDP1_MUX_SHIFT,
      CrtcState->CrtcID,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_CTRL,
      0x3,
      HDMI_EDP1_DCLK_DIV_SHIFT,
      IfDclkDiv,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_CTRL,
      0x3,
      HDMI_EDP1_PIXCLK_DIV_SHIFT,
      IfPixclkDiv,
      FALSE
      );
    Vop2GrfWrite (
      RK3588_VOP_GRF_BASE,
      RK3588_GRF_VOP_CON2,
      EN_MASK,
      RK3588_GRF_EDP1_ENABLE_SHIFT,
      1
      );
  }

  if (OutputIf & VOP_OUTPUT_IF_HDMI0) {
    /*
     * RK3576: program a single per-port IF_CTRL register. There is no
     * vop_grf / vo1_grf to write: sync polarity, mux, dividers and
     * enable all live in this 32-bit register. Mirrors mainline
     * rk3576_set_intf_mux() for the EP_HDMI0 case.
     */
    {
      UINT32  IfCtrl;

      VOP2_TRACE ("IF_CTRL[HDMI0]: ENTRY VP=%u pin_pol_val=0x%x (want 3 for +H+V) IfDclkDiv=%u IfPixclkDiv=%u\n",
                  CrtcState->CrtcID, Val, IfDclkDiv, IfPixclkDiv);
 #if RK_VOP2_DIAG_READS
      {
        UINT32  PreVal = MmioRead32 (Vop2->BaseAddress + RK3576_HDMI0_IF_CTRL);
        VOP2_TRACE ("IF_CTRL[HDMI0]: pre  HDMI0_IF_CTRL@0x%x = 0x%08x\n",
                    RK3576_HDMI0_IF_CTRL, PreVal);
      }
 #endif

      IfCtrl  = (1U << RK3576_DSP_IF_EN_BIT) | (1U << RK3576_DSP_IF_CLK_OUT_EN_BIT);
      /* CFG_DONE_IMD must be set for the IF_CTRL update to latch immediately
       * (mainline rk3576_set_intf_mux unconditionally ORs this bit). */
      IfCtrl |= (1U << RK3576_DSP_IF_CFG_DONE_IMD_BIT);
      IfCtrl |= ((CrtcState->CrtcID & RK3576_DSP_IF_MUX_MASK) << RK3576_DSP_IF_MUX_SHIFT);
      /*
       * PIN_POL bits[6:4] (RK3576_IF_PIN_POL, mask=0x7, shift=4):
       *   bit4 (HSYNC_POSITIVE) = 1 → VOP2 outputs positive H-sync
       *   bit5 (VSYNC_POSITIVE) = 1 → VOP2 outputs positive V-sync
       *
       * U-Boot rockchip_vop2.c (actual source, rk3576_set_intf_mux):
       *   val = (NHSYNC) ? 0 : BIT(HSYNC_POSITIVE);
       *   val |= (NVSYNC) ? 0 : BIT(VSYNC_POSITIVE);
       *   vop2_mask_write(RK3576_HDMI0_IF_CTRL, 0x7, 4, val, false);
       *
       * For 2560x1440@60Hz +H+V (NHSYNC=0, NVSYNC=0):
       *   Val = BIT(0)|BIT(1) = 3 → bits[5:4]=0x30 → IF_CTRL=0x80000033
       *
       * Previous code had HDMI logic inverted vs. U-Boot (set BIT only when
       * NHSYNC was set, opposite of U-Boot), giving Val=0 → 0x80000003.
       * That caused VOP2 to output wrong-polarity sync → VID_IF_STATUS=0
       * and monitor never asserted HPD.
       */
      IfCtrl |= ((Val & RK3576_DSP_IF_DCLK_DIV_MASK) << RK3576_DSP_IF_DCLK_DIV_SHIFT);
      /*
       * PCLK_DIV semantics differ from RK3588: mainline only sets this bit when
       * port_pix_rate == 1 (single-pixel-per-cycle ports). VP0 on RK3576 has
       * pixel_rate == 2 so PCLK_DIV stays 0. The legacy IfPixclkDiv variable
       * encodes RK3588 divider values (0..3) and must NOT be used here.
       * DCLK_SEL_OUT is only set for YUV420 output; not yet handled.
       */

      VOP2_TRACE ("IF_CTRL[HDMI0]: write 0x%08x  (EN|CLKOUT|CFG_DONE_IMD|MUX=%u|PIN_POL=0x%x)\n",
                  IfCtrl, CrtcState->CrtcID, Val);
      MmioWrite32 (Vop2->BaseAddress + RK3576_HDMI0_IF_CTRL, IfCtrl);
 #if RK_VOP2_DIAG_READS
      VOP2_TRACE ("IF_CTRL[HDMI0]: post HDMI0_IF_CTRL@0x%x = 0x%08x\n",
                  RK3576_HDMI0_IF_CTRL,
                  MmioRead32 (Vop2->BaseAddress + RK3576_HDMI0_IF_CTRL));
 #endif
      VOP2_DUMP_REG ("VP0_DSP_CTRL        ", Vop2->BaseAddress + RK3568_VP0_DSP_CTRL);
      VOP2_DUMP_REG ("VP0_CLK_CTRL        ", Vop2->BaseAddress + RK3588_VP0_CLK_CTRL);
      VOP2_DUMP_REG ("REG_CFG_DONE        ", Vop2->BaseAddress + RK3568_REG_CFG_DONE);
    }
  }

  if (OutputIf & VOP_OUTPUT_IF_HDMI1) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      EN_MASK,
      RK3588_HDMI1_EN_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      IF_MUX_MASK,
      RK3588_HDMI_EDP1_MUX_SHIFT,
      CrtcState->CrtcID,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_CTRL,
      0x3,
      HDMI_EDP1_DCLK_DIV_SHIFT,
      IfDclkDiv,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_CTRL,
      0x3,
      HDMI_EDP1_PIXCLK_DIV_SHIFT,
      IfPixclkDiv,
      FALSE
      );
    Vop2GrfWrite (
      RK3588_VOP_GRF_BASE,
      RK3588_GRF_VOP_CON2,
      EN_MASK,
      RK3588_GRF_HDMITX1_ENABLE_SHIFT,
      1
      );
    Vop2GrfWrite (
      RK3588_VO1_GRF_BASE,
      RK3588_GRF_VO1_CON0,
      HDMI_SYNC_POL_MASK,
      HDMI1_SYNC_POL_SHIFT,
      Val
      );
  }

  if ((OutputIf & VOP_OUTPUT_IF_DP0) && (Vop2->Version == VOP_VERSION_RK3576)) {
    /*
     * RK3576 DP0 (USB-C DisplayPort Alt Mode, UsbcDpDisplayDxe): its own
     * interface register, RK3576_DP0_IF_CTRL (0x18C), with the layout of
     * HDMI0_IF_CTRL and MIPI0_IF_CTRL.  Mainline rk3576_set_intf_mux() for
     * ROCKCHIP_VOP2_EP_DP0 with RGB output: CFG_DONE_IMD, PIN_POL from the
     * sync flags, MUX = the port, CLK_OUT_EN, EN, PCLK_DIV only on a port
     * with pixel rate 1 (VP1, VP2), DCLK_SEL_OUT clear; VP_CLK_CTRL core
     * div 1 on VP0 (two pixels per clock: dclk_in = pixel clock >
     * dclk_core = pixel clock / 2), 0 on VP1/VP2; out div 0.
     *
     * The pixel clock comes from the CRU as for DSI (the HDMI PHY's PLL is
     * not running for DP): DCLK_VPx_SRC (CLKSEL_CON145 + x, mux [10:8]
     * gpll 0 / cpll 1, divider [7:0] + 1, clk-rk3576.c
     * gpll_cpll_vpll_bpll_lpll_p), DCLK_VPx from it (CLKSEL_CON147 bit
     * 11 + x = 0).  VPLL is left alone (nothing here programs it); of GPLL
     * 1188 MHz and CPLL 1000 MHz the divider nearest the mode's clock is
     * used.  148.5 MHz (1080p60) is GPLL / 8 exactly, 74.25 MHz GPLL / 16,
     * 297 MHz GPLL / 4.  The DP controller sends the stream at the link
     * rate and measures the pixel clock for its MSA, so an inexact clock
     * moves the refresh rate (2560x1440 CVT-RB at 241.5 MHz becomes GPLL / 5
     * = 237.6 MHz, 59.0 Hz) and nothing else.
     */
    {
      STATIC CONST UINT32  PllKhz[2]  = { 1188000, 1000000 };   /* mux 0 gpll, 1 cpll */
      STATIC CONST CHAR8   *PllName[2] = { "GPLL", "CPLL" };
      UINT32               SrcGate[3]  = { 10, 11, 12 };        /* CLKGATE_CON61 */
      UINTN                Cru         = 0x27200000;
      UINT32               Vp          = CrtcState->CrtcID;
      UINT32               ClkKhz      = DisplayMode->CrtcClock ? DisplayMode->CrtcClock : DisplayMode->Clock;
      UINT32               Best        = 0;
      UINT32               BestDiv     = 0;
      UINT32               BestErr     = MAX_UINT32;
      UINT32               Pll;
      UINT32               Div;
      UINT32               Err;
      UINT32               IfCtrl;

      if ((Vp > 2) || (ClkKhz == 0)) {
        return 0;
      }

      for (Pll = 0; Pll < 2; Pll++) {
        Div = (PllKhz[Pll] + ClkKhz / 2) / ClkKhz;
        if (Div < 1) {
          Div = 1;
        } else if (Div > 256) {
          Div = 256;
        }

        Err = (PllKhz[Pll] / Div > ClkKhz) ? (PllKhz[Pll] / Div - ClkKhz) : (ClkKhz - PllKhz[Pll] / Div);
        if (Err < BestErr) {
          Best    = Pll;
          BestDiv = Div;
          BestErr = Err;
        }
      }

      /* DCLK_VPx_SRC: mux [10:8], divider [7:0] (mask 0x7FF, HIWORD) */
      MmioWrite32 (Cru + 0x300 + (145 + Vp) * 4, (0x7FFU << 16) | (Best << 8) | (BestDiv - 1));
      /* DCLK_VPx: take DCLK_VPx_SRC, not the HDMI PHY's pixel clock */
      MmioWrite32 (Cru + 0x300 + 147 * 4, (1U << (11 + Vp)) << 16);
      /* ungate DCLK_VPx_SRC (CON61 bits 10..12) and DCLK_VPx
         (VP0: CON61 bit 13, VP1: CON62 bit 0, VP2: CON62 bit 1) */
      MmioWrite32 (Cru + 0x800 + 61 * 4, (1U << SrcGate[Vp]) << 16);
      if (Vp == 0) {
        MmioWrite32 (Cru + 0x800 + 61 * 4, (1U << 13) << 16);
      } else {
        MmioWrite32 (Cru + 0x800 + 62 * 4, (1U << (Vp - 1)) << 16);
      }

      IfCtrl  = (1U << RK3576_DSP_IF_EN_BIT) | (1U << RK3576_DSP_IF_CLK_OUT_EN_BIT);
      IfCtrl |= (1U << RK3576_DSP_IF_CFG_DONE_IMD_BIT);
      IfCtrl |= ((Vp & RK3576_DSP_IF_MUX_MASK) << RK3576_DSP_IF_MUX_SHIFT);
      IfCtrl |= ((Val & RK3576_DSP_IF_DCLK_DIV_MASK) << RK3576_DSP_IF_DCLK_DIV_SHIFT);  /* PIN_POL [5:4] */
      if (Vp != 0) {
        IfCtrl |= (1U << RK3576_DSP_IF_PCLK_DIV_BIT);
      }

      MmioWrite32 (Vop2->BaseAddress + RK3576_DP0_IF_CTRL, IfCtrl);

      DclkCoreDiv            = (Vp == 0) ? 1 : 0;
      DclkOutDiv             = 0;
      CrtcState->DclkCoreDiv = DclkCoreDiv;
      CrtcState->DclkOutDiv  = DclkOutDiv;
      DclkRate               = PllKhz[Best] / BestDiv;

      DEBUG ((
        DEBUG_INFO,
        "VOP2: DP0 on VP%u, dclk = %a/%u = %u kHz (mode %u kHz), DP0_IF_CTRL 0x%08x, core div %u\n",
        Vp,
        PllName[Best],
        BestDiv,
        DclkRate,
        ClkKhz,
        IfCtrl,
        DclkCoreDiv
        ));
    }
  } else if (OutputIf & VOP_OUTPUT_IF_DP0) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      EN_MASK,
      RK3588_DP0_EN_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      IF_MUX_MASK,
      RK3588_DP0_MUX_SHIFT,
      CrtcState->CrtcID,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_POL,
      RK3588_IF_PIN_POL_MASK,
      RK3588_DP0_PIN_POL_SHIFT,
      Val,
      FALSE
      );
  }

  if (OutputIf & VOP_OUTPUT_IF_DP1) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      EN_MASK,
      RK3588_DP1_EN_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_EN,
      IF_MUX_MASK,
      RK3588_DP1_MUX_SHIFT,
      CrtcState->CrtcID,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_DSP_IF_POL,
      RK3588_IF_PIN_POL_MASK,
      RK3588_DP1_PIN_POL_SHIFT,
      Val,
      FALSE
      );
  }

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_VP0_CLK_CTRL + VPOffset,
    0x3,
    DCLK_CORE_DIV_SHIFT,
    DclkCoreDiv,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_VP0_CLK_CTRL + VPOffset,
    0x3,
    DCLK_OUT_DIV_SHIFT,
    DclkOutDiv,
    FALSE
    );

  return DclkRate;
}

STATIC
BOOLEAN
IsUVSwap (
  IN UINT32  BusFormat,
  IN UINT32  OutputMode
  )
{
  /*
   * FIXME:
   *
   * There is no media type for YUV444 output,
   * so when out_mode is AAAA or P888, assume output is YUV444 on
   * yuv format.
   *
   * From H/W testing, YUV444 mode need a rb swap.
   */
  if (((BusFormat == MEDIA_BUS_FMT_YUV8_1X24) ||
       (BusFormat == MEDIA_BUS_FMT_YUV10_1X30)) &&
      ((OutputMode == ROCKCHIP_OUT_MODE_AAAA) ||
       (OutputMode == ROCKCHIP_OUT_MODE_P888)))
  {
    return TRUE;
  } else {
    return FALSE;
  }
}

STATIC
BOOLEAN
IsYUVOutput (
  IN UINT32  BusFormat
  )
{
  switch (BusFormat) {
    case MEDIA_BUS_FMT_YUV8_1X24:
    case MEDIA_BUS_FMT_YUV10_1X30:
    case MEDIA_BUS_FMT_UYYVYY8_0_5X24:
    case MEDIA_BUS_FMT_UYYVYY10_0_5X30:
    case MEDIA_BUS_FMT_YUYV8_2X8:
    case MEDIA_BUS_FMT_YVYU8_2X8:
    case MEDIA_BUS_FMT_UYVY8_2X8:
    case MEDIA_BUS_FMT_VYUY8_2X8:
    case MEDIA_BUS_FMT_YUYV8_1X16:
    case MEDIA_BUS_FMT_YVYU8_1X16:
    case MEDIA_BUS_FMT_UYVY8_1X16:
    case MEDIA_BUS_FMT_VYUY8_1X16:
      return TRUE;
    default:
      return FALSE;
  }
}

INLINE
UINT32
Vop2ConvertCSCMode (
  IN UINT32  CSCMode
  )
{
  switch (CSCMode) {
    case V4L2_COLORSPACE_SMPTE170M:
    case V4L2_COLORSPACE_470_SYSTEM_M:
    case V4L2_COLORSPACE_470_SYSTEM_BG:
      return CSC_BT601L;
    case V4L2_COLORSPACE_REC709:
    case V4L2_COLORSPACE_SMPTE240M:
    case V4L2_COLORSPACE_DEFAULT:
      return CSC_BT709L;
    case V4L2_COLORSPACE_JPEG:
      return CSC_BT601F;
    case V4L2_COLORSPACE_BT2020:
      return CSC_BT2020;
    default:
      return CSC_BT709L;
  }
}

INLINE
INT32
Interpolate (
  IN INT32  X1,
  IN INT32  Y1,
  IN INT32  X2,
  IN INT32  Y2,
  IN INT32  X
  )
{
  return Y1 + (Y2 - Y1) * (X - X1) / (X2 - X1);
}

INLINE
INT32
__Fixp_Sin32 (
  IN UINT32  Degrees
  )
{
  INT32    Ret;
  BOOLEAN  Negative = FALSE;

  if (Degrees > 180) {
    Negative = TRUE;
    Degrees -= 180;
  }

  if (Degrees > 90) {
    Degrees = 180 - Degrees;
  }

  Ret = mSinTable[Degrees];

  return Negative ? -Ret : Ret;
}

INLINE
INT32
FixpSin32 (
  IN UINT32  Degrees
  )
{
  Degrees = (Degrees % 360 + 360) % 360;

  return __Fixp_Sin32 (Degrees);
}

#define FixpCos32(v)  FixpSin32((v) + 90)
#define FixpSin16(v)  (FixpSin32(v) >> 16)
#define FixpCos16(v)  (FixpCos32(v) >> 16)

STATIC
VOID
Vop2TVConfigUpdate (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2           *Vop2
  )
{
  CONNECTOR_STATE  *ConnectorState = &DisplayState->ConnectorState;
  CRTC_STATE       *CrtcState      = &DisplayState->CrtcState;
  BASE_BCSH_INFO   *BCSHInfo;
  UINT32           Brightness, Contrast, Saturation, Hue, SinHue, CosHue;
  BOOLEAN          BCSHEnable = FALSE;
  BOOLEAN          R2YEnable  = FALSE;
  BOOLEAN          Y2REnable  = FALSE;
  UINT32           VPOffset   = CrtcState->CrtcID * 0x100;
  UINT32           PostCSCMode;

  /* base2_disp_info --- todo */
  if (!ConnectorState->DispInfo) {
    return;
  }

  BCSHInfo = &ConnectorState->DispInfo->BCSHInfo;
  if (!BCSHInfo) {
    return;
  }

  if ((BCSHInfo->Brightness != 50) ||
      (BCSHInfo->Contrast != 50) ||
      (BCSHInfo->Saturation != 50) ||
      (BCSHInfo->Hue != 50))
  {
    BCSHEnable = TRUE;
  }

  if (BCSHEnable) {
    if (!CrtcState->YUVOverlay) {
      R2YEnable = TRUE;
    }

    if (!IsYUVOutput (ConnectorState->BusFormat)) {
      Y2REnable = TRUE;
    }
  } else {
    if (!CrtcState->YUVOverlay && IsYUVOutput (ConnectorState->BusFormat)) {
      R2YEnable = TRUE;
    }

    if (CrtcState->YUVOverlay && !IsYUVOutput (ConnectorState->BusFormat)) {
      Y2REnable = TRUE;
    }
  }

  PostCSCMode = Vop2ConvertCSCMode (ConnectorState->ColorSpace);

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_CTRL + VPOffset,
    BCSH_CTRL_R2Y_MASK,
    BCSH_CTRL_R2Y_SHIFT,
    R2YEnable,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_CTRL + VPOffset,
    BCSH_CTRL_Y2R_MASK,
    BCSH_CTRL_Y2R_SHIFT,
    Y2REnable,
    FALSE
    );

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_CTRL + VPOffset,
    BCSH_CTRL_R2Y_CSC_MODE_MASK,
    BCSH_CTRL_R2Y_CSC_MODE_SHIFT,
    PostCSCMode,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_CTRL + VPOffset,
    BCSH_CTRL_Y2R_CSC_MODE_MASK,
    BCSH_CTRL_Y2R_CSC_MODE_SHIFT,
    PostCSCMode,
    FALSE
    );
  if (!BCSHEnable) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_BCSH_COLOR + VPOffset,
      BCSH_EN_MASK,
      BCSH_EN_SHIFT,
      0,
      FALSE
      );
    return;
  }

  if (CrtcState->Feature & VOP_FEATURE_OUTPUT_10BIT) {
    Brightness = Interpolate (0, -128, 100, 127, BCSHInfo->Brightness);
  } else {
    Brightness = Interpolate (0, -32, 100, 31, BCSHInfo->Brightness);
  }

  Contrast   = Interpolate (0, 0, 100, 511, BCSHInfo->Contrast);
  Saturation = Interpolate (0, 0, 100, 511, BCSHInfo->Saturation);
  Hue        = Interpolate (0, -30, 100, 30, BCSHInfo->Hue);

  /*
   *  a:[-30~0):
   *    sin_hue = 0x100 - sin(a)*256;
   *    cos_hue = cos(a)*256;
   *  a:[0~30]
   *    sin_hue = sin(a)*256;
   *    cos_hue = cos(a)*256;
   */
  SinHue = FixpSin32 (Hue) >> 23;
  CosHue = FixpCos32 (Hue) >> 23;

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_BCS + VPOffset,
    BCSH_BRIGHTNESS_MASK,
    BCSH_BRIGHTNESS_SHIFT,
    Brightness,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_BCS + VPOffset,
    BCSH_CONTRAST_MASK,
    BCSH_CONTRAST_SHIFT,
    Contrast,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_BCS + VPOffset,
    BCSH_SATURATION_MASK,
    BCSH_SATURATION_SHIFT,
    Saturation,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_H + VPOffset,
    BCSH_SIN_HUE_MASK,
    BCSH_SIN_HUE_SHIFT,
    SinHue,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_H + VPOffset,
    BCSH_COS_HUE_MASK,
    BCSH_COS_HUE_SHIFT,
    CosHue,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_BCS + VPOffset,
    BCSH_OUT_MODE_MASK,
    BCSH_OUT_MODE_SHIFT,
    BCSH_OUT_MODE_NORMAL_VIDEO,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_BCSH_COLOR + VPOffset,
    BCSH_EN_MASK,
    BCSH_EN_SHIFT,
    1,
    FALSE
    );
}

INLINE
UINT16
SclCalScale2 (
  IN  INT32  Src,
  IN  INT32  Dst
  )
{
  return ((Src - 1) << 12) / (Dst - 1);
}

STATIC
VOID
Vop2PostConfig (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2           *Vop2
  )
{
  CONNECTOR_STATE         *ConnectorState = &DisplayState->ConnectorState;
  CRTC_STATE              *CrtcState      = &DisplayState->CrtcState;
  ROCKCHIP_CRTC_PROTOCOL  *Crtc           = (ROCKCHIP_CRTC_PROTOCOL *)CrtcState->Crtc;
  DRM_DISPLAY_MODE        *Mode           = &ConnectorState->DisplayMode;
  UINT32                  VPOffset        = CrtcState->CrtcID * 0x100;
  UINT16                  HDisplay        = Mode->CrtcHDisplay;
  UINT16                  HActStart       = Mode->CrtcHTotal - Mode->CrtcHSyncStart;
  UINT16                  VDisplay        = Mode->CrtcVDisplay;
  UINT16                  VTotal          = Mode->CrtcVTotal;
  UINT16                  VActStart       = Mode->CrtcVTotal - Mode->CrtcVSyncStart;
  UINT16  HActEnd, VActEnd;
  UINT32  Val;
  UINT32  BgOvlDly, BgDly, PreScanDly;
  UINT16  HSyncLen = Mode->CrtcHSyncEnd - Mode->CrtcHSyncStart;
  UINT32  LeftMargin, RightMargin, TopMargin, BottomMargin;
  UINT16  HSize, VSize;

  /*
   * Overscan margin of 100 = full display (no crop); 0 = degenerate (all cropped).
   * Default to 100 when unset to produce a pass-through post-scaler config.
   */
  LeftMargin   = ConnectorState->OverScan.LeftMargin   ? ConnectorState->OverScan.LeftMargin   : 100;
  RightMargin  = ConnectorState->OverScan.RightMargin  ? ConnectorState->OverScan.RightMargin  : 100;
  TopMargin    = ConnectorState->OverScan.TopMargin    ? ConnectorState->OverScan.TopMargin    : 100;
  BottomMargin = ConnectorState->OverScan.BottomMargin ? ConnectorState->OverScan.BottomMargin : 100;

  HSize = (UINT16)(HDisplay * (LeftMargin + RightMargin) / 200);
  VSize = (UINT16)(VDisplay * (TopMargin  + BottomMargin) / 200);

  HSize = ROUNDDOWN (HSize, 2);
  VSize = ROUNDDOWN (VSize, 2);

  HActStart += (UINT16)(HDisplay * (100 - LeftMargin) / 200);
  HActEnd    = HActStart + HSize;
  Val        = HActStart << 16;
  Val       |= HActEnd;
  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_POST_DSP_HACT_INFO + VPOffset, Val);

  VActStart += (UINT16)(VDisplay * (100 - TopMargin) / 200);
  VActEnd    = VActStart + VSize;
  Val        = VActStart << 16;
  Val       |= VActEnd;
  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_POST_DSP_VACT_INFO + VPOffset, Val);

  //
  // High half is the vertical factor, low half the horizontal one
  // (mainline vop2_post_config, rockchip_drm_vop2.c:1721-1723).  Both halves
  // held the vertical factor here, which is inert only while HDisplay ==
  // HSize, i.e. until someone sets a left/right margin or an overscan.
  //
  Val  = SclCalScale2 (VDisplay, VSize) << 16;
  Val |= SclCalScale2 (HDisplay, HSize);
  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_POST_SCL_FACTOR_YRGB + VPOffset, Val);

  #define POST_HORIZONTAL_SCALEDOWN_EN(x)  ((x) << 0)
  #define POST_VERTICAL_SCALEDOWN_EN(x)    ((x) << 1)
  Vop2Writel (
    Vop2->BaseAddress,
    RK3568_VP0_POST_SCL_CTRL + VPOffset,
    POST_HORIZONTAL_SCALEDOWN_EN (HDisplay != HSize) |
    POST_VERTICAL_SCALEDOWN_EN (VDisplay != VSize)
    );

  if (Mode->Flags & DRM_MODE_FLAG_INTERLACE) {
    UINT16  VActStartF1 = VTotal + VActStart + 1;
    UINT16  VActEndF1   = VActStartF1 + VDisplay;

    Val = VActStartF1 << 16 | VActEndF1;
    Vop2Writel (Vop2->BaseAddress, RK3568_VP0_POST_DSP_VACT_INFO_F1 + VPOffset, Val);
  }

  //
  // BG_DLY and PRE_SCAN_HTIMING are a matched pair: PRE_SCAN_HTIMING[28:16]
  // says how many dclks before active video the window's line prefetch
  // starts, and BG_DLY delays the mixer background by the same amount so the
  // composited line and the timing generator's active window line up.  They
  // have to come from one number.
  //
  if (Vop2->Version == VOP_VERSION_RK3576) {
    //
    // RK3576 derives that number differently and keeps it somewhere else.
    //
    // The value is a fixed per-VP pipeline depth (the sum of the window,
    // layer-mix and HDR-mix delays), not RK3588's "max delay minus the
    // port-mux depth".  mainline rk3576_vop2_setup_bg_dly()
    // (rockchip_vop2_reg.c:2466) sums pre_scan_max_dly[] from
    // rk3576_vop_video_ports[] (:770): VP0 = 10 + 8 + 2 = 20,
    // VP1 = 10 + 6 + 0 = 16, VP2 = 10 + 6 + 0 = 16.
    //
    // The register moved too.  RK3576 gives each VP its own overlay block, so
    // BG_MIX_CTRL is 0x670 + vp * 0x100 (rockchip_drm_vop2.h:481).  The
    // address this code used, 0x6E0 + vp * 4, is RK3568/RK3588's packed
    // layout; on RK3576 it lands inside VP0's mixer area for VP0 and on VP1's
    // overlay block for the others.
    //
    // Net effect before this change: we wrote 38 into the pre-scan
    // calculation instead of 20, and RK3576's real BG_DLY was left at reset.
    //
    STATIC CONST UINT8  Rk3576BgDly[] = { 20, 16, 16 };

    BgDly = Rk3576BgDly[CrtcState->CrtcID];

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3576_OVL_BG_MIX_CTRL + CrtcState->CrtcID * RK3576_OVL_VP_OFFSET,
      BG_MIX_CTRL_MASK,
      BG_MIX_CTRL_SHIFT,
      BgDly,
      FALSE
      );
  } else {
    BgOvlDly = Crtc->Vps[CrtcState->CrtcID].BgOvlDly;
    BgDly    = Vop2->Data->VpData[CrtcState->CrtcID].PreScanMaxDly;
    BgDly   -= BgOvlDly;

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_BG_MIX_CTRL + CrtcState->CrtcID * 4,
      BG_MIX_CTRL_MASK,
      BG_MIX_CTRL_SHIFT,
      BgDly,
      FALSE
      );
  }

  //
  // The vendor BSP applies this clamp on RK3576 as well as RK3588
  // (rockchip_drm_vop2.c:9694): "pre_scan_hblank minimum value is 8,
  // otherwise the win reset signal will lead to first line data be zero".
  // It does not bite at 1080p (hsync is 44) but the reason it exists is not
  // RK3588-specific.
  //
  if (HSyncLen < 8) {
    HSyncLen = 8;
  }

  PreScanDly = BgDly + (HDisplay >> 1) - 1;
  PreScanDly = (PreScanDly << 16) | HSyncLen;
  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_PRE_SCAN_HTIMING + VPOffset, PreScanDly);
}

STATIC
INT32
Vop2WaitPowerDomainOn (
  OUT VOP2                    *Vop2,
  OUT VOP2_POWER_DOMAIN_DATA  *PdData
  )
{
  UINT32   Val      = 0;
  BOOLEAN  IsBisrEn = FALSE;

  if (IsBisrEn) {
    return readl_poll_timeout (
             Vop2->SysPmu + RK3588_PMU_BISR_STATUS5,
             Val,
             ((Val >> PdData->PmuStatusShift) & 0x1),
             50 * 1000
             );
  } else {
    return readl_poll_timeout (
             Vop2->BaseAddress + RK3568_SYS_STATUS0,
             Val,
             !((Val >> PdData->PdStatusShift) & 0x1),
             50 * 1000
             );
  }
}

STATIC
EFI_STATUS
Vop2PowerDomainOn (
  OUT VOP2                    *Vop2,
  OUT VOP2_POWER_DOMAIN_DATA  *PdData
  )
{
  INT32  Ret = 0;

  if (!PdData) {
    return 0;
  }

  if (PdData->ParentPdData) {
    Ret = Vop2PowerDomainOn (Vop2, PdData->ParentPdData);
    if (Ret) {
      DEBUG ((DEBUG_ERROR, "can't open parent power domain\n"));
      return EFI_INVALID_PARAMETER;
    }
  }

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_SYS_PD_CTRL,
    EN_MASK,
    PdData->PdEnShift,
    0,
    FALSE
    );
  Ret = Vop2WaitPowerDomainOn (Vop2, PdData);
  if (Ret) {
    DEBUG ((DEBUG_ERROR, "wait vop2 power domain timeout\n"));
    return EFI_TIMEOUT;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
Vop2SetClk (
  IN UINT32  CrtcId,
  IN UINT64  Rate
  )
{
  /*
   * RK3576: Do NOT change CLKSEL_CON55 here. Switching VP0 DCLK to
   * hdmi0_pixclk (HDPTX PHY) before the PHY PLL is locked produces
   * DCLK = 0 Hz, preventing VOP2 vblanks and blocking REG_CFG_DONE
   * shadow commits.  The CLKSEL mux is written in DwHdmiQpSetup() after
   * HdptxRopllCmnConfig() confirms the PHY PLL is locked.
   */
  VOP2_TRACE ("SetClk: VP%u req=%lu Hz (CLKSEL not changed here; mux done post-PHY-lock)\n",
              CrtcId, Rate);
  return EFI_SUCCESS;
}

EFI_STATUS
Vop2PreInit (
  IN  ROCKCHIP_CRTC_PROTOCOL  *This,
  OUT DISPLAY_STATE           *DisplayState
  )
{
  CRTC_STATE  *CrtcState = &DisplayState->CrtcState;
  EFI_STATUS  PdStatus;

  VOP2_TRACE ("Vop2PreInit: ENTRY CrtcID=%u\n", CrtcState->CrtcID);

  if (!RockchipVop2) {
    //
    // Power the VOP and VO0 domains before anything reads or writes a VOP2,
    // HDMI or HDPTX register.  Nothing did this before: the shared
    // Vop2PowerDomainOn() below returns immediately when a SoC supplies no
    // PdData, and RK3576 supplies none, so the display ran on whatever state
    // U-Boot SPL left behind.  That is what made output intermittent.
    //
    // A failure here is reported but not fatal: on a boot where the SPL
    // already brought the domains up, the rest of bring-up still works, and
    // returning early would turn a working board into a dark one.
    //
    //
    // Before touching anything, say what state we inherited.
    //
    // This bug has resisted register inspection for weeks because everything
    // readable *inside* VOP2 looks identical on a boot that shows a picture
    // and one that does not, and VOP2's own registers cannot be read
    // speculatively here anyway (RK_VOP2_DIAG_READS is 0 for a reason).
    // Every address below is outside the VOP2 window: PMU status, CRU
    // mux/gate state, PMU1CRU resets, and the PHY reference-clock select.
    // They are what the SPL left us, which is the one thing that plausibly
    // differs between a good boot and a bad one.
    //
    // Collect this on a boot that produces a picture and one that does not,
    // and the difference, if there is one, is in these fourteen words.
    //
    DEBUG ((
      DEBUG_ERROR,
      "[RK3576-INHERIT] PMU pwr=%08x repair=%08x req=%08x ack=%08x idle=%08x\n",
      MmioRead32 (0x27380210), MmioRead32 (0x27380570), MmioRead32 (0x27380110),
      MmioRead32 (0x27380120), MmioRead32 (0x27380128)
      ));
    DEBUG ((
      DEBUG_ERROR,
      "[RK3576-INHERIT] CRU sel144=%08x sel145=%08x sel147=%08x sel149=%08x\n",
      MmioRead32 (0x27200540), MmioRead32 (0x27200544),
      MmioRead32 (0x2720054C), MmioRead32 (0x27200554)
      ));
    DEBUG ((
      DEBUG_ERROR,
      "[RK3576-INHERIT] CRU gate61=%08x gate63=%08x  PMU1CRU rst00=%08x rst01=%08x  PHYREF=%08x\n",
      MmioRead32 (0x272008F4), MmioRead32 (0x272008FC),
      MmioRead32 (0x27220A00), MmioRead32 (0x27220A04),
      MmioRead32 (0x26024018)
      ));

    PdStatus = Rk3576DisplayPowerDomainsOn ();
    if (EFI_ERROR (PdStatus)) {
      VOP2_TRACE ("Vop2PreInit: display power domains: %r (continuing)\n", PdStatus);
    }

    VOP2_TRACE ("Vop2PreInit: first-time init, allocating Vop2 ctx\n");
    RockchipVop2              = AllocatePool (sizeof (*RockchipVop2));
    RockchipVop2->BaseAddress = RK3588_VOP2_REG_BASE;
    //
    // RK3576 has no SYS_PMU window at the address the shared register header
    // carries (0xFD8D8000, which is RK3588's and is ordinary DRAM here), and
    // nothing on this SoC may dereference it; see Vop2WaitPowerDomainOn,
    // which skips the BISR path entirely.  Left as 0 so a future accidental
    // use faults at a recognisable address rather than silently writing DRAM.
    //
    RockchipVop2->SysPmu      = 0;
    RockchipVop2->Version     = mVop2RK3576.Version;
    RockchipVop2->Data        = &mVop2RK3576;
    VOP2_TRACE ("Vop2PreInit: SOC=RK3576 base=0x%x sys_pmu=0x%x version=0x%x\n",
                RockchipVop2->BaseAddress, RockchipVop2->SysPmu, RockchipVop2->Version);
    VOP2_TRACE ("Vop2PreInit: VOP2 register window snapshot\n");
    VOP2_DUMP_REG ("REG_CFG_DONE        ", RockchipVop2->BaseAddress + RK3568_REG_CFG_DONE);
    VOP2_DUMP_REG ("SYS_CTRL0           ", RockchipVop2->BaseAddress + 0x0008);
    VOP2_DUMP_REG ("VP0_DSP_CTRL        ", RockchipVop2->BaseAddress + RK3568_VP0_DSP_CTRL);
    VOP2_DUMP_REG ("VP0_CLK_CTRL        ", RockchipVop2->BaseAddress + RK3588_VP0_CLK_CTRL);
    VOP2_DUMP_REG ("HDMI0_IF_CTRL       ", RockchipVop2->BaseAddress + RK3576_HDMI0_IF_CTRL);
    RockchipVop2->GlobalInit  = FALSE;
    ZeroMem (RockchipVop2->VpPlaneMask, sizeof (VOP2_VP_PLANE_MASK) * VOP2_VP_MAX);
  }

  CrtcState->Private   = RockchipVop2;
  CrtcState->MaxOutput = RockchipVop2->Data->VpData[CrtcState->CrtcID].MaxOutput;
  CrtcState->Feature   = RockchipVop2->Data->VpData[CrtcState->CrtcID].Feature;

  VOP2_TRACE ("Vop2PreInit: VP%u max=%ux%u feature=0x%x\n",
              CrtcState->CrtcID,
              CrtcState->MaxOutput.Width, CrtcState->MaxOutput.Height,
              CrtcState->Feature);

  /* fix the plane mask about */
  Vop2GlobalInitial (DisplayState);

  VOP2_TRACE ("Vop2PreInit: EXIT\n");
  return EFI_SUCCESS;
}

#define OUTPUT_IF_IS_HDMI(x)  ((x) & (VOP_OUTPUT_IF_HDMI0 | VOP_OUTPUT_IF_HDMI1))
#define OUTPUT_IF_IS_DP(x)    ((x) & (VOP_OUTPUT_IF_DP0 | VOP_OUTPUT_IF_DP1))

STATIC
VOID
Vop2PostColorSwap (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2           *Vop2
  )
{
  CRTC_STATE       *CrtcState      = &DisplayState->CrtcState;
  CONNECTOR_STATE  *ConnectorState = &DisplayState->ConnectorState;
  UINT32           VPOffset        = CrtcState->CrtcID * 0x100;
  UINT32           OutputIf        = ConnectorState->OutputInterface;
  UINT32           DateSwap        = 0;

  if (IsUVSwap (ConnectorState->BusFormat, ConnectorState->OutputMode)) {
    DateSwap = DSP_RB_SWAP;
  }

  if ((Vop2->Version == VOP_VERSION_RK3588) &&
      (OUTPUT_IF_IS_HDMI (OutputIf) || OUTPUT_IF_IS_DP (OutputIf)) &&
      ((ConnectorState->BusFormat == MEDIA_BUS_FMT_YUV8_1X24) ||
       (ConnectorState->BusFormat == MEDIA_BUS_FMT_YUV10_1X30)))
  {
    DateSwap |= DSP_RG_SWAP;
  }

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_CTRL + VPOffset,
    DATA_SWAP_MASK,
    DATA_SWAP_SHIFT,
    DateSwap,
    FALSE
    );
}

STATIC
VOID
Vop2CalcDscCruCfg (
  OUT DISPLAY_STATE  *DisplayState,
  OUT UINT32         *dsc_txp_clk_div,
  OUT UINT32         *dsc_pxl_clk_div,
  OUT UINT32         *dsc_cds_clk_div,
  IN UINT64          dclk_rate
  )
{
  CRTC_STATE  *CrtcState = &DisplayState->CrtcState;

  *dsc_txp_clk_div = dclk_rate / CrtcState->dsc_txp_clk_rate;
  *dsc_pxl_clk_div = dclk_rate / CrtcState->dsc_pxl_clk_rate;
  *dsc_cds_clk_div = dclk_rate / CrtcState->dsc_cds_clk_rate;

  *dsc_txp_clk_div = LogCalculate (*dsc_txp_clk_div);
  *dsc_pxl_clk_div = LogCalculate (*dsc_pxl_clk_div);
  *dsc_cds_clk_div = LogCalculate (*dsc_cds_clk_div);
}

STATIC
VOID
Vop2LoadPps (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2           *Vop2,
  IN UINT8           dsc_id
  )
{
  CRTC_STATE                            *CrtcState = &DisplayState->CrtcState;
  struct drm_dsc_picture_parameter_set  *pps       = &CrtcState->pps;
  struct drm_dsc_picture_parameter_set  config_pps;
  const VOP2_DSC_DATA                   *dsc_data           = &Vop2->Data->DscData[dsc_id];
  UINT32                                *pps_val            = (UINT32 *)&config_pps;
  UINT32                                decoder_regs_offset = (dsc_id * 0x100);
  UINT32                                i                   = 0;

  memcpy (&config_pps, pps, sizeof (config_pps));

  if ((config_pps.pps_3 & 0xf) > dsc_data->max_linebuf_depth) {
    config_pps.pps_3 &= 0xf0;
    config_pps.pps_3 |= dsc_data->max_linebuf_depth;
    DEBUG ((
      DEBUG_INFO,
      "DSC%d max_linebuf_depth is: %d, current set value is: %d\n",
      dsc_id,
      dsc_data->max_linebuf_depth,
      config_pps.pps_3 & 0xf
      ));
  }

  for (i = 0; i < DSC_NUM_BUF_RANGES; i++) {
    config_pps.rc_range_parameters[i] =
      (pps->rc_range_parameters[i] >> 3 & 0x1f) |
      ((pps->rc_range_parameters[i] >> 14 & 0x3) << 5) |
      ((pps->rc_range_parameters[i] >> 0 & 0x7) << 7) |
      ((pps->rc_range_parameters[i] >> 8 & 0x3f) << 10);
  }

  for (i = 0; i < ROCKCHIP_DSC_PPS_SIZE_BYTE / 4; i++) {
    Vop2Writel (Vop2->BaseAddress, RK3588_DSC_8K_PPS0_3 + decoder_regs_offset + i * 4, *pps_val++);
  }
}

STATIC
VOID
Vop2DscEnable (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2           *Vop2,
  IN UINT8           dsc_id,
  IN UINT64          dclk_rate
  )
{
  CONNECTOR_STATE               *ConnectorState     = &DisplayState->ConnectorState;
  DRM_DISPLAY_MODE              *Mode               = &ConnectorState->DisplayMode;
  CRTC_STATE                    *CrtcState          = &DisplayState->CrtcState;
  struct rockchip_dsc_sink_cap  *dsc_sink_cap       = &CrtcState->dsc_sink_cap;
  const VOP2_DSC_DATA           *dsc_data           = &Vop2->Data->DscData[dsc_id];
  BOOLEAN                       mipi_ds_mode        = FALSE;
  UINT8                         dsc_interface_mode  = 0;
  UINT16                        hsync_len           = Mode->CrtcHSyncEnd - Mode->CrtcHSyncStart;
  UINT16                        hdisplay            = Mode->CrtcHDisplay;
  UINT16                        htotal              = Mode->CrtcHTotal;
  UINT16                        hact_st             = Mode->CrtcHTotal - Mode->CrtcHSyncStart;
  UINT16                        vdisplay            = Mode->CrtcVDisplay;
  UINT16                        vtotal              = Mode->CrtcVTotal;
  UINT16                        vsync_len           = Mode->CrtcVSyncEnd - Mode->CrtcVSyncStart;
  UINT16                        vact_st             = Mode->CrtcVTotal - Mode->CrtcVSyncStart;
  UINT16                        vact_end            = vact_st + vdisplay;
  UINT32                        ctrl_regs_offset    = (dsc_id * 0x30);
  UINT32                        decoder_regs_offset = (dsc_id * 0x100);
  UINT32                        dsc_txp_clk_div     = 0;
  UINT32                        dsc_pxl_clk_div     = 0;
  UINT32                        dsc_cds_clk_div     = 0;
  UINT32                        val                 = 0;

  if (!Vop2->Data->NrDscs) {
    DEBUG ((DEBUG_ERROR, "Unsupported DSC\n"));
    return;
  }

  if (CrtcState->dsc_slice_num > dsc_data->max_slice_num) {
    DEBUG ((
      DEBUG_INFO,
      "DSC%d supported max slice is: %d, current is: %d\n",
      dsc_data->id,
      dsc_data->max_slice_num,
      CrtcState->dsc_slice_num
      ));
  }

  if (dsc_data->PdData) {
    if (Vop2PowerDomainOn (Vop2, dsc_data->PdData)) {
      DEBUG ((DEBUG_ERROR, "open dsc%d pd fail\n", dsc_id));
    }
  }

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_INIT_DLY + ctrl_regs_offset,
    EN_MASK,
    SCAN_TIMING_PARA_IMD_EN_SHIFT,
    1,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    DSC_PORT_SEL_MASK,
    DSC_PORT_SEL_SHIFT,
    CrtcState->CrtcID,
    FALSE
    );
  if (ConnectorState->OutputInterface & (VOP_OUTPUT_IF_HDMI0 | VOP_OUTPUT_IF_HDMI1)) {
    dsc_interface_mode = VOP_DSC_IF_HDMI;
  } else {
    mipi_ds_mode = !!(ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_MIPI_DS_MODE);
    if (mipi_ds_mode) {
      dsc_interface_mode = VOP_DSC_IF_MIPI_DS_MODE;
    } else {
      dsc_interface_mode = VOP_DSC_IF_MIPI_VIDEO_MODE;
    }
  }

  if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
      DSC_MAN_MODE_MASK,
      DSC_MAN_MODE_SHIFT,
      0,
      FALSE
      );
  } else {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
      DSC_MAN_MODE_MASK,
      DSC_MAN_MODE_SHIFT,
      1,
      FALSE
      );
  }

  Vop2CalcDscCruCfg (DisplayState, &dsc_txp_clk_div, &dsc_pxl_clk_div, &dsc_cds_clk_div, dclk_rate);

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    DSC_INTERFACE_MODE_MASK,
    DSC_INTERFACE_MODE_SHIFT,
    dsc_interface_mode,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    DSC_PIXEL_NUM_MASK,
    DSC_PIXEL_NUM_SHIFT,
    CrtcState->dsc_pixel_num >> 1,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    DSC_TXP_CLK_DIV_MASK,
    DSC_TXP_CLK_DIV_SHIFT,
    dsc_txp_clk_div,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    DSC_PXL_CLK_DIV_MASK,
    DSC_PXL_CLK_DIV_SHIFT,
    dsc_pxl_clk_div,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    DSC_CDS_CLK_DIV_MASK,
    DSC_CDS_CLK_DIV_SHIFT,
    dsc_cds_clk_div,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    EN_MASK,
    DSC_SCAN_EN_SHIFT,
    !mipi_ds_mode,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_SYS_CTRL + ctrl_regs_offset,
    DSC_CDS_CLK_DIV_MASK,
    DSC_HALT_EN_SHIFT,
    mipi_ds_mode,
    FALSE
    );

  if (!mipi_ds_mode) {
    UINT16  dsc_hsync, dsc_htotal, dsc_hact_st, dsc_hact_end;
    UINT32  target_bpp = dsc_sink_cap->target_bits_per_pixel_x16;
    UINT64  dsc_cds_rate = CrtcState->dsc_cds_clk_rate;
    UINT32  v_pixclk_mhz = Mode->CrtcClock / 1000; /* video timing pixclk */
    UINT32  dly_num, dsc_cds_rate_mhz, val = 0;
    UINT32  k = 1;

    if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE) {
      k = 2;
    }

    if (target_bpp >> 4 < dsc_data->min_bits_per_pixel) {
      DEBUG ((DEBUG_WARN, "Unsupported bpp less than: %d\n", dsc_data->min_bits_per_pixel));
    }

    /*
      * dly_num = delay_line_num * T(one-line) / T (dsc_cds)
      * T (one-line) = 1/v_pixclk_mhz * htotal = htotal/v_pixclk_mhz
      * T (dsc_cds) = 1 / dsc_cds_rate_mhz
      *
      * HDMI:
      * delay_line_num: according the pps initial_xmit_delay to adjust vop dsc delay
      *                 delay_line_num = 4 - BPP / 8
      *                                = (64 - target_bpp / 8) / 16
      * dly_num = htotal * dsc_cds_rate_mhz / v_pixclk_mhz * (64 - target_bpp / 8) / 16;
      *
      * MIPI DSI[4320 and 9216 is buffer size for DSC]:
      * DSC0:delay_line_num = 4320 * 8 / slince_num / chunk_size;
      * delay_line_num = delay_line_num > 5 ? 5 : delay_line_num;
      * DSC1:delay_line_num = 9216 * 2 / slince_num / chunk_size;
      * delay_line_num = delay_line_num > 5 ? 5 : delay_line_num;
      * dly_num = htotal * dsc_cds_rate_mhz / v_pixclk_mhz * delay_line_num
      */
    do_div (dsc_cds_rate, 1000000); /* hz to Mhz */
    dsc_cds_rate_mhz = dsc_cds_rate;
    dsc_hsync        = hsync_len / 2;
    if (dsc_interface_mode == VOP_DSC_IF_HDMI) {
      dly_num = htotal * dsc_cds_rate_mhz / v_pixclk_mhz * (64 - target_bpp / 8) / 16;
    } else {
      UINT32  dsc_buf_size   = dsc_id == 0 ? 4320 * 8 : 9216 * 2;
      UINT32  delay_line_num = dsc_buf_size / CrtcState->dsc_slice_num /
                               be16_to_cpu (CrtcState->pps.chunk_size);

      delay_line_num = delay_line_num > 5 ? 5 : delay_line_num;
      dly_num        = htotal * dsc_cds_rate_mhz / v_pixclk_mhz * delay_line_num;

      /* The dsc mipi video mode dsc_hsync minimum size is 8 pixels */
      if (dsc_hsync < 8) {
        dsc_hsync = 8;
      }
    }

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_INIT_DLY + ctrl_regs_offset,
      DSC_INIT_DLY_MODE_MASK,
      DSC_INIT_DLY_MODE_SHIFT,
      0,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_INIT_DLY + ctrl_regs_offset,
      DSC_INIT_DLY_NUM_MASK,
      DSC_INIT_DLY_NUM_SHIFT,
      dly_num,
      FALSE
      );

    /*
      * htotal / dclk_core = dsc_htotal /cds_clk
      *
      * dclk_core = DCLK / (1 << dclk_core->div_val)
      * cds_clk = txp_clk / (1 << dsc_cds_clk->div_val)
      * txp_clk = DCLK / (1 << dsc_txp_clk->div_val)
      *
      * dsc_htotal = htotal * (1 << dclk_core->div_val) /
      *              ((1 << dsc_txp_clk->div_val) * (1 << dsc_cds_clk->div_val))
      */
    dsc_htotal = htotal * (1 << CrtcState->DclkCoreDiv) /
                 ((1 << dsc_txp_clk_div) * (1 << dsc_cds_clk_div));
    val = dsc_htotal << 16 | dsc_hsync;
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_HTOTAL_HS_END + ctrl_regs_offset,
      DSC_HTOTAL_PW_MASK,
      DSC_HTOTAL_PW_SHIFT,
      val,
      FALSE
      );

    dsc_hact_st  = hact_st / 2;
    dsc_hact_end = (hdisplay / k * target_bpp >> 4) / 24 + dsc_hact_st;
    val          = dsc_hact_end << 16 | dsc_hact_st;
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_HACT_ST_END + ctrl_regs_offset,
      DSC_HACT_ST_END_MASK,
      DSC_HACT_ST_END_SHIFT,
      val,
      FALSE
      );

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_VTOTAL_VS_END + ctrl_regs_offset,
      DSC_VTOTAL_PW_MASK,
      DSC_VTOTAL_PW_SHIFT,
      vtotal << 16 | vsync_len,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_VACT_ST_END + ctrl_regs_offset,
      DSC_VACT_ST_END_MASK,
      DSC_VACT_ST_END_SHIFT,
      vact_end << 16 | vact_st,
      FALSE
      );
  }

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3588_DSC_8K_RST + ctrl_regs_offset,
    RST_DEASSERT_MASK,
    RST_DEASSERT_SHIFT,
    1,
    FALSE
    );
  udelay (10);

  val |= DSC_CTRL0_DEF_CON | (LogCalculate (CrtcState->dsc_slice_num) << DSC_NSLC_SHIFT) |
         ((dsc_sink_cap->version_minor == 2 ? 1 : 0) << DSC_IFEP_SHIFT);
  Vop2Writel (Vop2->BaseAddress, RK3588_DSC_8K_CTRL0 + decoder_regs_offset, val);

  Vop2LoadPps (DisplayState, Vop2, dsc_id);

  val |= (1 << DSC_PPS_UPD_SHIFT);
  Vop2Writel (Vop2->BaseAddress, RK3588_DSC_8K_CTRL0 + decoder_regs_offset, val);

  DEBUG ((
    DEBUG_INFO,
    "DSC%d: txp:%lld div:%d, pxl:%lld div:%d, dsc:%lld div:%d\n",
    dsc_id,
    CrtcState->dsc_txp_clk_rate,
    dsc_txp_clk_div,
    CrtcState->dsc_pxl_clk_rate,
    dsc_pxl_clk_div,
    CrtcState->dsc_cds_clk_rate,
    dsc_cds_clk_div
    ));
}

STATIC
VOID
Vop2ModeFixup (
  OUT DISPLAY_STATE  *DisplayState
  )
{
  CONNECTOR_STATE   *ConnectorState = &DisplayState->ConnectorState;
  CRTC_STATE        *CrtcState      = &DisplayState->CrtcState;
  DRM_DISPLAY_MODE  *Mode           = &ConnectorState->DisplayMode;

  /*
   * HActive of the video timing must be 4-pixel aligned.
   */
  if (Mode->CrtcHDisplay % 4 != 0) {
    UINT32  OldHDisplay = Mode->CrtcHDisplay;
    UINT32  AlignOffset = 4 - (Mode->CrtcHDisplay % 4);

    Mode->CrtcHDisplay   += AlignOffset;
    Mode->CrtcHSyncStart += AlignOffset;
    Mode->CrtcHSyncEnd   += AlignOffset;
    Mode->CrtcHTotal     += AlignOffset;

    DEBUG ((
      DEBUG_WARN,
      "WARN: VP%d: HActive must be 4-pixel aligned: %u -> %u\n",
      CrtcState->CrtcID,
      OldHDisplay,
      Mode->CrtcHDisplay
      ));
  }
}

EFI_STATUS
Vop2Init (
  IN  ROCKCHIP_CRTC_PROTOCOL  *This,
  OUT DISPLAY_STATE           *DisplayState
  )
{
  CONNECTOR_STATE   *ConnectorState = &DisplayState->ConnectorState;
  DRM_DISPLAY_MODE  *Mode = &ConnectorState->DisplayMode;
  CRTC_STATE        *CrtcState = &DisplayState->CrtcState;
  VOP2              *Vop2 = CrtcState->Private;
  UINT32            VPOffset = CrtcState->CrtcID * 0x100;
  UINT32            LineFlagOffset = CrtcState->CrtcID * 0x4;
  UINT16            HSyncLen, HDisplay, HTotal, HActStart, HActEnd;
  UINT16            VSyncLen, VDisplay, VTotal, VActStart, VActEnd;
  UINT32            Val, ActEnd;
  UINT8             DitherDownEn;
  UINT8             PreDitherDownEn;
  BOOLEAN           YUVOverlay;
  UINT64            DclkRate;

  Vop2ModeFixup (DisplayState);

  HSyncLen  = Mode->CrtcHSyncEnd - Mode->CrtcHSyncStart;
  HDisplay  = Mode->CrtcHDisplay;
  HTotal    = Mode->CrtcHTotal;
  HActStart = Mode->CrtcHTotal - Mode->CrtcHSyncStart;
  HActEnd   = HActStart + HDisplay;

  VSyncLen  = Mode->CrtcVSyncEnd - Mode->CrtcVSyncStart;
  VDisplay  = Mode->CrtcVDisplay;
  VTotal    = Mode->CrtcVTotal;
  VActStart = Mode->CrtcVTotal - Mode->CrtcVSyncStart;
  VActEnd   = VActStart + VDisplay;

  DEBUG ((
    DEBUG_INIT,
    "[INIT]VOP update mode to: %dx%d%a%d, type: %a for VP%d\n",
    Mode->HDisplay,
    Mode->VDisplay,
    Mode->Flags & DRM_MODE_FLAG_INTERLACE ? "i" : "p",
    Mode->VRefresh,
    GetVopOutputIfName (ConnectorState->OutputInterface),
    CrtcState->CrtcID
    ));

  //
  // Let VP0 tell the DDR scheduler when it is running out of pixels.
  //
  // Without this the VOP2 issues every AXI read at the same priority as the
  // rest of the system, so a burst of DDR contention drains the post line
  // buffer with nothing to raise the display's claim on bandwidth.  TRM 11.6.2
  // recommends enabling it; the vendor BSP does, for RK3576 VP0 only
  // (rockchip_vop2.c:4988-5002).  Mainline has no equivalent at all, which is
  // why this port never inherited it.
  //
  // These are plain registers with no write-enable half, so WriteMask is
  // FALSE and the read side comes from the shadow seeded in Vop2Prepare.
  //
  if ((Vop2->Version == VOP_VERSION_RK3576) && (CrtcState->CrtcID == 0)) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3576_SYS_AXI_HURRY_CTRL0_IMD,
      EN_MASK,
      AXI_PORT_URGENCY_EN_SHIFT + CrtcState->CrtcID,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3576_SYS_AXI_HURRY_CTRL1_IMD,
      EN_MASK,
      AXI_PORT_URGENCY_EN_SHIFT + CrtcState->CrtcID,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_COLOR_BAR_CTRL + VPOffset,
      EN_MASK,
      POST_URGENCY_EN_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_COLOR_BAR_CTRL + VPOffset,
      POST_URGENCY_THL_MASK,
      POST_URGENCY_THL_SHIFT,
      RK3576_VP0_URGENCY_THL,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_COLOR_BAR_CTRL + VPOffset,
      POST_URGENCY_THH_MASK,
      POST_URGENCY_THH_SHIFT,
      RK3576_VP0_URGENCY_THH,
      FALSE
      );
  }

  DclkRate = Vop2IfConfig (DisplayState, Vop2);

  if ((ConnectorState->OutputMode == ROCKCHIP_OUT_MODE_AAAA) &&
      !(CrtcState->Feature & VOP_FEATURE_OUTPUT_10BIT))
  {
    ConnectorState->OutputMode = ROCKCHIP_OUT_MODE_P888;
  }

  //
  // From here to the flush below, every VP_DSP_CTRL field write folds into the
  // shadow copy instead of reaching the bus. See mVpDeferOffset.
  //
  // RK3576 only. Collapsing thirteen writes into one is what mainline does on
  // every SoC and is very likely right for RK3588 too, but no RK3588 board is
  // testable here and a silent change to platforms nobody can boot is not a
  // trade worth making.
  //
  mVpDeferOffset = RK3568_VP0_DSP_CTRL + VPOffset;

  Vop2PostColorSwap (DisplayState, Vop2);

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_CTRL + VPOffset,
    OUT_MODE_MASK,
    OUT_MODE_SHIFT,
    ConnectorState->OutputMode,
    FALSE
    );

  switch (ConnectorState->BusFormat) {
    case MEDIA_BUS_FMT_RGB565_1X16:
      DitherDownEn = 1;
      break;
    case MEDIA_BUS_FMT_RGB666_1X18:
    case MEDIA_BUS_FMT_RGB666_1X24_CPADHI:
    case MEDIA_BUS_FMT_RGB666_1X7X3_SPWG:
    case MEDIA_BUS_FMT_RGB666_1X7X3_JEIDA:
      DitherDownEn = 1;
      break;
    case MEDIA_BUS_FMT_YUV8_1X24:
    case MEDIA_BUS_FMT_UYYVYY8_0_5X24:
      DitherDownEn    = 0;
      PreDitherDownEn = 1;
      break;
    case MEDIA_BUS_FMT_YUV10_1X30:
    case MEDIA_BUS_FMT_UYYVYY10_0_5X30:
    case MEDIA_BUS_FMT_RGB888_1X24:
    case MEDIA_BUS_FMT_RGB888_1X7X4_SPWG:
    case MEDIA_BUS_FMT_RGB888_1X7X4_JEIDA:
    default:
      DitherDownEn    = 0;
      PreDitherDownEn = 0;
      break;
  }

  /*
   * Do NOT override PreDitherDownEn based on OutputMode alone. The switch
   * above already selects the correct value from BusFormat.  Forcing
   * PreDitherDownEn=1 for every non-AAAA output enables down-dither even when
   * source bpp == output bpp (e.g. RGB888 1X24 → P888), which adds a visible
   * dither pattern to flat colour areas (the "horizontal stripes / banding"
   * symptom on the UEFI menu background).
   *
   * Pre-dither is only meaningful when the internal VOP2 pipeline is wider
   * than the output bus (e.g. 10bpc YUV processing → 8bpc RGB output); the
   * BusFormat switch above sets that case correctly.
   */

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_CTRL + VPOffset,
    EN_MASK,
    DITHER_DOWN_EN_SHIFT,
    DitherDownEn,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_CTRL + VPOffset,
    EN_MASK,
    PRE_DITHER_DOWN_EN_SHIFT,
    PreDitherDownEn,
    FALSE
    );

  YUVOverlay = IsYUVOutput (ConnectorState->BusFormat) ? 1 : 0;
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_OVL_CTRL,
    EN_MASK,
    CrtcState->CrtcID,
    YUVOverlay,
    FALSE
    );
  CrtcState->YUVOverlay = YUVOverlay;

  Vop2Writel (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_HTOTAL_HS_END + VPOffset,
    (HTotal << 16) | HSyncLen
    );
  Val  = HActStart << 16;
  Val |= HActEnd;

  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_DSP_HACT_ST_END + VPOffset, Val);
  Val  = VActStart << 16;
  Val |= VActEnd;
  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_DSP_VACT_ST_END + VPOffset, Val);
  if (Mode->Flags & DRM_MODE_FLAG_INTERLACE) {
    UINT16  VActStartF1 = VTotal + VActStart + 1;
    UINT16  VActEndF1   = VActStartF1 + VDisplay;

    Val = VActStartF1 << 16 | VActEndF1;
    Vop2Writel (Vop2->BaseAddress, RK3568_VP0_DSP_VACT_ST_END_F1 + VPOffset, Val);
    Val = VTotal << 16 | (VTotal + VSyncLen);
    Vop2Writel (Vop2->BaseAddress, RK3568_VP0_DSP_VS_ST_END_F1 + VPOffset, Val);

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_DSP_CTRL + VPOffset,
      EN_MASK,
      INTERLACE_EN_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_DSP_CTRL + VPOffset,
      EN_MASK,
      DSP_FILED_POL,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_DSP_CTRL + VPOffset,
      EN_MASK,
      P2I_EN_SHIFT,
      1,
      FALSE
      );
    VTotal += VTotal + 1;
    ActEnd  = VActEndF1;
  } else {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_DSP_CTRL + VPOffset,
      EN_MASK,
      INTERLACE_EN_SHIFT,
      0,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_DSP_CTRL + VPOffset,
      EN_MASK,
      P2I_EN_SHIFT,
      0,
      FALSE
      );
    ActEnd = VActEnd;
  }

  Vop2Writel (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_VTOTAL_VS_END + VPOffset,
    (VTotal << 16) | VSyncLen
    );

  if (Vop2->Version == VOP_VERSION_RK3568) {
    if (Mode->Flags & DRM_MODE_FLAG_DBLCLK ||
        ConnectorState->OutputInterface & VOP_OUTPUT_IF_BT656)
    {
      Vop2MaskWrite (
        Vop2->BaseAddress,
        RK3568_VP0_DSP_CTRL + VPOffset,
        EN_MASK,
        CORE_DCLK_DIV_EN_SHIFT,
        1,
        FALSE
        );
    } else {
      Vop2MaskWrite (
        Vop2->BaseAddress,
        RK3568_VP0_DSP_CTRL + VPOffset,
        EN_MASK,
        CORE_DCLK_DIV_EN_SHIFT,
        0,
        FALSE
        );
    }
  }

  if (ConnectorState->OutputMode == ROCKCHIP_OUT_MODE_YUV420) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_MIPI_CTRL + VPOffset,
      DCLK_DIV2_MASK,
      DCLK_DIV2_SHIFT,
      0x3,
      FALSE
      );
  } else {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_VP0_MIPI_CTRL + VPOffset,
      DCLK_DIV2_MASK,
      DCLK_DIV2_SHIFT,
      0x0,
      FALSE
      );
  }

  if (YUVOverlay) {
    Val = 0x20010200;
  } else {
    Val = 0;
  }

  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_DSP_BG + VPOffset, 0);

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_CTRL + VPOffset,
    EN_MASK,
    POST_DSP_OUT_R2Y_SHIFT,
    YUVOverlay,
    FALSE
    );

  //
  // Every field is settled: one write, and deferral off.
  //
  {
    UINT32  DspCtrl = mRegsBackup[(RK3568_VP0_DSP_CTRL + VPOffset) >> 2];

    mVpDeferOffset = VOP2_DEFER_NONE;
    MmioWrite32 (Vop2->BaseAddress + RK3568_VP0_DSP_CTRL + VPOffset, DspCtrl);

    //
    // Cross-check against the native RK3576 computation, which derives the
    // same register from the mode independently and without touching
    // hardware. Agreement means Vop2Rk3576.c can take this path over; a
    // mismatch names the field that differs instead of leaving it to be found
    // on a screen.
    //
    // This is a comparison of two pure computations, so it costs nothing on
    // the bus and is safe to leave enabled.
    //
    {
      RK3576_VP_REGS  Native;
      EFI_STATUS      NativeStatus;

      NativeStatus = Rk3576VpComputeRegs (DisplayState, &Native);
      if (EFI_ERROR (NativeStatus)) {
        DEBUG ((
          DEBUG_WARN,
          "[RK3576-VOP2] native VP computation declined the mode: %r\n",
          NativeStatus
          ));
      } else if (Native.DspCtrlStandby != DspCtrl) {
        DEBUG ((
          DEBUG_WARN,
          "[RK3576-VOP2] VP_DSP_CTRL mismatch: legacy=0x%08x native=0x%08x diff=0x%08x\n",
          DspCtrl,
          Native.DspCtrlStandby,
          DspCtrl ^ Native.DspCtrlStandby
          ));
      } else {
        DEBUG ((
          DEBUG_INFO,
          "[RK3576-VOP2] VP_DSP_CTRL 0x%08x (legacy and native agree)\n",
          DspCtrl
          ));
      }
    }
  }

  Vop2TVConfigUpdate (DisplayState, Vop2);
  Vop2PostConfig (DisplayState, Vop2);

  if (CrtcState->dsc_enable) {
    if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE) {
      Vop2DscEnable (DisplayState, Vop2, 0, DclkRate * 1000LL);
      Vop2DscEnable (DisplayState, Vop2, 1, DclkRate * 1000LL);
    } else {
      Vop2DscEnable (DisplayState, Vop2, CrtcState->dsc_id, DclkRate * 1000LL);
    }
  }

  /*
   * Switch VP DCLK source to the HDMI PHY PLL when HDMI output is enabled,
   * as it's more accurate and necessary for most modes up to 4K @ 60 Hz.
   */
  /*
   * RK3576: the DCLK_VOP2_SEL_CLK_HDMIPHY_PIXEL0_O / DCLK_VOP2 clock IDs
   * above are RK3588-specific (CruLib for RK3576 has a different mux/ID
   * table). Mainline binds clk_vp0 to clk_hdmi0_pixclk via DT clock
   * assignments, which the SPL applies before handoff. Skip the runtime
   * mux switch here and rely on the inherited parent.
   * KNOWN RISK: if the SPL leaves DCLK_VOP0 sourced from a non-HDMI PLL,
   * pixel clock accuracy at 4K@60 may suffer until CRU programming is
   * implemented for RK3576.
   */
  Vop2SetClk (CrtcState->CrtcID, DclkRate * 1000);

  //
  // Both halves.  This used to write NUM0 twice, leaving NUM1 at reset;
  // mainline writes (act_end << 16) | act_end in one go
  // (rockchip_drm_vop2.c:1878).  Nothing here consumes the line-flag
  // interrupt, so the duplicate was harmless, but it read as intent.
  //
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_SYS_CTRL_LINE_FLAG0 + LineFlagOffset,
    LINE_FLAG_NUM_MASK,
    RK3568_DSP_LINE_FLAG_NUM0_SHIFT,
    ActEnd,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_SYS_CTRL_LINE_FLAG0 + LineFlagOffset,
    LINE_FLAG_NUM_MASK,
    RK3568_DSP_LINE_FLAG_NUM1_SHIFT,
    ActEnd,
    FALSE
    );

  return EFI_SUCCESS;
}

INLINE
SCALE_MODE
GetSclMode (
  IN  UINT32  Src,
  IN  UINT32  Dst
  )
{
  if (Src < Dst) {
    return SCALE_UP;
  } else if (Src > Dst) {
    return SCALE_DOWN;
  }

  return SCALE_NONE;
}

/*
 * bli_sd_factor = (src - 1) / (dst - 1) << 12;
 * avg_sd_factor:
 * bli_su_factor:
 * bic_su_factor:
 * = (src - 1) / (dst - 1) << 16;
 *
 * gt2 enable: dst get one line from two line of the src
 * gt4 enable: dst get one line from four line of the src.
 *
 */
#define VOP2_BILI_SCL_DN(src, dst)  (((src - 1) << 12) / (dst - 1))
#define VOP2_COMMON_SCL(src, dst)   (((src - 1) << 16) / (dst - 1))

#define VOP2_BILI_SCL_FAC_CHECK(src, dst, fac)   \
                                (fac * (dst - 1) >> 12 < (src - 1))
#define VOP2_COMMON_SCL_FAC_CHECK(src, dst, fac) \
                                (fac * (dst - 1) >> 16 < (src - 1))

STATIC
UINT16
Vop2ScaleFactor (
  IN  SCALE_MODE            Mode,
  IN  VOP2_SCALE_DOWN_MODE  FilterMode,
  IN  UINT32                Src,
  IN  UINT32                Dst
  )
{
  UINT32  Factor = 0;
  INT32   i      = 0;

  if (Mode == SCALE_NONE) {
    return 0;
  }

  if ((Mode == SCALE_DOWN) && (FilterMode == VOP2_SCALE_DOWN_BIL)) {
    Factor = VOP2_BILI_SCL_DN (Src, Dst);
    for (i = 0; i < 100; i++) {
      if (VOP2_BILI_SCL_FAC_CHECK (Src, Dst, Factor)) {
        break;
      }

      Factor -= 1;
      DEBUG ((DEBUG_INFO, "down fac cali: src:%d, dst:%d, fac:0x%x\n", Src, Dst, Factor));
    }
  } else {
    for (i = 0; i < 100; i++) {
      if (VOP2_COMMON_SCL_FAC_CHECK (Src, Dst, Factor)) {
        break;
      }

      Factor -= 1;
      DEBUG ((DEBUG_INFO, "up fac cali:  src:%d, dst:%d, fac:0x%x\n", Src, Dst, Factor));
    }
  }

  return Factor;
}

STATIC
VOID
Vop2SetupScale (
  OUT VOP2           *Vop2,
  OUT VOP2_WIN_DATA  *WinData,
  IN  UINT32         SrcW,
  IN  UINT32         SrcH,
  IN  UINT32         DstW,
  IN  UINT32         DstH
  )
{
  UINT16                YrgbHorSclMode, YrgbVerSclMode;
  UINT16                HsclFilterMode, VsclFilterMode;
  UINT8                 GT2 = 0, GT4 = 0;
  UINT32                XFac = 0, YFac = 0;
  VOP2_SCALE_UP_MODE    HSUFilterMode = VOP2_SCALE_UP_BIC;
  VOP2_SCALE_DOWN_MODE  HSDFilterMode = VOP2_SCALE_DOWN_BIL;
  VOP2_SCALE_UP_MODE    VSUFilterMode = VOP2_SCALE_UP_BIL;
  VOP2_SCALE_DOWN_MODE  VSDFilterMode = VOP2_SCALE_DOWN_BIL;
  UINT32                WinOffset     = WinData->RegOffset;

  if (SrcH > (4 * DstH)) {
    GT4 = 1;
  } else if (SrcH >= (2 * DstH)) {
    GT2 = 1;
  }

  if (GT4) {
    SrcH >>= 2;
  } else if (GT2) {
    SrcH >>= 1;
  }

  YrgbHorSclMode = GetSclMode (SrcW, DstW);
  YrgbVerSclMode = GetSclMode (SrcH, DstH);

  if (YrgbHorSclMode == SCALE_UP) {
    HsclFilterMode = HSUFilterMode;
  } else {
    HsclFilterMode = HSDFilterMode;
  }

  if (YrgbVerSclMode == SCALE_UP) {
    VsclFilterMode = VSUFilterMode;
  } else {
    VsclFilterMode = VSDFilterMode;
  }

  /*
   * RK3568 VOP Esmart/Smart DstW should be even pixel
   * at scale down mode
   */
  if ((YrgbHorSclMode == SCALE_DOWN) && (DstW & 0x1)) {
    DEBUG ((DEBUG_INFO, "win dst_w[%d] should align as 2 pixel\n", DstW));
    DstW += 1;
  }

  XFac = Vop2ScaleFactor (YrgbHorSclMode, HsclFilterMode, SrcW, DstW);
  YFac = Vop2ScaleFactor (YrgbVerSclMode, VsclFilterMode, SrcH, DstH);

  if (WinData->Type == CLUSTER_LAYER) {
    Vop2Writel (Vop2->BaseAddress, RK3568_CLUSTER0_WIN0_SCL_FACTOR_YRGB + WinOffset, YFac << 16 | XFac);
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_CLUSTER0_WIN0_CTRL1 + WinOffset,
      YRGB_GT2_MASK,
      CLUSTER_YRGB_GT2_SHIFT,
      GT2,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_CLUSTER0_WIN0_CTRL1 + WinOffset,
      YRGB_GT4_MASK,
      CLUSTER_YRGB_GT4_SHIFT,
      GT4,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_CLUSTER0_WIN0_CTRL1 + WinOffset,
      YRGB_XSCL_MODE_MASK,
      CLUSTER_YRGB_XSCL_MODE_SHIFT,
      YrgbHorSclMode,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_CLUSTER0_WIN0_CTRL1 + WinOffset,
      YRGB_YSCL_MODE_MASK,
      CLUSTER_YRGB_YSCL_MODE_SHIFT,
      YrgbVerSclMode,
      FALSE
      );
  } else {
    Vop2Writel (Vop2->BaseAddress, RK3568_ESMART0_REGION0_SCL_FACTOR_YRGB + WinOffset, YFac << 16 | XFac);
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_REGION0_CTRL + WinOffset,
      YRGB_GT2_MASK,
      YRGB_GT2_SHIFT,
      GT2,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_REGION0_CTRL + WinOffset,
      YRGB_GT4_MASK,
      YRGB_GT4_SHIFT,
      GT4,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_REGION0_SCL_CTRL + WinOffset,
      YRGB_XSCL_MODE_MASK,
      YRGB_XSCL_MODE_SHIFT,
      YrgbHorSclMode,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_REGION0_SCL_CTRL + WinOffset,
      YRGB_YSCL_MODE_MASK,
      YRGB_YSCL_MODE_SHIFT,
      YrgbVerSclMode,
      FALSE
      );

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_REGION0_SCL_CTRL + WinOffset,
      YRGB_XSCL_FILTER_MODE_MASK,
      YRGB_XSCL_FILTER_MODE_SHIFT,
      HsclFilterMode,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_REGION0_SCL_CTRL + WinOffset,
      YRGB_YSCL_FILTER_MODE_MASK,
      YRGB_YSCL_FILTER_MODE_SHIFT,
      VsclFilterMode,
      FALSE
      );
  }
}

STATIC
VOID
Vop2SetClusterWin (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2_WIN_DATA  *WinData
  )
{
  CRTC_STATE        *CrtcState      = &DisplayState->CrtcState;
  CONNECTOR_STATE   *ConnectorState = &DisplayState->ConnectorState;
  DRM_DISPLAY_MODE  *Mode           = &ConnectorState->DisplayMode;
  VOP2              *Vop2           = CrtcState->Private;
  INT32             SrcW            = CrtcState->SrcW;
  INT32             SrcH            = CrtcState->SrcH;
  INT32             CrtcW           = CrtcState->CrtcW;
  INT32             CrtcH           = CrtcState->CrtcH;
  INT32             CrtcX           = CrtcState->CrtcX;
  INT32             CrtcY           = CrtcState->CrtcY;
  INT32             XVirtual        = CrtcState->XVirtual;
  INT32             YMirror         = 0;
  INT32             CSCMode;
  UINT32            ActInfo, DspInfo, DspSt, DspStx, DspSty;
  UINT32            WinOffset = WinData->RegOffset;
  UINT32            CfgDone   = CFG_DONE_EN | BIT (CrtcState->CrtcID) | (BIT (CrtcState->CrtcID) << 16);

  ActInfo  = (SrcH - 1) << 16;
  ActInfo |= (SrcW - 1) & 0xffff;

  DspInfo  = (CrtcH - 1) << 16;
  DspInfo |= (CrtcW - 1) & 0xffff;

  DspStx = CrtcX;
  DspSty = CrtcY;
  DspSt  = DspSty << 16 | (DspStx & 0xffff);

  if (Mode->Flags & DRM_MODE_FLAG_YMIRROR) {
    YMirror = 1;
  } else {
    YMirror = 0;
  }

  Vop2SetupScale (Vop2, WinData, SrcW, SrcH, CrtcW, CrtcH);

  if (YMirror) {
    DEBUG ((DEBUG_WARN, "WARN: y mirror is unsupported by cluster window\n"));
  }

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_CLUSTER0_WIN0_CTRL0 + WinOffset,
    WIN_FORMAT_MASK,
    WIN_FORMAT_SHIFT,
    CrtcState->Format,
    FALSE
    );
  Vop2Writel (Vop2->BaseAddress, RK3568_CLUSTER0_WIN0_VIR + WinOffset, XVirtual);
  Vop2Writel (Vop2->BaseAddress, RK3568_CLUSTER0_WIN0_YRGB_MST + WinOffset, CrtcState->DMAAddress);

  Vop2Writel (Vop2->BaseAddress, RK3568_CLUSTER0_WIN0_ACT_INFO + WinOffset, ActInfo);
  Vop2Writel (Vop2->BaseAddress, RK3568_CLUSTER0_WIN0_DSP_INFO + WinOffset, DspInfo);
  Vop2Writel (Vop2->BaseAddress, RK3568_CLUSTER0_WIN0_DSP_ST + WinOffset, DspSt);

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_CLUSTER0_WIN0_CTRL0 + WinOffset,
    EN_MASK,
    WIN_EN_SHIFT,
    1,
    FALSE
    );

  CSCMode = Vop2ConvertCSCMode (ConnectorState->ColorSpace);
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_CLUSTER0_WIN0_CTRL0 + WinOffset,
    EN_MASK,
    CLUSTER_RGB2YUV_EN_SHIFT,
    IsYUVOutput (ConnectorState->BusFormat),
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_CLUSTER0_WIN0_CTRL0 + WinOffset,
    CSC_MODE_MASK,
    CLUSTER_CSC_MODE_SHIFT,
    CSCMode,
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_CLUSTER0_CTRL + WinOffset,
    EN_MASK,
    CLUSTER_EN_SHIFT,
    1,
    FALSE
    );

  Vop2Writel (Vop2->BaseAddress, RK3568_REG_CFG_DONE, CfgDone);
}

STATIC
VOID
Vop2SetSmartWin (
  OUT DISPLAY_STATE  *DisplayState,
  OUT VOP2_WIN_DATA  *WinData
  )
{
  CRTC_STATE        *CrtcState      = &DisplayState->CrtcState;
  CONNECTOR_STATE   *ConnectorState = &DisplayState->ConnectorState;
  DRM_DISPLAY_MODE  *Mode           = &ConnectorState->DisplayMode;
  VOP2              *Vop2           = CrtcState->Private;
  INT32             SrcW            = CrtcState->SrcW;
  INT32             SrcH            = CrtcState->SrcH;
  INT32             CrtcW           = CrtcState->CrtcW;
  INT32             CrtcH           = CrtcState->CrtcH;
  INT32             CrtcX           = CrtcState->CrtcX;
  INT32             CrtcY           = CrtcState->CrtcY;
  INT32             XVirtual        = CrtcState->XVirtual;
  INT32             YMirror         = 0;
  INT32             CSCMode;
  UINT32            ActInfo, DspInfo, DspSt, DspStx, DspSty;
  UINT32            WinOffset = WinData->RegOffset;
  UINT32            CfgDone   = CFG_DONE_EN | BIT (CrtcState->CrtcID) | (BIT (CrtcState->CrtcID) << 16);

  /*
   * This is workaround solution for IC design:
   * esmart can't support scale down when actual_w % 16 == 1.
   */
  if ((SrcW > CrtcW) && ((SrcW & 0xf) == 1)) {
    DEBUG ((DEBUG_WARN, "WARN: vp%d unsupported act_w[%d] mode 16 = 1 when scale down\n", CrtcState->CrtcID, SrcW));
    SrcW -= 1;
  }

  ActInfo  = (SrcH - 1) << 16;
  ActInfo |= (SrcW - 1) & 0xffff;

  DspInfo  = (CrtcH - 1) << 16;
  DspInfo |= (CrtcW - 1) & 0xffff;

  DspStx = CrtcX;
  DspSty = CrtcY;
  DspSt  = DspSty << 16 | (DspStx & 0xffff);

  if (Mode->Flags & DRM_MODE_FLAG_YMIRROR) {
    YMirror = 1;
  } else {
    YMirror = 0;
  }

  Vop2SetupScale (Vop2, WinData, SrcW, SrcH, CrtcW, CrtcH);

  if (Vop2->Version == VOP_VERSION_RK3576) {
    //
    // On RK3576 a window says which video port it feeds; there is no global
    // OVL_PORT_SEL to say it for them (see Vop2GlobalInitial).  mainline
    // writes this field on every window enable from VOP_VERSION_RK3576 up
    // (rockchip_drm_vop2.c:1358, mapped to <win>+0xF4 bits[1:0] at
    // rockchip_vop2_reg.c:506).
    //
    // Left unwritten, the window keeps whatever port it was pointed at by
    // reset or by whoever ran the display before us, and if that is not VP0
    // then VP0 composites nothing but its background: black, behind a
    // perfectly correct sync.  Nothing this firmware reads back would say so.
    //
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3576_ESMART0_PORT_SEL_IMD + WinOffset,
      RK3576_WIN_PORT_SEL_MASK,
      RK3576_WIN_PORT_SEL_SHIFT,
      CrtcState->CrtcID,
      FALSE
      );

    //
    // Per-window delay, zeroed on every enable by mainline
    // rk3576_vop2_setup_dly_for_windows() (rockchip_vop2_reg.c:2412).  A
    // non-zero value here delays this window's data relative to the pre-scan
    // that BG_DLY was matched to, which blanks leading lines.
    //
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3576_ESMART0_DLY_NUM + WinOffset,
      0xFF,
      0,
      0,
      FALSE
      );

    //
    // AXI read IDs.  mainline programs these for every VOP2 newer than
    // RK3568 (rockchip_drm_vop2.c:1352); the RK3576 Esmart values come from
    // rk3576_vop_win_data (rockchip_vop2_reg.c:888-940).  The ID picks which
    // AXI outstanding-transaction slot the window's read DMA uses, and the
    // table's own comment says 0x0 and 0xf are not legal choices.
    //
    // Esmart0..3 are 0x200 apart, so RegOffset indexes the table directly.
    // (The PhysID enum cannot: ESMART0/1 are 2/3 but ESMART2/3 are 8/9.)
    STATIC CONST UINT8  Rk3576EsmartBusId[]   = { 0,    0,    1,    1    };
    STATIC CONST UINT8  Rk3576EsmartYrgbRid[] = { 0x10, 0x12, 0x0A, 0x0C };
    STATIC CONST UINT8  Rk3576EsmartUvRid[]   = { 0x11, 0x13, 0x0B, 0x0D };
    UINT32              WinIndex              = WinOffset / 0x200;

    ASSERT (WinIndex < ARRAY_SIZE (Rk3576EsmartYrgbRid));

    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3576_ESMART0_AXI_CTRL + WinOffset,
      RK3576_WIN_AXI_BUS_ID_MASK,
      RK3576_WIN_AXI_BUS_ID_SHIFT,
      Rk3576EsmartBusId[WinIndex],
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_CTRL1 + WinOffset,
      RK3576_WIN_AXI_YRGB_RID_MASK,
      RK3576_WIN_AXI_YRGB_RID_SHIFT,
      Rk3576EsmartYrgbRid[WinIndex],
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3568_ESMART0_CTRL1 + WinOffset,
      RK3576_WIN_AXI_UV_RID_MASK,
      RK3576_WIN_AXI_UV_RID_SHIFT,
      Rk3576EsmartUvRid[WinIndex],
      FALSE
      );

    //
    // Alpha map: fully opaque.  Neither kernel writes this on the plain
    // opaque path, so its reset value is presumably already opaque, but
    // "presumably" is the whole problem with this bug, the register is
    // per-window state nobody here has ever read, and a window that
    // composites transparent over a black background looks exactly like a
    // window that is not reaching the port at all.  The vendor UEFI build
    // that produces a stable picture writes 0xFFFFFFFF here.
    //
    Vop2Writel (Vop2->BaseAddress, RK3576_ESMART0_ALPHA_MAP + WinOffset, 0xFFFFFFFF);
  }

  if (YMirror) {
    CrtcState->DMAAddress += (SrcH - 1) * XVirtual * 4;
  }

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_ESMART0_CTRL1 + WinOffset,
    EN_MASK,
    YMIRROR_EN_SHIFT,
    YMirror,
    FALSE
    );

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_ESMART0_REGION0_CTRL + WinOffset,
    WIN_FORMAT_MASK,
    WIN_FORMAT_SHIFT,
    CrtcState->Format,
    FALSE
    );
  Vop2Writel (Vop2->BaseAddress, RK3568_ESMART0_REGION0_VIR + WinOffset, XVirtual);
  Vop2Writel (Vop2->BaseAddress, RK3568_ESMART0_REGION0_YRGB_MST + WinOffset, CrtcState->DMAAddress);

  Vop2Writel (Vop2->BaseAddress, RK3568_ESMART0_REGION0_ACT_INFO + WinOffset, ActInfo);
  Vop2Writel (Vop2->BaseAddress, RK3568_ESMART0_REGION0_DSP_INFO + WinOffset, DspInfo);
  Vop2Writel (Vop2->BaseAddress, RK3568_ESMART0_REGION0_DSP_ST + WinOffset, DspSt);

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_ESMART0_REGION0_CTRL + WinOffset,
    EN_MASK,
    WIN_EN_SHIFT,
    1,
    FALSE
    );

  CSCMode = Vop2ConvertCSCMode (ConnectorState->ColorSpace);
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_ESMART0_CTRL0 + WinOffset,
    EN_MASK,
    RGB2YUV_EN_SHIFT,
    IsYUVOutput (ConnectorState->BusFormat),
    FALSE
    );
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_ESMART0_CTRL0 + WinOffset,
    CSC_MODE_MASK,
    CSC_MODE_SHIFT,
    CSCMode,
    FALSE
    );

  Vop2Writel (Vop2->BaseAddress, RK3568_REG_CFG_DONE, CfgDone);
}

EFI_STATUS
Vop2SetPlane (
  IN  ROCKCHIP_CRTC_PROTOCOL  *This,
  OUT DISPLAY_STATE           *DisplayState
  )
{
  CRTC_STATE     *CrtcState = &DisplayState->CrtcState;
  VOP2           *Vop2      = CrtcState->Private;
  VOP2_WIN_DATA  *WinData;
  UINT8          PrimaryPlaneID = Vop2->VpPlaneMask[CrtcState->CrtcID].PrimaryPlaneId;

  if (CrtcState->CrtcW > CrtcState->MaxOutput.Width) {
    DEBUG ((
      DEBUG_ERROR,
      "ERROR: output w[%d] exceeded max width[%d]\n",
      CrtcState->CrtcW,
      CrtcState->MaxOutput.Width
      ));
    return -EFI_INVALID_PARAMETER;
  }

  WinData = Vop2FindWinByPhysID (Vop2, PrimaryPlaneID);
  if (!WinData) {
    DEBUG ((DEBUG_ERROR, "invalid win id %d\n", PrimaryPlaneID));
    return -EFI_INVALID_PARAMETER;
  }

  if (WinData->Type == CLUSTER_LAYER) {
    Vop2SetClusterWin (DisplayState, WinData);
  } else {
    Vop2SetSmartWin (DisplayState, WinData);
  }

  DEBUG ((
    DEBUG_INFO,
    "VOP VP%d enable %a[%dx%d->%dx%d@%dx%d] fmt[%d] addr[0x%x]\n",
    CrtcState->CrtcID,
    GetPlaneName (PrimaryPlaneID),
    CrtcState->SrcW,
    CrtcState->SrcH,
    CrtcState->CrtcW,
    CrtcState->CrtcH,
    CrtcState->CrtcX,
    CrtcState->CrtcY,
    CrtcState->Format,
    CrtcState->DMAAddress
    ));

  return EFI_SUCCESS;
}

STATIC
VOID
Vop2DscCfgDone (
  IN  ROCKCHIP_CRTC_PROTOCOL  *This,
  OUT DISPLAY_STATE           *DisplayState
  )
{
  CONNECTOR_STATE  *ConnectorState  = &DisplayState->ConnectorState;
  CRTC_STATE       *CrtcState       = &DisplayState->CrtcState;
  VOP2             *Vop2            = CrtcState->Private;
  UINT8            dsc_id           = CrtcState->dsc_id;
  UINT32           ctrl_regs_offset = (dsc_id * 0x30);

  if (ConnectorState->OutputFlags & ROCKCHIP_OUTPUT_DUAL_CHANNEL_LEFT_RIGHT_MODE) {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_CFG_DONE,
      EN_MASK,
      DSC_CFG_DONE_SHIFT,
      1,
      FALSE
      );
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_CFG_DONE + 0x30,
      EN_MASK,
      DSC_CFG_DONE_SHIFT,
      1,
      FALSE
      );
  } else {
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3588_DSC_8K_CFG_DONE + ctrl_regs_offset,
      EN_MASK,
      DSC_CFG_DONE_SHIFT,
      1,
      FALSE
      );
  }
}

/* ==========================================================================
 *  Handing a MIPI DSI screen over to Linux's own display driver
 *
 *  With force GOP off, Linux binds rockchip-drm and dw-mipi-dsi2 to the
 *  screen this firmware lit.  On the TaishanPi 3M it then reported the panel
 *  connected, showed nothing, and logged "POST_BUF_EMPTY irq err at vp2"
 *  twice a second; the same kernel booted by U-Boot, which never touches
 *  VOP2, lights the screen.  So the difference is what this firmware leaves
 *  running, and these are the parts of it Linux never undoes (mainline
 *  rockchip_drm_vop2.c and rockchip_vop2_reg.c, 7.3):
 *
 *  - Linux creates a CRTC only for a video port with an endpoint in the
 *    device tree, and the DSI overlay routes the screen through VP2.  The
 *    port lit here (VP0) has no CRTC, so nothing ever disables it: it keeps
 *    scanning and keeps its window.
 *
 *  - That window is Esmart0.  It is also VP2's primary plane in Linux
 *    (Armbian rk3576-0011 promotes it, VP2 has no other), so the window Linux
 *    composites from is still enabled on a running VP0 with this firmware's
 *    framebuffer address in it, behind an IOMMU Linux turns on in
 *    vop2_enable().
 *
 *  - rk3576_set_intf_mux() read-modify-writes MIPI0_IF_CTRL and clears
 *    DCLK_SEL_OUT, PCLK_DIV and MUX before setting them, but only ORs PIN_POL
 *    in.  This firmware leaves PIN_POL = 3 (both syncs active high); the
 *    panel mode Linux uses is NHSYNC | NVSYNC, which it would write as 0 on a
 *    U-Boot boot and cannot write over a 3.
 *
 *  So the teardown is mainline's own crtc disable, for the port Linux does
 *  not know about:
 *
 *    1. The window off: vop2_plane_atomic_disable() -> vop2_win_disable(),
 *       WIN_EN = 0 (and CLUSTER_EN = 0 for a cluster window).
 *    2. The port to standby: vop2_crtc_atomic_disable() writes VP_DSP_CTRL =
 *       STANDBY and nothing else, then waits up to 50 ms for DSP_HOLD_VALID,
 *       because "we must wait standby complete when we want to disable aclk,
 *       if not, memory bus maybe dead".  Same here, so the window's DMA has
 *       stopped before Linux attaches the IOMMU.
 *    3. MIPI0_IF_CTRL back to disabled, with CFG_DONE_IMD so it applies now:
 *       EN, CLK_OUT_EN, MUX and PIN_POL all 0, which is what U-Boot leaves.
 *       Linux sets EN, CLK_OUT_EN, MUX = 2 and its own PIN_POL on top.
 *
 *  Not touched, because Linux resets them itself: the DSI host
 *  (dw_mipi_dsi2_probe() asserts its "apb" reset, SRST_P_DSIHOST0, and
 *  pre_enable soft-resets it), the DC-PHY (samsung_mipi_dcphy_power_on()
 *  pulses "apb" and holds "m_phy" in reset while it reconfigures), the panel
 *  (its driver pulses reset-gpios) and the VO0 GRF DSI bits (this firmware
 *  writes only IPI_COLOR_DEPTH, which Linux writes too).  The clocks stay as
 *  they are: Linux reparents and rates dclk_vp2 itself, and gates what it
 *  does not use.
 *
 *  Gated so that the cases that need the scanout keep it:
 *    - only a Linux kernel (the OS type the ExitBootServices hook works out);
 *      Windows' display driver takes the running VP0 over, and an unknown
 *      loader may still be drawing;
 *    - only with force GOP off; with it on, Linux shows this framebuffer
 *      through simple-framebuffer and VOP2's nodes are disabled;
 *    - only when the device tree the kernel is handed has the DSI host
 *      enabled, i.e. a native driver will take the screen.  Without that a
 *      kernel with efifb or simpledrm draws into the running scanout, and
 *      stopping it would leave the screen dark.
 *
 *  HDMI on VP0 gets the same teardown, minus step 3
 *
 *  Linux does have a CRTC for this port (every board here routes HDMI0 to
 *  VP0 in its device tree), but it does not read the hardware state at
 *  probe: it believes VP0 is off.  Until its first modeset, Esmart0 keeps
 *  fetching this firmware's framebuffer, and vop2_enable() turns the VOP
 *  IOMMU on underneath that DMA.  On the TaishanPi 3M with Armbian 7.3.4,
 *  two HDMI boots out of three then logged
 *
 *    rk_iommu 27d07e00.iommu: Enable stall request timed out, status: 0x00040b
 *    rk_iommu 27d07e00.iommu: Enable stall request timed out, status: 0x00001d
 *
 *  and POST_BUF_EMPTY on vp0, the same failure the DSI path had before the
 *  teardown above, which 32 DSI boots since have not shown.  A U-Boot boot
 *  hands Linux a VP0 in standby (its reset state) with no window, so steps
 *  1 and 2 give Linux exactly what it gets there.
 *
 *  Step 3 is not done for HDMI.  Linux's VP0 is the same port, so
 *  rk3576_set_intf_mux() writes HDMI0_IF_CTRL with MUX = 0 on top of what is
 *  there, and the HDMI controller and PHY are reset and reprogrammed by
 *  dw_hdmi_qp and phy-rockchip-samsung-hdptx; none of them is touched here.
 *
 *  The HDMI gate is the DSI one with the HDMI controller in place of the DSI
 *  host: a Linux kernel, force GOP off, and a device tree in which the
 *  dw-hdmi-qp node is enabled, so rockchip-drm will take the screen.  Every
 *  case gates on the VOP node too.
 *
 *  One record per video port.  A port that also fed anything other than
 *  HDMI0 or MIPI0 is left scanning, and a port lit for both (duplicate
 *  output) is stopped only when the device tree has a driver for both.
 * ========================================================================== */

#define RK3576_VP_INT_RAW_STATUS(Vp)   (0xAC + (Vp) * 0x10)
#define RK3576_VP_INT_DSP_HOLD_VALID   BIT6
#define RK3576_VP_DSP_CTRL_STANDBY     BIT31
#define RK3576_DSP_HOLD_TIMEOUT_US     50000
#define RK3576_DSP_HOLD_POLL_US        100

#define VOP2_HANDOFF_IFS               (VOP_OUTPUT_IF_MIPI0 | VOP_OUTPUT_IF_HDMI0)

typedef struct {
  BOOLEAN          Armed;
  VOP2             *Vop2;
  VOP2_WIN_DATA    *Win;
  UINT32           Interfaces;            /* VOP_OUTPUT_IF_* lit on this port */
} VOP2_OS_HANDOFF;

STATIC VOP2_OS_HANDOFF  mHandoff[VOP2_VP_MAX];
STATIC BOOLEAN          mHandoffRegistered;

/**
  Will the kernel's device tree bind a native driver to a node of this
  compatible?

  Looked up by compatible, so the mainline (/soc/dsi@27d80000) and vendor
  layouts both match.  "okay", "ok" or no status at all means enabled.
**/
STATIC
BOOLEAN
Vop2HandoffFdtHasEnabled (
  IN CONST VOID   *Fdt,
  IN CONST CHAR8  *Compatible
  )
{
  INT32        Node;
  CONST CHAR8  *Status;
  INT32        Length;

  for (Node = FdtNodeOffsetByCompatible (Fdt, -1, Compatible);
       Node >= 0;
       Node = FdtNodeOffsetByCompatible (Fdt, Node, Compatible))
  {
    Status = FdtGetProp (Fdt, Node, "status", &Length);
    if ((Status == NULL) ||
        (AsciiStrCmp (Status, "okay") == 0) ||
        (AsciiStrCmp (Status, "ok") == 0))
    {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  Will Linux's own drivers take over everything this port was lit for?
**/
STATIC
BOOLEAN
Vop2HandoffFdtHasDrivers (
  IN UINT32  Interfaces
  )
{
  VOID  *Fdt;

  if (EFI_ERROR (EfiGetSystemConfigurationTable (&gFdtTableGuid, &Fdt)) ||
      (Fdt == NULL) || (FdtCheckHeader (Fdt) != 0))
  {
    return FALSE;
  }

  if (!Vop2HandoffFdtHasEnabled (Fdt, "rockchip,rk3576-vop")) {
    return FALSE;
  }

  if (((Interfaces & VOP_OUTPUT_IF_MIPI0) != 0) &&
      !Vop2HandoffFdtHasEnabled (Fdt, "rockchip,rk3576-mipi-dsi2"))
  {
    return FALSE;
  }

  if (((Interfaces & VOP_OUTPUT_IF_HDMI0) != 0) &&
      !Vop2HandoffFdtHasEnabled (Fdt, "rockchip,rk3576-dw-hdmi-qp"))
  {
    return FALSE;
  }

  return TRUE;
}

STATIC
VOID
Vop2HandoffPort (
  IN UINT32  Vp
  )
{
  VOP2           *Vop2;
  VOP2_WIN_DATA  *Win;
  UINT32         Interfaces;
  UINT32         VPOffset;
  UINT32         Waited;
  BOOLEAN        Held;

  Vop2       = mHandoff[Vp].Vop2;
  Win        = mHandoff[Vp].Win;
  Interfaces = mHandoff[Vp].Interfaces;
  VPOffset   = Vp * 0x100;

  if ((Interfaces & ~VOP2_HANDOFF_IFS) != 0) {
    DEBUG ((DEBUG_INFO, "VOP2: handoff: VP%u also feeds 0x%x, left scanning\n", Vp, Interfaces & ~VOP2_HANDOFF_IFS));
    return;
  }

  if (!Vop2HandoffFdtHasDrivers (Interfaces)) {
    DEBUG ((DEBUG_INFO, "VOP2: handoff: no enabled VOP/DSI/HDMI driver node in the device tree for VP%u, left scanning\n", Vp));
    return;
  }

  //
  // 1. The window off.  Window registers are shadowed and latch on this
  //    port's config-done, written below together with the standby.
  //
  if (Win != NULL) {
    if (Win->Type == CLUSTER_LAYER) {
      Vop2MaskWrite (Vop2->BaseAddress, RK3568_CLUSTER0_WIN0_CTRL0 + Win->RegOffset, EN_MASK, WIN_EN_SHIFT, 0, FALSE);
      Vop2MaskWrite (Vop2->BaseAddress, RK3568_CLUSTER0_CTRL + Win->RegOffset, EN_MASK, CLUSTER_EN_SHIFT, 0, FALSE);
    } else {
      Vop2MaskWrite (Vop2->BaseAddress, RK3568_ESMART0_REGION0_CTRL + Win->RegOffset, EN_MASK, WIN_EN_SHIFT, 0, FALSE);
    }
  }

  //
  // 2. The port to standby, as vop2_crtc_atomic_disable() writes it: the
  //    whole register, STANDBY alone.  It takes effect at the end of the
  //    current frame, which DSP_HOLD_VALID reports (raw status, so no
  //    interrupt enable is needed; cleared before and after, as mainline's
  //    vop2_crtc_enable_irq() clears it).
  //
  MmioWrite32 (Vop2->BaseAddress + RK3568_VP0_INT_CLR + Vp * 0x10, (RK3576_VP_INT_DSP_HOLD_VALID << 16) | RK3576_VP_INT_DSP_HOLD_VALID);
  Vop2Writel (Vop2->BaseAddress, RK3568_VP0_DSP_CTRL + VPOffset, RK3576_VP_DSP_CTRL_STANDBY);
  Vop2Writel (Vop2->BaseAddress, RK3568_REG_CFG_DONE, CFG_DONE_EN | BIT (Vp) | (BIT (Vp) << 16));

  Held = FALSE;
  for (Waited = 0; Waited < RK3576_DSP_HOLD_TIMEOUT_US; Waited += RK3576_DSP_HOLD_POLL_US) {
    if ((MmioRead32 (Vop2->BaseAddress + RK3576_VP_INT_RAW_STATUS (Vp)) & RK3576_VP_INT_DSP_HOLD_VALID) != 0) {
      Held = TRUE;
      break;
    }

    MicroSecondDelay (RK3576_DSP_HOLD_POLL_US);
  }

  MmioWrite32 (Vop2->BaseAddress + RK3568_VP0_INT_CLR + Vp * 0x10, (RK3576_VP_INT_DSP_HOLD_VALID << 16) | RK3576_VP_INT_DSP_HOLD_VALID);

  //
  // 3. DSI only: the MIPI interface detached from the port, applied
  //    immediately: EN, CLK_OUT_EN and MUX 0, but PIN_POL (bits 5:4) left
  //    at 3.
  //
  //    rk3576_set_intf_mux() in Linux only ORs PIN_POL in and writes 0 for
  //    this panel's NHSYNC|NVSYNC mode, so whatever is here stays.  Measured
  //    on the TaishanPi 3M with mainline 7.3.4: booted by U-Boot, which never
  //    touches the VOP, Linux runs the panel with MIPI0_IF_CTRL = 0x8010003b
  //    and the screen lights; after this handoff wrote PIN_POL 0, Linux ran
  //    0x8010000b, VP2 and DSI looked healthy, and the screen stayed dark.
  //
  //    HDMI0_IF_CTRL is not touched: Linux drives HDMI0 from this same VP0
  //    and rewrites the register itself.
  //
  if ((Interfaces & VOP_OUTPUT_IF_MIPI0) != 0) {
    Vop2Writel (
      Vop2->BaseAddress,
      RK3576_MIPI0_IF_CTRL,
      (1U << RK3576_DSP_IF_CFG_DONE_IMD_BIT) | (3U << RK3576_DSP_IF_DCLK_DIV_SHIFT)
      );
  }

  DEBUG ((
    DEBUG_INFO,
    "VOP2: handoff to Linux (%a): %a off, VP%u standby %a %u us\n",
    (Interfaces == VOP2_HANDOFF_IFS) ? "HDMI0+MIPI0" :
    ((Interfaces & VOP_OUTPUT_IF_HDMI0) != 0) ? "HDMI0" : "MIPI0",
    (Win != NULL) ? Win->Name : "no window",
    Vp,
    Held ? "after" : "NOT confirmed after",
    Waited
    ));
}

STATIC
VOID
EFIAPI
Vop2HandoffOsHandler (
  IN EXIT_BOOT_SERVICES_OS_CONTEXT  *Context
  )
{
  UINT32  Vp;

  for (Vp = 0; Vp < VOP2_VP_MAX; Vp++) {
    if (!mHandoff[Vp].Armed) {
      continue;
    }

    if (Context->OsType != ExitBootServicesOsLinux) {
      DEBUG ((DEBUG_INFO, "VOP2: handoff: not a Linux kernel, VP%u left scanning\n", Vp));
      continue;
    }

    if (PcdGet8 (PcdFdtForceGop)) {
      DEBUG ((DEBUG_INFO, "VOP2: handoff: force GOP on, VP%u left scanning for simple-framebuffer\n", Vp));
      continue;
    }

    Vop2HandoffPort (Vp);
  }
}

/**
  Remember the port, window and interface a screen was lit with, and have
  the ExitBootServices hook call Vop2HandoffOsHandler().

  Called from Vop2Enable, which runs at BDS when the console is connected,
  long after ExitBootServicesHookDxe has installed its protocol; registering
  here rather than from a depex keeps this driver's dispatch unchanged.
  Called once per connector, so a port lit for two (duplicate output)
  collects both interfaces in one record.
**/
STATIC
VOID
Vop2HandoffArm (
  IN VOP2        *Vop2,
  IN CRTC_STATE  *CrtcState,
  IN UINT32      Interface
  )
{
  EFI_STATUS                             Status;
  EXIT_BOOT_SERVICES_OS_NOTIFY_PROTOCOL  *Notify;
  UINT32                                 Vp;

  Vp = CrtcState->CrtcID;
  if (Vp >= VOP2_VP_MAX) {
    return;
  }

  mHandoff[Vp].Vop2        = Vop2;
  mHandoff[Vp].Win         = Vop2FindWinByPhysID (Vop2, Vop2->VpPlaneMask[Vp].PrimaryPlaneId);
  mHandoff[Vp].Interfaces |= Interface;

  if (!mHandoffRegistered) {
    Status = gBS->LocateProtocol (&gExitBootServicesOsNotifyProtocolGuid, NULL, (VOID **)&Notify);
    if (!EFI_ERROR (Status)) {
      Status = Notify->RegisterHandler (Notify, Vop2HandoffOsHandler);
    }

    if (EFI_ERROR (Status) && (Status != EFI_ALREADY_STARTED)) {
      DEBUG ((DEBUG_WARN, "VOP2: handoff: cannot hook ExitBootServices (%r); Linux gets a running VP%u\n", Status, Vp));
      return;
    }

    mHandoffRegistered = TRUE;
  }

  mHandoff[Vp].Armed = TRUE;
}

EFI_STATUS
Vop2Enable (
  IN  ROCKCHIP_CRTC_PROTOCOL  *This,
  OUT DISPLAY_STATE           *DisplayState
  )
{
  CRTC_STATE  *CrtcState = &DisplayState->CrtcState;
  VOP2        *Vop2      = CrtcState->Private;
  UINT32      CfgDone    = CFG_DONE_EN | BIT (CrtcState->CrtcID) | (BIT (CrtcState->CrtcID) << 16);
  UINT32      VPOffset = CrtcState->CrtcID * 0x100;

 #if RK_VOP2_DIAG_READS
  {
    UINTN  VpBase = Vop2->BaseAddress + RK3568_VP0_DSP_CTRL + VPOffset;
    DEBUG ((DEBUG_ERROR,
      "[RK3576-VOP2] Vop2Enable VP%u: CfgDone=0x%08x VP0_DSP_CTRL=0x%08x (pre)\n",
      CrtcState->CrtcID, CfgDone, MmioRead32 (VpBase)));
    VOP2_DUMP_REG ("  HTOTAL_HS_END pre ", Vop2->BaseAddress + RK3568_VP0_DSP_HTOTAL_HS_END + VPOffset);
    VOP2_DUMP_REG ("  REG_CFG_DONE pre  ", Vop2->BaseAddress + RK3568_REG_CFG_DONE);
  }
 #endif

  /*
   * Disable VOP2 auto clock gating.
   *
   * SYS_AUTO_GATING_CTRL bit31 resets to 1, and so do its sub-gates:
   * port_dclk_gating_en, hdmi_pix_clk_gating_en, overlay_aclk_gating_en and
   * the rest.  Mainline clears the top-level bit unconditionally for every
   * VOP2 generation, RK3576 included, in vop2_enable():
   *
   *   "Disable auto gating, this is a workaround to avoid display image
   *    shift when a window enabled."
   *   (drivers/gpu/drm/rockchip/rockchip_drm_vop2.c)
   *
   * Nothing in this firmware ever wrote the register; Vop2Regs.h defined the
   * offset and no .c file used it.  That matters more here than the mainline
   * comment suggests: auto gating is an activity detector, not a config
   * field, so a boot where it gates a clock at the wrong moment reads back
   * bit-for-bit identical to a boot where it does not, which is exactly the
   * signature of the intermittent no-picture failure on this SoC.  The gates
   * it controls include the port dclk and the HDMI pixel clock, the two that
   * the dclk mux switch in DwHdmiQpLib stops and restarts.
   *
   * Written unmasked: this is a plain RW register, not a HIWORD one, and the
   * other bits are the per-domain sub-gates which follow the top-level bit.
   *
   * On RK3576 the top-level bit is not enough.  Bit 7 is a second, separate
   * detector, aclk_pre_auto_gating_en, that exists only on RK3528, RK3562
   * and RK3576, which is why mainline has no name for it: mainline's VOP2
   * support covers RK3568/RK3576/RK3588 and its RK3576 path simply never
   * learned about the bit.  The vendor BSP clears it for exactly those three
   * parts and states the symptom (rockchip_drm_vop2.c:4599):
   *
   *   "The aclk pre auto gating function may disable the aclk in some
   *    unexpected cases, which detected by hardware automatically.  For
   *    example, if the above function is enabled, the post scale function
   *    will be affected, resulting in abnormal display."
   *
   * This is the one difference found so far whose *nature* matches the
   * intermittency: a hardware idle detector on the post pipeline's aclk fires
   * or does not fire depending on when bus activity happens to start, the
   * timing generator keeps running on dclk either way, and the register file
   * reads back identically in both cases.
   */
  {
    UINT32  GateMask = RK3568_AUTO_GATING_EN;

    if (Vop2->Version == VOP_VERSION_RK3576) {
      GateMask |= RK3576_ACLK_PRE_AUTO_GATING_EN;
    }

    MmioWrite32 (
      Vop2->BaseAddress + RK3568_AUTO_GATING_CTRL,
      MmioRead32 (Vop2->BaseAddress + RK3568_AUTO_GATING_CTRL) & ~GateMask
      );
  }

  if (Vop2->Version == VOP_VERSION_RK3576) {
    //
    // Configure the three per-VP mixers, and clear SYS_PD_CTRL.
    //
    // mainline's vop2_setup_alpha() only touches a mixer from normalized_zpos
    // 1 upward, so a single-plane setup like ours leaves MIX0/MIX1/MIX2 at
    // whatever they reset to, values neither kernel documents.  The vendor
    // UEFI build that drives a clean picture on this silicon writes all three
    // explicitly, with the same four values each, and also writes SYS_PD_CTRL
    // as a plain zero (PD_ESMART powered, esmart_lb_mode 0).
    //
    // Recovered from that firmware's own MMIO trace, so these are the values
    // a working configuration uses, not a guess:
    //
    //   0x620/0x630/0x640  SRC_COLOR_CTRL  0x00FF01A1
    //   0x624/0x634/0x644  DST_COLOR_CTRL  0x00FF0060
    //   0x628/0x638/0x648  SRC_ALPHA_CTRL  0x00000020
    //   0x62C/0x63C/0x64C  DST_ALPHA_CTRL  0x00000074
    //   0x034              SYS_PD_CTRL     0x00000000
    //
    // Tried as a candidate for the black vertical stripes: it is the largest
    // block where we write nothing and the working firmware writes something.
    //
    {
      UINT32  Mix;

      for (Mix = 0; Mix < RK3576_OVL_MIX_NR; Mix++) {
        UINT32  Base = RK3576_OVL_MIX0_SRC_COLOR_CTRL
                       + CrtcState->CrtcID * RK3576_OVL_VP_OFFSET
                       + Mix * RK3576_OVL_MIX_STRIDE;

        Vop2Writel (Vop2->BaseAddress, Base + 0x0, 0x00FF01A1);
        Vop2Writel (Vop2->BaseAddress, Base + 0x4, 0x00FF0060);
        Vop2Writel (Vop2->BaseAddress, Base + 0x8, 0x00000020);
        Vop2Writel (Vop2->BaseAddress, Base + 0xC, 0x00000074);
      }

      Vop2Writel (Vop2->BaseAddress, RK3568_SYS_PD_CTRL, 0x00000000);
    }

    //
    // Take ACM out of bypass before the port is released.
    //
    // mainline's VOP2 driver never touches ACM.  The vendor BSP does it for
    // RK3576 VP0 on every crtc enable, and names the consequence of not doing
    // it (rockchip_drm_vop2.c:10270):
    //
    //   "For RK3576 VP0 enable ACM[bypass = 0] will lead to timing error,
    //    so enable ACM by default."
    //
    // Left at reset, ACM is an unconfigured post-processing block sitting in
    // the pixel path.  That fits the black vertical stripes this board has
    // shown for months (1 px wide, evenly spaced, full screen, independent
    // of content, and unchanged when the mode goes from 1920x1080 to
    // 2560x1440) after every VP, window, clock and HDMI register had
    // already been matched against both mainline and the working vendor
    // firmware without finding a difference.
    //
    // ACM has its own register window, far outside the RK3568_MAX_REG shadow,
    // so it must not go through Vop2Writel.
    //
    MmioWrite32 (RK3576_VOP2_ACM_BASE + RK3576_ACM_CTRL, 0);
    Vop2MaskWrite (
      Vop2->BaseAddress,
      RK3576_VP0_ACM_CTRL + VPOffset,
      EN_MASK,
      ACM_BYPASS_EN_SHIFT,
      0,
      FALSE
      );
  }

  /*
   * Clear STANDBY here, before HDMI setup runs.
   *
   * 586af04 moved this to DwHdmiQpSetup step [4c], after the DCLK_VP0 mux and
   * the PHY PLL lock, to close a window where VP0 scanned out on the
   * unprogrammed dclk_vp0_src.  That window is real.  Deferring the clear is
   * not a way to close it: a bisect on 2026-09-16 landed on 586af04 as the
   * commit that makes every boot die with
   *
   *   SError Exception  ESR=0xBF000002  EC=0x2F  ISS=0x01000002
   *
   * between HDMI setup steps [1b] and [2]: four boots, same place every
   * time, and the three commits after it inherited the failure.  e2a9d52,
   * one commit earlier, completes all 22 steps.
   *
   * The mechanism: with VP0 held in standby, it does not scan, so dclk_vp0
   * and the HDMI TX video clock domain it feeds are not running.  Step [1b]
   * writes PKTSCHED_PKT_EN and PKT_CONTROL0, which live in that domain, and
   * the access lands on an unclocked sub-block, an implementation-defined
   * bus error, delivered asynchronously a moment later as an SError.  The
   * crash is at the first touch of a video-domain HDMI register after VP0 was
   * left quiet, which is exactly where it appears.
   *
   * So the ordering constraint runs the other way: the HDMI controller needs
   * the pixel clock during its own setup.
   *
   * This restores the previous behaviour and leaves 586af04's other three
   * changes in place.  It does NOT fix the scanning-on-an-unprogrammed-clock
   * window; that needs dclk_vp0_src to be given a real rate, which is the
   * VPLL plan (source it from VPLL through the CRU) and what the vendor firmware in
   * dirty/ actually does (VPLL 594 MHz, CLKSEL_CON145 = 0x07FF0203). Until
   * that lands, a boot with a correct clock is worth more than a boot that
   * cannot reach the display code at all.
   *
   * Step [4c] still clears STANDBY after the mux switch; clearing it twice is
   * harmless.
   */
  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_CTRL + VPOffset,
    EN_MASK,
    STANDBY_EN_SHIFT,
    0,
    FALSE
    );

  Vop2Writel (Vop2->BaseAddress, RK3568_REG_CFG_DONE, CfgDone);

  if (CrtcState->dsc_enable) {
    Vop2DscCfgDone (This, DisplayState);
  }

  /*
   * Wait 20ms for shadow commit (CFG_DONE_IMD), then readback committed timing.
   * VP0 timing regs are at VOP2_BASE+0xC00 (confirmed by previous log).
   */
  //
  // The settle delay is deliberately NOT behind the diag flag.  It was added
  // to let the shadow commit land before reading the timing back, but it has
  // been in every image that ever produced a picture, so removing it is a
  // behaviour change and belongs in its own experiment, not bundled with
  // turning the reads off.
  //
  MicroSecondDelay (20 * 1000);
 #if RK_VOP2_DIAG_READS
  {
    UINTN  VpBase = Vop2->BaseAddress + RK3568_VP0_DSP_CTRL + VPOffset;
    DEBUG ((DEBUG_ERROR,
      "[RK3576-VOP2] Vop2Enable VP%u: post-commit:\n",
      CrtcState->CrtcID));
    DEBUG ((DEBUG_ERROR,
      "[RK3576-VOP2]   VP0_DSP_CTRL post @0x%08x = 0x%08x  (bit31=STANDBY)\n",
      (UINT32)(UINTN)VpBase, MmioRead32 (VpBase)));
    VOP2_DUMP_REG ("  HTOTAL_HS_END post", Vop2->BaseAddress + RK3568_VP0_DSP_HTOTAL_HS_END + VPOffset);
    VOP2_DUMP_REG ("  HACT_ST_END post  ", Vop2->BaseAddress + RK3568_VP0_DSP_HACT_ST_END + VPOffset);
    VOP2_DUMP_REG ("  VTOTAL_VS_END post", Vop2->BaseAddress + RK3568_VP0_DSP_VTOTAL_VS_END + VPOffset);
    VOP2_DUMP_REG ("  VACT_ST_END post  ", Vop2->BaseAddress + RK3568_VP0_DSP_VACT_ST_END + VPOffset);
    VOP2_DUMP_REG ("  REG_CFG_DONE post ", Vop2->BaseAddress + RK3568_REG_CFG_DONE);
  }
 #endif

#if RK_VOP2_DIAG_READS
  //
  // The overlay side, which is what actually decides whether anything reaches
  // the panel once the timing is right. Printed as one block so two boots can
  // be diffed directly; the failure is intermittent, so a single sample of
  // any of these proves nothing on its own.
  //
  // Esmart0 is the plane the GOP framebuffer is attached to. If REGION0_CTRL
  // bit 0 is clear, or YRGB_MST is not the framebuffer address the GOP printed,
  // the picture cannot appear no matter how good the HDMI side looks.
  //
  {
    UINTN  Base = Vop2->BaseAddress;

    DEBUG ((DEBUG_ERROR, "[RK3576-VOP2] overlay digest (VP%u):\n", CrtcState->CrtcID));
    VOP2_DUMP_REG ("  OVL_CTRL          ", Base + RK3568_OVL_CTRL);
    VOP2_DUMP_REG ("  OVL_LAYER_SEL     ", Base + RK3568_OVL_LAYER_SEL);
    VOP2_DUMP_REG ("  OVL_PORT_SEL      ", Base + RK3568_OVL_PORT_SEL);
    VOP2_DUMP_REG ("  ESMART0_CTRL0     ", Base + RK3568_ESMART0_CTRL0);
    VOP2_DUMP_REG ("  ESMART0_REG0_CTRL ", Base + RK3568_ESMART0_REGION0_CTRL);
    VOP2_DUMP_REG ("  ESMART0_YRGB_MST  ", Base + RK3568_ESMART0_REGION0_YRGB_MST);
    VOP2_DUMP_REG ("  ESMART0_VIR       ", Base + RK3568_ESMART0_REGION0_VIR);
    VOP2_DUMP_REG ("  ESMART0_ACT_INFO  ", Base + RK3568_ESMART0_REGION0_ACT_INFO);
    VOP2_DUMP_REG ("  ESMART0_DSP_INFO  ", Base + RK3568_ESMART0_REGION0_DSP_INFO);
    VOP2_DUMP_REG ("  ESMART0_DSP_ST    ", Base + RK3568_ESMART0_REGION0_DSP_ST);
  }
#endif

 #ifdef DEBUG_DUMP_REG
  Vop2DumpRegisters (DisplayState, Vop2FindWinByPhysID (Vop2, Vop2->VpPlaneMask[CrtcState->CrtcID].PrimaryPlaneId));
 #endif

  //
  // Stop the port at ExitBootServices when Linux's own driver will take the
  // screen (see "Handing a MIPI DSI screen over" above).  Every interface lit
  // on the port is recorded; the handler only acts on HDMI0 and MIPI0 and
  // leaves a port that fed anything else scanning.
  //
  if (Vop2->Version == VOP_VERSION_RK3576) {
    Vop2HandoffArm (Vop2, CrtcState, DisplayState->ConnectorState.OutputInterface);
  }

  return EFI_SUCCESS;
}

EFI_STATUS
Vop2Disable (
  IN  ROCKCHIP_CRTC_PROTOCOL  *This,
  OUT DISPLAY_STATE           *DisplayState
  )
{
  CRTC_STATE  *CrtcState = &DisplayState->CrtcState;
  VOP2        *Vop2      = CrtcState->Private;
  UINT32      VPOffset   = CrtcState->CrtcID * 0x100;
  UINT32      CfgDone    = CFG_DONE_EN | BIT (CrtcState->CrtcID) | (BIT (CrtcState->CrtcID) << 16);

  Vop2MaskWrite (
    Vop2->BaseAddress,
    RK3568_VP0_DSP_CTRL + VPOffset,
    EN_MASK,
    STANDBY_EN_SHIFT,
    1,
    FALSE
    );
  Vop2Writel (Vop2->BaseAddress, RK3568_REG_CFG_DONE, CfgDone);

  //
  // Already stopped by us: nothing to hand off at ExitBootServices.
  //
  if (CrtcState->CrtcID < VOP2_VP_MAX) {
    mHandoff[CrtcState->CrtcID].Armed      = FALSE;
    mHandoff[CrtcState->CrtcID].Interfaces = 0;
  }

  return EFI_SUCCESS;
}

STATIC ROCKCHIP_CRTC_PROTOCOL  mVop2 = {
  &mVop2RK3576,
  Vop2PreInit,
  Vop2Init,
  NULL,
  Vop2SetPlane,
  NULL,
  Vop2Enable,
  Vop2Disable,
  NULL,
  {
  },
  { },
  FALSE,
  FALSE,
  FALSE
};

EFI_STATUS
Vop2DxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  Handle;

  Handle = NULL;

  VOP2_TRACE ("Vop2DxeInitialize: ENTRY VOP2_BASE=0x%x\n", RK3588_VOP2_REG_BASE);
  VOP2_TRACE ("Vop2DxeInitialize: SOC=RK3576 NrVps=%u NrLayers=%u NrMixers=%u NrDscs=%u\n",
              mVop2RK3576.NrVps, mVop2RK3576.NrLayers,
              mVop2RK3576.NrMixers, mVop2RK3576.NrDscs);

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gRockchipCrtcProtocolGuid,
                  &mVop2,
                  NULL
                  );
  VOP2_TRACE ("Vop2DxeInitialize: InstallProtocol(CrtcProtocol) -> %r handle=%p\n",
              Status, Handle);
  ASSERT_EFI_ERROR (Status);

  return EFI_SUCCESS;
}
