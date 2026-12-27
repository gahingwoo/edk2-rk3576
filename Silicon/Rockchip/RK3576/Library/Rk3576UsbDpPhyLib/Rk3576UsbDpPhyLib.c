/** @file
 *
 *  RK3576 USB/DP combo PHY: the USB3 bring-up, the DisplayPort half's power
 *  and lane select, and the DP link rate and drive levels.
 *
 *  The USB3 bring-up and the DP power/lane part were UsbHcd.c's (UsbHcd
 *  still runs them at ExitBootServices); they live here so that
 *  UsbcDpDisplayDxe can run the same code at boot.  Nothing in them changed
 *  in the move.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>
#include <Library/Rk3576UsbDpPhyLib.h>

/*
 * The USB3 half of the RK3576 USB/DP combo PHY (the PHY behind DRD0's U3
 * port), brought up the way mainline's phy-rockchip-usbdp.c rk_udphy_init()
 * does for UDPHY_MODE_USB. Addresses and bits are from mainline rk3576.dtsi,
 * clk-rk3576.c and rst-rk3576.c.
 *
 * Why: enabling DRD0's U3 port with no PHY behind it (above) made Windows
 * start XHC0, but every WinPE shutdown then bugchecked with
 * WHEA_INTERNAL_ERROR (9, 0x11): usbxhci's read of port 2's PORTSC, taken
 * while UsbHub3 suspended the root hub, was answered with a synchronous
 * external abort. The abort record carried 0x23000000; hiding XHC0 from the
 * OS made the bugcheck go away (2 of 2 runs, against 5 of 5 before).
 * With the PHY's PLL locked, the SS port has a PIPE clock behind it.
 *
 * The lanes follow the plug orientation the board library reads from its
 * Type-C controller (UsbTypeCGetOrientation: the FUSB302 on CM5-IO and
 * TaishanPi 3M); when it cannot say, both mappings are tried, see
 * Rk3576UsbDpPhyInit.
 */
#define RK3576_PMU1CRU_BASE           0x27220000UL
#define RK3576_PMU1CRU_GATE_CON0      (RK3576_PMU1CRU_BASE + 0x800)
#define RK3576_PMU1CRU_SOFTRST_CON00  (RK3576_PMU1CRU_BASE + 0xA00)
#define RK3576_PMU1CRU_SOFTRST_CON01  (RK3576_PMU1CRU_BASE + 0xA04)

#define UDPHY_PCLK_GATE               BIT12   // PCLK_USBDPPHY
#define UDPHY_IMMORTAL_GATE           BIT15   // CLK_USBDP_COMBO_PHY_IMMORTAL
#define UDPHY_RST_PMA_APB             BIT12   // SRST_P_USBDPPHY, SOFTRST_CON00
#define UDPHY_RST_INIT                BIT15   // SRST_USBDP_COMBO_PHY_INIT, SOFTRST_CON00
#define UDPHY_RST_CMN                 BIT0    // SOFTRST_CON01
#define UDPHY_RST_LANE                BIT1    // SOFTRST_CON01
#define UDPHY_RST_PCS_APB             BIT2    // SOFTRST_CON01

#define RK3576_PMU0_GRF_OSC_CON6      (0x26024000UL + 0x18)
#define CLK_PHY_REF_SRC_SEL           BIT4    // 0 = xin24m

#define RK3576_USBDPPHY_GRF_CON1      (0x2602C000UL + 0x0004)
#define UDPHY_GRF_LOW_PWRN            BIT13
#define UDPHY_GRF_RX_LFPS             BIT14

#define RK3576_UDPHY_PMA              (0x2B010000UL + 0x8000)
#define CMN_LANE_MUX_AND_EN_OFFSET    0x0288
#define CMN_DP_LANE_MUX_N(n)          (1U << ((n) + 4))
#define CMN_ANA_LCPLL_DONE_OFFSET     0x0350
#define CMN_ANA_LCPLL_LOCK_DONE       BIT7
#define CMN_ANA_LCPLL_AFC_DONE        BIT6

#define CMN_DP_RSTN_OFFSET            0x038C
#define CMN_DP_INIT_RSTN              BIT3

#define HIWORD(Mask, Val)             (((UINT32)(Mask) << 16) | (Val))


STATIC CONST UINT16  mUdphyInitSequence[][2] = {
  { 0x0104, 0x44 }, { 0x0234, 0xe8 }, { 0x0248, 0x44 }, { 0x028c, 0x18 },
  { 0x081c, 0xe5 }, { 0x0878, 0x00 }, { 0x0994, 0x1c }, { 0x0af0, 0x00 },
  { 0x181c, 0xe5 }, { 0x1878, 0x00 }, { 0x1994, 0x1c }, { 0x1af0, 0x00 },
  { 0x0428, 0x60 }, { 0x0d58, 0x33 }, { 0x1d58, 0x33 }, { 0x0990, 0x74 },
  { 0x0d64, 0x17 }, { 0x08c8, 0x13 }, { 0x1990, 0x74 }, { 0x1d64, 0x17 },
  { 0x18c8, 0x13 }, { 0x0d90, 0x40 }, { 0x0da8, 0x40 }, { 0x0dc0, 0x40 },
  { 0x0dd8, 0x40 }, { 0x1d90, 0x40 }, { 0x1da8, 0x40 }, { 0x1dc0, 0x40 },
  { 0x1dd8, 0x40 }, { 0x03c0, 0x30 }, { 0x03c4, 0x06 }, { 0x0e10, 0x00 },
  { 0x1e10, 0x00 }, { 0x043c, 0x0f }, { 0x0d2c, 0xff }, { 0x1d2c, 0xff },
  { 0x0d34, 0x0f }, { 0x1d34, 0x0f }, { 0x08fc, 0x2a }, { 0x0914, 0x28 },
  { 0x0a30, 0x03 }, { 0x0e38, 0x03 }, { 0x0ecc, 0x27 }, { 0x0ed0, 0x22 },
  { 0x0ed4, 0x26 }, { 0x18fc, 0x2a }, { 0x1914, 0x28 }, { 0x1a30, 0x03 },
  { 0x1e38, 0x03 }, { 0x1ecc, 0x27 }, { 0x1ed0, 0x22 }, { 0x1ed4, 0x26 },
  { 0x0048, 0x0f }, { 0x0060, 0x3c }, { 0x0064, 0xf7 }, { 0x006c, 0x20 },
  { 0x0070, 0x7d }, { 0x0074, 0x68 }, { 0x0af4, 0x1a }, { 0x1af4, 0x1a },
  { 0x0440, 0x3f }, { 0x10d4, 0x08 }, { 0x20d4, 0x08 }, { 0x00d4, 0x30 },
  { 0x0024, 0x6e },
};

STATIC CONST UINT16  mUdphy24mRefclkCfg[][2] = {
  { 0x0090, 0x68 }, { 0x0094, 0x68 }, { 0x0128, 0x24 }, { 0x012c, 0x44 },
  { 0x0130, 0x3f }, { 0x0134, 0x44 }, { 0x015c, 0xa9 }, { 0x0160, 0x71 },
  { 0x0164, 0x71 }, { 0x0168, 0xa9 }, { 0x0174, 0xa9 }, { 0x0178, 0x71 },
  { 0x017c, 0x71 }, { 0x0180, 0xa9 }, { 0x018c, 0x41 }, { 0x0190, 0x00 },
  { 0x0194, 0x05 }, { 0x01ac, 0x2a }, { 0x01b0, 0x17 }, { 0x01b4, 0x17 },
  { 0x01b8, 0x2a }, { 0x01c8, 0x04 }, { 0x01cc, 0x08 }, { 0x01d0, 0x08 },
  { 0x01d4, 0x04 }, { 0x01d8, 0x20 }, { 0x01dc, 0x01 }, { 0x01e0, 0x09 },
  { 0x01e4, 0x03 }, { 0x01f0, 0x29 }, { 0x01f4, 0x02 }, { 0x01f8, 0x02 },
  { 0x01fc, 0x29 }, { 0x0208, 0x2a }, { 0x020c, 0x17 }, { 0x0210, 0x17 },
  { 0x0214, 0x2a }, { 0x0224, 0x20 }, { 0x03f0, 0x0a }, { 0x03f4, 0x07 },
  { 0x03f8, 0x07 }, { 0x03fc, 0x0c }, { 0x0404, 0x12 }, { 0x0408, 0x1a },
  { 0x040c, 0x1a }, { 0x0410, 0x3f }, { 0x0ce0, 0x68 }, { 0x0ce8, 0xd0 },
  { 0x0cf0, 0x87 }, { 0x0cf8, 0x70 }, { 0x0d00, 0x70 }, { 0x0d08, 0xa9 },
  { 0x1ce0, 0x68 }, { 0x1ce8, 0xd0 }, { 0x1cf0, 0x87 }, { 0x1cf8, 0x70 },
  { 0x1d00, 0x70 }, { 0x1d08, 0xa9 }, { 0x0a3c, 0xd0 }, { 0x0a44, 0xd0 },
  { 0x0a48, 0x01 }, { 0x0a4c, 0x0d }, { 0x0a54, 0xe0 }, { 0x0a5c, 0xe0 },
  { 0x0a64, 0xa8 }, { 0x1a3c, 0xd0 }, { 0x1a44, 0xd0 }, { 0x1a48, 0x01 },
  { 0x1a4c, 0x0d }, { 0x1a54, 0xe0 }, { 0x1a5c, 0xe0 }, { 0x1a64, 0xa8 },
};

/**
  Bring up the USB3 half of the USBDP PHY. MMIO and stalls only, so it is
  safe in an ExitBootServices notification.
  (Was UsbHcd.c's Rk3576UsbDpPhyUsb3InitOnce.)

  @retval TRUE   LCPLL locked.
  @retval FALSE  It did not, or the reference clock is not 24 MHz.
**/
STATIC
BOOLEAN
Rk3576UsbDpPhyUsb3InitOnce (
  IN BOOLEAN  Flip,
  IN BOOLEAN  DpLanes
  )
{
  UINTN   Index;
  UINT32  Val;

  Val = 0;
  if ((MmioRead32 (RK3576_PMU0_GRF_OSC_CON6) & CLK_PHY_REF_SRC_SEL) != 0) {
    // Only the 24 MHz table is carried; the other parent is cpll-derived.
    DEBUG ((DEBUG_ERROR, "UsbDpPhy: refclk is not xin24m, not touching the PHY\n"));
    return FALSE;
  }

  // Clocks on (the gates are set-to-gate).
  MmioWrite32 (RK3576_PMU1CRU_GATE_CON0,
               HIWORD (UDPHY_PCLK_GATE | UDPHY_IMMORTAL_GATE, 0));

  // rk_udphy_reset_assert_all(), then 10 ms.
  MmioWrite32 (RK3576_PMU1CRU_SOFTRST_CON00,
               HIWORD (UDPHY_RST_PMA_APB | UDPHY_RST_INIT,
                       UDPHY_RST_PMA_APB | UDPHY_RST_INIT));
  MmioWrite32 (RK3576_PMU1CRU_SOFTRST_CON01,
               HIWORD (UDPHY_RST_CMN | UDPHY_RST_LANE | UDPHY_RST_PCS_APB,
                       UDPHY_RST_CMN | UDPHY_RST_LANE | UDPHY_RST_PCS_APB));
  MicroSecondDelay (10000);

  // RX LFPS for USB, then step 1: power on the PMA, release the APB resets.
  MmioWrite32 (RK3576_USBDPPHY_GRF_CON1, HIWORD (UDPHY_GRF_RX_LFPS, UDPHY_GRF_RX_LFPS));
  MmioWrite32 (RK3576_USBDPPHY_GRF_CON1, HIWORD (UDPHY_GRF_LOW_PWRN, UDPHY_GRF_LOW_PWRN));
  MmioWrite32 (RK3576_PMU1CRU_SOFTRST_CON00, HIWORD (UDPHY_RST_PMA_APB, 0));
  MmioWrite32 (RK3576_PMU1CRU_SOFTRST_CON01, HIWORD (UDPHY_RST_PCS_APB, 0));

  // Step 2: init sequence and the 24 MHz reference clock.
  for (Index = 0; Index < ARRAY_SIZE (mUdphyInitSequence); Index++) {
    MmioWrite32 (RK3576_UDPHY_PMA + mUdphyInitSequence[Index][0], mUdphyInitSequence[Index][1]);
  }

  for (Index = 0; Index < ARRAY_SIZE (mUdphy24mRefclkCfg); Index++) {
    MmioWrite32 (RK3576_UDPHY_PMA + mUdphy24mRefclkCfg[Index][0], mUdphy24mRefclkCfg[Index][1]);
  }

  // Step 3: lane mux, as mainline's rk_udphy_set_typec_default_mapping():
  // unflipped, lanes 0/1 carry USB and 2/3 are muxed to DP; flipped, the
  // other way round. No DP lane is enabled.
  MmioAndThenOr32 (
    RK3576_UDPHY_PMA + CMN_LANE_MUX_AND_EN_OFFSET,
    ~(UINT32)0xFF,
    Flip ? (CMN_DP_LANE_MUX_N (0) | CMN_DP_LANE_MUX_N (1))
         : (CMN_DP_LANE_MUX_N (2) | CMN_DP_LANE_MUX_N (3))
    );

  // DisplayPort Alt Mode entered (docs/usbc-dp.md): the DP half's init
  // reset released with the lanes muxed, as mainline rk_udphy_init does for
  // UDPHY_MODE_DP_USB.  Its link rate, lane enables and drive levels come
  // later (Rk3576UsbDpPhyDpEnable, the OS's display driver).
  if (DpLanes) {
    MmioOr32 (RK3576_UDPHY_PMA + CMN_DP_RSTN_OFFSET, CMN_DP_INIT_RSTN);
  }

  // Step 4: release init, 200 ns; step 5: release cmn and lane.
  MmioWrite32 (RK3576_PMU1CRU_SOFTRST_CON00, HIWORD (UDPHY_RST_INIT, 0));
  MicroSecondDelay (1);
  MmioWrite32 (RK3576_PMU1CRU_SOFTRST_CON01, HIWORD (UDPHY_RST_CMN | UDPHY_RST_LANE, 0));

  // Step 6: LCPLL lock. Mainline allows 100 ms; here locks have been
  // measured at 200 us, 48.8 ms and 99.6 ms, the last a hair under that
  // limit, so a failure at 100 ms may just be a slow lock. Allow 1 s and
  // log the time it took. The RX CDR lock mainline also polls needs a link
  // partner and only ever logs, so it is not waited for here.
  for (Index = 0; Index < 5000; Index++) {
    Val = MmioRead32 (RK3576_UDPHY_PMA + CMN_ANA_LCPLL_DONE_OFFSET);
    if (((Val & CMN_ANA_LCPLL_AFC_DONE) != 0) && ((Val & CMN_ANA_LCPLL_LOCK_DONE) != 0)) {
      DEBUG ((DEBUG_INFO, "UsbDpPhy: USB3 LCPLL locked (0x%02x) after %u us, %a\n",
              Val, Index * 200, Flip ? "flipped" : "unflipped"));
      return TRUE;
    }

    MicroSecondDelay (200);
  }

  DEBUG ((DEBUG_ERROR, "UsbDpPhy: USB3 LCPLL did not lock (0x%02x), %a\n",
          Val, Flip ? "flipped" : "unflipped"));
  return FALSE;
}

/**
  Rk3576UsbDpPhyUsb3InitOnce, retried.

  Mainline knows this PLL can fail to lock on the first attempt when earlier
  software already had it running, and answers with -EPROBE_DEFER so the
  whole init runs again (rk_udphy_status_check). It happened here on
  2026-10-03: a reset after a boot that had locked it (0xDE) gave 0x38 on
  the next one. Each attempt starts by asserting every PHY reset.
**/
BOOLEAN
EFIAPI
Rk3576UsbDpPhyInit (
  IN USB_TYPEC_ORIENTATION  Orientation,
  IN BOOLEAN                DpLanes
  )
{
  BOOLEAN  Flip;
  UINTN    Attempt;

  //
  // The lane mapping has to match the plug orientation, and it matters to
  // more than link training: on CM5-IO with a dock plugged in one way round
  // the LCPLL never locked with all four lanes muxed to USB (3 boots of 3,
  // 0x38), while the other way round it locked within 200 us.
  //
  // Ask the board (CM5-IO and TaishanPi 3M read their FUSB302 and leave Rp
  // on the attached line, or the chip reset; the caller asked). If it cannot
  // say, try the unflipped mapping and then the flipped one and keep
  // whichever locks.
  //
  for (Attempt = 1; Attempt <= 4; Attempt++) {
    if (Orientation == UsbTypeCOrientationUnknown) {
      Flip = (Attempt % 2) == 0;
    } else {
      // Known: retry that mapping (mainline retries a failed lock too).
      Flip = Orientation == UsbTypeCOrientationReverse;
    }

    if (Rk3576UsbDpPhyUsb3InitOnce (Flip, DpLanes)) {
      if (Attempt > 1) {
        DEBUG ((DEBUG_INFO, "UsbDpPhy: locked on attempt %u\n", Attempt));
      }

      return TRUE;
    }

    if ((MmioRead32 (RK3576_PMU0_GRF_OSC_CON6) & CLK_PHY_REF_SRC_SEL) != 0) {
      return FALSE;   // not a lock problem; retrying will not help
    }
  }

  return FALSE;
}

/*
 * The DisplayPort side of DisplayPort Alt Mode, once the PHY is locked:
 * what mainline's rk_udphy_dp_phy_power_on and the DP controller's clock
 * and power framework would have done before the display driver starts.
 * The display driver (wddm-mali, docs/dev/USBC-DP.md) does the rest: link
 * rate and drive levels on the PHY, AUX, EDID, link training, the video
 * stream and VOP2 VP1.
 *
 *   PD_VO1     the DP controller's power domain (pm-domains.c
 *              rk3576_pm_domains[RK3576_PD_VO1]: power bit 14, idle
 *              request bit 12, clock ungate 0x7000), a child of PD_VOP.
 *              Its handshake needs aclk/hclk/pclk_vo1_root and the HDCP1
 *              clocks on (rk3576.dtsi power-domain@RK3576_PD_VO1).
 *   CRU        GATE_CON67 bits 1-3 (aclk/hclk/pclk_vo1_root) and 15
 *              (clk_aux16mhz_0); GATE_CON68 bits 0, 1 (aclk/pclk_dp0), 2
 *              (VO1 GRF, TRM) and 4, 5 (aclk/hclk_hdcp1); CLKSEL_CON161
 *              [7:0] = 73, GPLL 1188 MHz / 74 = 16.05 MHz for the AUX
 *              clock (its reset value, written to be sure); SRST_DP0
 *              (SOFTRST_CON68 bit 0) and SRST_DP0_PIXELCLK /
 *              SRST_PHY_DP0_TX (SOFTRST_CON78 bits 1, 2) released.
 *   PMA 0x288  the DP lane enables: two lanes, on the two pads muxed to DP
 *              (dp_lane_sel normal {2, 3}, flipped {0, 1}).
 *   VO1 GRF    SOC_CON0 [7:0] which DP lane drives each PHY pad, bits 8/9
 *              AUX polarity (inverted when flipped), bits 10/11 HPD from
 *              software and its level (mainline rk3576 udphy cfg:
 *              dp_lane_reg, hpd_trigger).
 *
 * HPD is forced high whenever the partner took the configuration, whatever
 * its HPD_State said: an adapter whose monitor comes up late would
 * otherwise never be seen where nobody hears its Attentions.  The
 * display driver trusts AUX, not HPD (docs/usbc-dp.md).
 */
#define RK3576_CRU_GATE_CON67         0x2720090CUL
#define RK3576_CRU_GATE_CON68         0x27200910UL
#define RK3576_CRU_CLKSEL_CON161      0x27200584UL
#define RK3576_CRU_SOFTRST_CON68      0x27200B10UL
#define RK3576_CRU_SOFTRST_CON78      0x27200B38UL
#define RK3576_VO1_GRF_SOC_CON0       0x26036000UL
#define RK3576_PMU_BASE_DP            0x27380000UL
#define PMU_REQ                       0x110
#define PMU_ACK                       0x120
#define PMU_IDLE                      0x128
#define PMU_CLK_UNGATE                0x140
#define PMU_PWR                       0x210
#define PMU_REPAIR_STATUS             0x570
#define PD_VOP_BIT                    BIT11
#define PD_VO1_PWR                    BIT14
#define PD_VO1_REQ                    BIT12
#define PD_VO1_UNGATE                 0x7000U
#define PD_VOP_REQ                    0x6000U
#define PD_VOP_UNGATE                 0x6000U

STATIC
BOOLEAN
Rk3576PmuWait (
  IN UINT32  Offset,
  IN UINT32  Mask,
  IN UINT32  Expected
  )
{
  UINTN  Us;

  for (Us = 0; Us < 10000; Us += 10) {
    if ((MmioRead32 (RK3576_PMU_BASE_DP + Offset) & Mask) == Expected) {
      return TRUE;
    }

    MicroSecondDelay (10);
  }

  return FALSE;
}

/*
 * PD_VOP, the parent of PD_VO1: pm-domains.c rk3576_pm_domains[RK3576_PD_VOP]
 * (power bit 11, idle request 0x6000, clock ungate 0x6000), the sequence
 * and bits of Vop2Rk3576.c's Rk3576PowerDomainOn.  Vop2Dxe powers it at
 * EndOfDxe; DisplayPort at boot needs it earlier.  A domain already on is
 * left alone.
 */
BOOLEAN
EFIAPI
Rk3576UsbDpPhyVopPowerOn (
  VOID
  )
{
  if ((MmioRead32 (RK3576_PMU_BASE_DP + PMU_REPAIR_STATUS) & PD_VOP_BIT) != 0) {
    return TRUE;
  }

  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_CLK_UNGATE, HIWORD (PD_VOP_UNGATE, PD_VOP_UNGATE));
  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_PWR, HIWORD (PD_VOP_BIT, 0));
  if (!Rk3576PmuWait (PMU_REPAIR_STATUS, PD_VOP_BIT, PD_VOP_BIT)) {
    MmioWrite32 (RK3576_PMU_BASE_DP + PMU_CLK_UNGATE, HIWORD (PD_VOP_UNGATE, 0));
    DEBUG ((DEBUG_ERROR, "UsbDpPhy DP: PD_VOP did not power up\n"));
    return FALSE;
  }

  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_REQ, HIWORD (PD_VOP_REQ, 0));
  if (!Rk3576PmuWait (PMU_ACK, PD_VOP_REQ, 0) || !Rk3576PmuWait (PMU_IDLE, PD_VOP_REQ, 0)) {
    DEBUG ((DEBUG_ERROR, "UsbDpPhy DP: PD_VOP bus did not leave idle\n"));
    return FALSE;
  }

  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_CLK_UNGATE, HIWORD (PD_VOP_UNGATE, 0));
  DEBUG ((DEBUG_INFO, "UsbDpPhy DP: PD_VOP powered on\n"));
  return TRUE;
}

STATIC
BOOLEAN
Rk3576Vo1PowerOn (
  VOID
  )
{
  if ((MmioRead32 (RK3576_PMU_BASE_DP + PMU_REPAIR_STATUS) & PD_VOP_BIT) == 0) {
    DEBUG ((DEBUG_ERROR, "UsbDpPhy DP: PD_VOP is off, not powering PD_VO1\n"));
    return FALSE;
  }

  if ((MmioRead32 (RK3576_PMU_BASE_DP + PMU_REPAIR_STATUS) & PD_VO1_PWR) != 0) {
    return TRUE;
  }

  // Vop2Rk3576.c Rk3576PowerDomainOn's steps, with PD_VO1's bits.
  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_CLK_UNGATE, HIWORD (PD_VO1_UNGATE, PD_VO1_UNGATE));
  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_PWR, HIWORD (PD_VO1_PWR, 0));
  if (!Rk3576PmuWait (PMU_REPAIR_STATUS, PD_VO1_PWR, PD_VO1_PWR)) {
    MmioWrite32 (RK3576_PMU_BASE_DP + PMU_CLK_UNGATE, HIWORD (PD_VO1_UNGATE, 0));
    DEBUG ((DEBUG_ERROR, "UsbDpPhy DP: PD_VO1 did not power up\n"));
    return FALSE;
  }

  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_REQ, HIWORD (PD_VO1_REQ, 0));
  if (!Rk3576PmuWait (PMU_ACK, PD_VO1_REQ, 0) || !Rk3576PmuWait (PMU_IDLE, PD_VO1_REQ, 0)) {
    DEBUG ((DEBUG_ERROR, "UsbDpPhy DP: PD_VO1 bus did not leave idle\n"));
    return FALSE;
  }

  MmioWrite32 (RK3576_PMU_BASE_DP + PMU_CLK_UNGATE, HIWORD (PD_VO1_UNGATE, 0));
  return TRUE;
}

BOOLEAN
EFIAPI
Rk3576UsbDpPhyDpPower (
  VOID
  )
{
  // Clocks first: the domain's power-up handshake runs on them.
  MmioWrite32 (RK3576_CRU_GATE_CON67, HIWORD (BIT1 | BIT2 | BIT3 | BIT15, 0));
  MmioWrite32 (RK3576_CRU_GATE_CON68, HIWORD (BIT0 | BIT1 | BIT2 | BIT4 | BIT5, 0));
  MmioWrite32 (RK3576_CRU_CLKSEL_CON161, HIWORD (0xFF, 73));
  if (!Rk3576Vo1PowerOn ()) {
    return FALSE;
  }

  MmioWrite32 (RK3576_CRU_SOFTRST_CON68, HIWORD (BIT0, 0));
  MmioWrite32 (RK3576_CRU_SOFTRST_CON78, HIWORD (BIT1 | BIT2, 0));
  return TRUE;
}

VOID
EFIAPI
Rk3576UsbDpPhyDpRelease (
  VOID
  )
{
  MmioWrite32 (RK3576_VO1_GRF_SOC_CON0, HIWORD (0x0FFF, 0));
  MmioAnd32 (RK3576_UDPHY_PMA + CMN_LANE_MUX_AND_EN_OFFSET, ~(UINT32)0x0F);
}

BOOLEAN
EFIAPI
Rk3576UsbDpPhyDpEnable (
  IN BOOLEAN  Flip,
  IN BOOLEAN  PartnerHpd
  )
{
  UINT32  LaneSel;

  if (!Rk3576UsbDpPhyDpPower ()) {
    return FALSE;
  }

  // Two DP lanes on the DP-muxed pads (dp_lane_sel[0..1]).
  MmioAndThenOr32 (RK3576_UDPHY_PMA + CMN_LANE_MUX_AND_EN_OFFSET, ~(UINT32)0x0F, Flip ? 0x03 : 0x0C);

  // DP lane k on pad dp_lane_sel[k]: normal lane 0 on pad 2, lane 1 on
  // pad 3; flipped lane 0 on pad 0, lane 1 on pad 1, AUX inverted.
  LaneSel = Flip ? ((0U << 0) | (1U << 2) | BIT8 | BIT9) : ((0U << 4) | (1U << 6));
  MmioWrite32 (RK3576_VO1_GRF_SOC_CON0, HIWORD (0x03FF, LaneSel));
  MmioWrite32 (RK3576_VO1_GRF_SOC_CON0, HIWORD (BIT10 | BIT11, BIT10 | BIT11));

  DEBUG ((
    DEBUG_INFO,
    "UsbDpPhy DP: PD_VO1 on, lanes 0x%02x, VO1_GRF_SOC_CON0 0x%04x, HPD forced high (partner says %a)\n",
    MmioRead32 (RK3576_UDPHY_PMA + CMN_LANE_MUX_AND_EN_OFFSET) & 0xFF,
    MmioRead32 (RK3576_VO1_GRF_SOC_CON0) & 0xFFFF,
    PartnerHpd ? "high" : "low"
    ));
  return TRUE;
}

BOOLEAN
EFIAPI
Rk3576UsbDpPhyLcpllLocked (
  VOID
  )
{
  UINT32  Val;

  Val = MmioRead32 (RK3576_UDPHY_PMA + CMN_ANA_LCPLL_DONE_OFFSET);
  return ((Val & CMN_ANA_LCPLL_AFC_DONE) != 0) && ((Val & CMN_ANA_LCPLL_LOCK_DONE) != 0);
}

/*
 * The DP half's link rate and drive levels: mainline
 * rk_udphy_dp_phy_configure() and rk_udphy_dp_set_voltage(), with the tables
 * of rk3576_udphy_cfgs (the RK3588 Type-C RBR/HBR table for RBR and HBR,
 * the HBR2 and HBR3 tables as they are; RK3576's dp_tx_ctrl_cfg and
 * dp_tx_ctrl_cfg_typec are the same four).
 *
 *   CMN_DP_LINK      cmn_reg00A3, [6:5] link bandwidth 0 RBR .. 3 HBR3
 *   CMN_SSC_EN       cmn_reg00B4, bit 1 ROPLL spread spectrum
 *   CMN_DP_RSTN      cmn_reg00E3, bit 2 DP_CMN_RSTN (bit 3 is DP_INIT_RSTN,
 *                    released by Rk3576UsbDpPhyInit)
 *   CMN_ANA_ROPLL    cmn_reg00D5, bit 1 lock done, bit 0 AFC done; mainline
 *                    polls it for 1 ms
 *   TRSV TX_CLK      trsv_reg0215 at 0x854 + 0x800 * pad, bit 1 serializer
 *                    clock inversion: set to the pad's mux (1, DP) at RBR and
 *                    HBR, clear at HBR2 and HBR3
 *   TRSV drive       trsv_reg0204..0207 at 0x810..0x81C + 0x800 * pad
 */
#define CMN_DP_LINK_OFFSET          0x028C
#define CMN_DP_TX_LINK_BW_SHIFT     5
#define CMN_DP_TX_LINK_BW_MASK      (3U << 5)
#define CMN_SSC_EN_OFFSET           0x02D0
#define CMN_ROPLL_SSC_EN            BIT1
#define CMN_DP_CMN_RSTN             BIT2
#define CMN_ANA_ROPLL_DONE_OFFSET   0x0354
#define CMN_ANA_ROPLL_LOCK_DONE     BIT1
#define CMN_ANA_ROPLL_AFC_DONE      BIT0
#define TRSV_ANA_TX_CLK_OFFSET(Pad) (0x0854 + (Pad) * 0x800)
#define LN_ANA_TX_SER_TXCLK_INV     BIT1
#define TRSV_TX_DRV_OFFSET(Pad)     (0x0810 + (Pad) * 0x800)

typedef struct {
  UINT8    Reg0204;
  UINT8    Reg0205;
  UINT8    Reg0206;
  UINT8    Reg0207;
} UDPHY_DP_TX_DRV;

// [swing][pre-emphasis], only Swing + PreEmph <= 3 is used.
STATIC CONST UDPHY_DP_TX_DRV  mDpTxDrvRbrHbrTypec[4][4] = {
  { { 0x20, 0x10, 0x42, 0xe5 }, { 0x26, 0x14, 0x42, 0xe5 }, { 0x29, 0x18, 0x42, 0xe5 }, { 0x2b, 0x1c, 0x43, 0xe7 } },
  { { 0x23, 0x10, 0x42, 0xe7 }, { 0x2a, 0x17, 0x43, 0xe7 }, { 0x2b, 0x1a, 0x43, 0xe7 }, { 0 } },
  { { 0x27, 0x10, 0x43, 0x67 }, { 0x2b, 0x17, 0x43, 0xe7 }, { 0 }, { 0 } },
  { { 0x29, 0x10, 0x43, 0xe7 }, { 0 }, { 0 }, { 0 } },
};

STATIC CONST UDPHY_DP_TX_DRV  mDpTxDrvHbr2[4][4] = {
  { { 0x21, 0x10, 0x42, 0xe5 }, { 0x26, 0x14, 0x42, 0xe5 }, { 0x26, 0x16, 0x43, 0xe5 }, { 0x2a, 0x19, 0x43, 0xe7 } },
  { { 0x24, 0x10, 0x42, 0xe7 }, { 0x2a, 0x17, 0x43, 0xe7 }, { 0x2b, 0x1a, 0x43, 0xe7 }, { 0 } },
  { { 0x28, 0x10, 0x42, 0xe7 }, { 0x2b, 0x17, 0x43, 0xe7 }, { 0 }, { 0 } },
  { { 0x28, 0x10, 0x43, 0xe7 }, { 0 }, { 0 }, { 0 } },
};

STATIC CONST UDPHY_DP_TX_DRV  mDpTxDrvHbr3[4][4] = {
  { { 0x21, 0x10, 0x42, 0xe5 }, { 0x26, 0x14, 0x42, 0xe5 }, { 0x26, 0x16, 0x43, 0xe5 }, { 0x29, 0x18, 0x43, 0xe7 } },
  { { 0x24, 0x10, 0x42, 0xe7 }, { 0x2a, 0x18, 0x43, 0xe7 }, { 0x2b, 0x1b, 0x43, 0xe7 }, { 0 } },
  { { 0x27, 0x10, 0x42, 0xe7 }, { 0x2b, 0x18, 0x43, 0xe7 }, { 0 }, { 0 } },
  { { 0x28, 0x10, 0x43, 0xe7 }, { 0 }, { 0 }, { 0 } },
};

//
// DP link bandwidth code for the PHY (DP_BW_RBR .. DP_BW_HBR3), or -1.
//
STATIC
INTN
UdphyDpBw (
  IN UINT32  LinkRate
  )
{
  switch (LinkRate) {
    case 162000: return 0;
    case 270000: return 1;
    case 540000: return 2;
    case 810000: return 3;
    default:     return -1;
  }
}

EFI_STATUS
EFIAPI
Rk3576UsbDpPhyDpSetRate (
  IN UINT32   LinkRate,
  IN BOOLEAN  Ssc
  )
{
  INTN    Bw;
  UINTN   Us;
  UINT32  Val;

  Bw = UdphyDpBw (LinkRate);
  if (Bw < 0) {
    return EFI_INVALID_PARAMETER;
  }

  MmioAnd32 (RK3576_UDPHY_PMA + CMN_DP_RSTN_OFFSET, ~(UINT32)CMN_DP_CMN_RSTN);
  MmioAndThenOr32 (
    RK3576_UDPHY_PMA + CMN_DP_LINK_OFFSET,
    ~(UINT32)CMN_DP_TX_LINK_BW_MASK,
    (UINT32)Bw << CMN_DP_TX_LINK_BW_SHIFT
    );
  MmioAndThenOr32 (
    RK3576_UDPHY_PMA + CMN_SSC_EN_OFFSET,
    ~(UINT32)CMN_ROPLL_SSC_EN,
    Ssc ? CMN_ROPLL_SSC_EN : 0
    );
  MmioOr32 (RK3576_UDPHY_PMA + CMN_DP_RSTN_OFFSET, CMN_DP_CMN_RSTN);

  // Mainline polls for 1 ms; allow 10 ms, and say how long it took.
  Val = 0;
  for (Us = 0; Us < 10000; Us += 10) {
    Val = MmioRead32 (RK3576_UDPHY_PMA + CMN_ANA_ROPLL_DONE_OFFSET);
    if (((Val & CMN_ANA_ROPLL_LOCK_DONE) != 0) && ((Val & CMN_ANA_ROPLL_AFC_DONE) != 0)) {
      DEBUG ((DEBUG_INFO, "UsbDpPhy DP: ROPLL locked for %u Mb/s after %u us%a\n",
              LinkRate / 100, Us, Ssc ? ", SSC" : ""));
      return EFI_SUCCESS;
    }

    MicroSecondDelay (10);
  }

  DEBUG ((DEBUG_ERROR, "UsbDpPhy DP: ROPLL did not lock for %u Mb/s (0x%02x)\n", LinkRate / 100, Val));
  return EFI_TIMEOUT;
}

EFI_STATUS
EFIAPI
Rk3576UsbDpPhyDpSetVoltages (
  IN BOOLEAN      Flip,
  IN UINT32       LinkRate,
  IN UINT32       Lanes,
  IN CONST UINT8  *Swing,
  IN CONST UINT8  *PreEmph
  )
{
  CONST UDPHY_DP_TX_DRV  (*Table)[4];
  CONST UDPHY_DP_TX_DRV  *Drv;
  INTN                   Bw;
  UINT32                 Lane;
  UINT32                 Pad;

  Bw = UdphyDpBw (LinkRate);
  if ((Bw < 0) || (Lanes == 0) || (Lanes > 2)) {
    return EFI_INVALID_PARAMETER;
  }

  for (Lane = 0; Lane < Lanes; Lane++) {
    if ((Swing[Lane] > 3) || (PreEmph[Lane] > 3) || (Swing[Lane] + PreEmph[Lane] > 3)) {
      return EFI_INVALID_PARAMETER;
    }
  }

  Table = (Bw <= 1) ? mDpTxDrvRbrHbrTypec : (Bw == 2) ? mDpTxDrvHbr2 : mDpTxDrvHbr3;

  for (Lane = 0; Lane < Lanes; Lane++) {
    // dp_lane_sel: normal {2, 3}, flipped {0, 1} (rk_udphy_set_typec_default_mapping).
    Pad = Flip ? Lane : Lane + 2;

    MmioAndThenOr32 (
      RK3576_UDPHY_PMA + TRSV_ANA_TX_CLK_OFFSET (Pad),
      ~(UINT32)LN_ANA_TX_SER_TXCLK_INV,
      (Bw <= 1) ? LN_ANA_TX_SER_TXCLK_INV : 0
      );

    Drv = &Table[Swing[Lane]][PreEmph[Lane]];
    MmioWrite32 (RK3576_UDPHY_PMA + TRSV_TX_DRV_OFFSET (Pad) + 0x0, Drv->Reg0204);
    MmioWrite32 (RK3576_UDPHY_PMA + TRSV_TX_DRV_OFFSET (Pad) + 0x4, Drv->Reg0205);
    MmioWrite32 (RK3576_UDPHY_PMA + TRSV_TX_DRV_OFFSET (Pad) + 0x8, Drv->Reg0206);
    MmioWrite32 (RK3576_UDPHY_PMA + TRSV_TX_DRV_OFFSET (Pad) + 0xC, Drv->Reg0207);
  }

  return EFI_SUCCESS;
}
