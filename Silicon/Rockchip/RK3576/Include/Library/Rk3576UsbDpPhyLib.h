/** @file
 *
 *  RK3576 USB/DP combo PHY (USBDP PHY, 0x2B010000): the USB3 bring-up that
 *  UsbHcd does at ExitBootServices, the DisplayPort half's power, clocks and
 *  lane select (DisplayPort Alt Mode, docs/usbc-dp.md), and the DisplayPort
 *  link rate and drive levels for the firmware's own DP output
 *  (UsbcDpDisplayDxe).
 *
 *  Register sequences: mainline Linux drivers/phy/rockchip/phy-rockchip-usbdp.c
 *  (rk_udphy_init, rk_udphy_dplane_*, rk_udphy_dp_phy_configure,
 *  rk3576_udphy_cfgs).
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef RK3576_USBDP_PHY_LIB_H_
#define RK3576_USBDP_PHY_LIB_H_

#include <Uefi.h>
#include <Library/RockchipPlatformLib.h>

//
// PcdUsbcDpBootState: what UsbcDpDisplayDxe found and did at boot, for the
// drivers that run after it.  Zero, always with the setup option off, means
// it did not look: UsbHcd, the board's UsbPortPowerEnable and Usb2PhyResume
// and DwHdmiQpLib then behave exactly as without this option.
//
//   ACTIVE    DisplayPort Alt Mode was entered at boot and still is, the PHY
//             is up with two DP lanes and its LCPLL locked, PD_VO1 and the DP
//             clocks are on.  UsbHcd must not probe the FUSB302 (that resets
//             it and drops the PD contract), cycle VBUS or re-run the PHY
//             bring-up.  Cleared when the partner is unplugged.
//   FLIPPED   the plug is reversed (CC2).
//   HPD       the partner's HPD_State at entry.
//   MEASURED  the CC lines were measured at boot and VBUS set from it.
//   NO_DP     a sink without DisplayPort was there (FLIPPED: its plug).
//   SOURCE    a charger or a PC was there: no VBUS from us.
//   PIN       bits 15:8, the pin assignment letter ('C', 'D' or 'E').
//
#define USBC_DP_BOOT_ACTIVE     BIT0
#define USBC_DP_BOOT_FLIPPED    BIT1
#define USBC_DP_BOOT_HPD        BIT2
#define USBC_DP_BOOT_MEASURED   BIT3
#define USBC_DP_BOOT_NO_DP      BIT4
#define USBC_DP_BOOT_SOURCE     BIT5
#define USBC_DP_BOOT_PIN_SHIFT  8

/**
  Bring up the USBDP PHY for USB3 (and, with DpLanes, release the DP half's
  init reset; two pads are muxed to DP either way), mainline rk_udphy_init() for
  UDPHY_MODE_USB / UDPHY_MODE_DP_USB, retried when the LCPLL does not lock.
  MMIO and stalls only.

  @param[in]  Orientation  The plug orientation; Unknown tries both mappings.
  @param[in]  DpLanes      TRUE when DisplayPort Alt Mode was entered, or may
                           be later under the OS.

  @retval TRUE   LCPLL locked.
  @retval FALSE  It did not, or the reference clock is not 24 MHz.
**/
BOOLEAN
EFIAPI
Rk3576UsbDpPhyInit (
  IN USB_TYPEC_ORIENTATION  Orientation,
  IN BOOLEAN                DpLanes
  );

/**
  @retval TRUE  The PHY's LCPLL reports AFC and lock done.
**/
BOOLEAN
EFIAPI
Rk3576UsbDpPhyLcpllLocked (
  VOID
  );

/**
  Power PD_VOP (the parent of PD_VO1) if it is off.  Vop2Dxe does it at
  EndOfDxe; DisplayPort entered at boot needs it before that.

  @retval TRUE  PD_VOP is on.
**/
BOOLEAN
EFIAPI
Rk3576UsbDpPhyVopPowerOn (
  VOID
  );

/**
  The DP controller's clocks, PD_VO1 and the DP resets, and nothing in the
  PHY: what a driver under the OS needs before it can bring DisplayPort up
  for a monitor plugged in later.  Idempotent.

  @retval TRUE   PD_VO1 is on: DP0 and the VO1 GRF can be accessed.
  @retval FALSE  PD_VOP is off or PD_VO1 did not come up.
**/
BOOLEAN
EFIAPI
Rk3576UsbDpPhyDpPower (
  VOID
  );

/**
  The DP lanes disabled again and HPD no longer forced (the VO1 GRF bits back
  to their reset value), after Rk3576UsbDpPhyDpEnable.  Needs PD_VO1.
**/
VOID
EFIAPI
Rk3576UsbDpPhyDpRelease (
  VOID
  );

/**
  The DisplayPort side once the PHY is locked: Rk3576UsbDpPhyDpPower, the two
  DP lane enables, VO1_GRF lane select and AUX
  polarity, HPD forced high.  Idempotent.

  @retval TRUE   PD_VO1 is on and the DP controller can be accessed.
  @retval FALSE  PD_VOP is off or PD_VO1 did not come up; nothing in VO1
                 may be touched.
**/
BOOLEAN
EFIAPI
Rk3576UsbDpPhyDpEnable (
  IN BOOLEAN  Flip,
  IN BOOLEAN  PartnerHpd
  );

/**
  Set the DP link rate (rk_udphy_dp_phy_configure, set_rate): DP_CMN_RSTN
  low, link bandwidth, ROPLL spread spectrum, DP_CMN_RSTN high, wait for the
  ROPLL.  The DP controller's PHY interface must be in P3 around this.

  @param[in]  LinkRate  162000, 270000, 540000 or 810000 (DRM units, 10 kb/s).
  @param[in]  Ssc       Down-spread on.

  @retval EFI_SUCCESS            ROPLL locked.
  @retval EFI_INVALID_PARAMETER  Not one of the four rates.
  @retval EFI_TIMEOUT            ROPLL did not lock.
**/
EFI_STATUS
EFIAPI
Rk3576UsbDpPhyDpSetRate (
  IN UINT32   LinkRate,
  IN BOOLEAN  Ssc
  );

/**
  Set the drive levels of the DP lanes (rk_udphy_dp_phy_configure,
  set_voltages): the serializer clock inversion for the rate and the four
  TX driver registers per pad from mainline's RK3576 tables.

  @param[in]  Flip      Plug reversed: DP lanes 0/1 are on pads 0/1, else 2/3.
  @param[in]  LinkRate  As for Rk3576UsbDpPhyDpSetRate.
  @param[in]  Lanes     1 or 2.
  @param[in]  Swing     Voltage swing level per lane, 0..3.
  @param[in]  PreEmph   Pre-emphasis level per lane, 0..3; Swing + PreEmph <= 3.

  @retval EFI_SUCCESS            Written.
  @retval EFI_INVALID_PARAMETER  A level, the lane count or the rate is out of range.
**/
EFI_STATUS
EFIAPI
Rk3576UsbDpPhyDpSetVoltages (
  IN BOOLEAN      Flip,
  IN UINT32       LinkRate,
  IN UINT32       Lanes,
  IN CONST UINT8  *Swing,
  IN CONST UINT8  *PreEmph
  );

#endif // RK3576_USBDP_PHY_LIB_H_
