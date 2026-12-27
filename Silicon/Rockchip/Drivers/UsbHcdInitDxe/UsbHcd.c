/** @file

  Copyright 2017, 2020 NXP
  Copyright 2021, Jared McNeill <jmcneill@invisible.ca>
  Copyright (c) 2023, Mario Bălănică <mariobalanica02@gmail.com>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/NonDiscoverableDeviceRegistrationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/RockchipPlatformLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiLib.h>
#include <Library/Rk3576UsbDpPhyLib.h>

#include <Protocol/OhciDeviceProtocol.h>
#include <Protocol/Usb2HostController.h>

#include <Soc.h>
#include <VarStoreData.h>
#include "UsbHcd.h"

//
// The "USB-C DisplayPort" setup option (PcdUsbcDp), read at EndOfDxe when
// the variable store is up; ExitBootServices uses the cached value.
//
STATIC UINT8  mUsbcDp;

STATIC
VOID
XhciSetBeatBurstLength (
  IN  UINTN  UsbReg
  )
{
  DWC3  *Dwc3Reg;

  Dwc3Reg = (VOID *)(UsbReg + DWC3_REG_OFFSET);

  MmioAndThenOr32 (
    (UINTN)&Dwc3Reg->GSBusCfg0,
    ~USB3_ENABLE_BEAT_BURST_MASK,
    USB3_ENABLE_BEAT_BURST
    );

  MmioOr32 ((UINTN)&Dwc3Reg->GSBusCfg1, USB3_SET_BEAT_BURST_LIMIT);
}

STATIC
VOID
Dwc3SetFladj (
  IN  DWC3    *Dwc3Reg,
  IN  UINT32  Val
  )
{
  MmioOr32 (
    (UINTN)&Dwc3Reg->GFLAdj,
    GFLADJ_30MHZ_REG_SEL |
    GFLADJ_30MHZ (Val)
    );
}

STATIC
VOID
Dwc3SetMode (
  IN  DWC3    *Dwc3Reg,
  IN  UINT32  Mode
  )
{
  MmioAndThenOr32 (
    (UINTN)&Dwc3Reg->GCtl,
    ~(DWC3_GCTL_PRTCAPDIR (DWC3_GCTL_PRTCAP_OTG)),
    DWC3_GCTL_PRTCAPDIR (Mode)
    );
}

/**
  This function issues phy reset and core soft reset

  @param  Dwc3Reg      Pointer to DWC3 register.

**/
STATIC
VOID
Dwc3CoreSoftReset (
  IN  DWC3  *Dwc3Reg
  )
{
  //
  // Put core in reset before resetting PHY
  //
  MmioOr32 ((UINTN)&Dwc3Reg->GCtl, DWC3_GCTL_CORESOFTRESET);

  //
  // Assert USB3 PIPE PHY soft reset (standard DWC3 core reset sequence).
  // Asserted for all controllers; cleared below after 100ms settle.
  // Per-controller SS availability is handled in XhciCoreInit:
  // SUSPHY is set before Dwc3SetMode(HOST) for HS-only controllers.
  //
  MmioOr32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], DWC3_GUSB3PIPECTL_PHYSOFTRST);

  //
  // Assert USB2 PHY reset (GUsb2PhyCfg PHYSOFTRST).
  //
  MmioOr32 ((UINTN)&Dwc3Reg->GUsb2PhyCfg[0], DWC3_GUSB2PHYCFG_PHYSOFTRST);

  //
  // Wait 100ms for PHY analog circuits to fully settle in reset state.
  // Linux kernel dwc3_core_soft_reset() uses mdelay(100) here.
  //
  MicroSecondDelay (100 * 1000);

  //
  // Clear USB3 PHY reset (transient reset pulse completed).
  //
  MmioAnd32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], ~DWC3_GUSB3PIPECTL_PHYSOFTRST);

  //
  // Clear USB2 PHY reset.
  //
  MmioAnd32 ((UINTN)&Dwc3Reg->GUsb2PhyCfg[0], ~DWC3_GUSB2PHYCFG_PHYSOFTRST);

  MemoryFence ();

  //
  // Take core out of reset, PHYs are stable now
  //
  MmioAnd32 ((UINTN)&Dwc3Reg->GCtl, ~DWC3_GCTL_CORESOFTRESET);
}

/**
  This function performs low-level initialization of DWC3 Core

  @param  Dwc3Reg      Pointer to DWC3 register.

**/
STATIC
EFI_STATUS
Dwc3CoreInit (
  IN  DWC3  *Dwc3Reg
  )
{
  UINT32  Revision;
  UINT32  Reg;
  UINTN   Dwc3Hwparams1;

  Revision = MmioRead32 ((UINTN)&Dwc3Reg->GSnpsId);
  //
  // This should read as 0x5533, ascii of U3(DWC_usb3) followed by revision num
  //
  if ((Revision & DWC3_GSNPSID_MASK) != DWC3_SYNOPSYS_ID) {
    DEBUG ((DEBUG_ERROR, "This is not a DesignWare USB3 DRD Core.\n"));
    return EFI_NOT_FOUND;
  }

  Dwc3CoreSoftReset (Dwc3Reg);

  Reg  = MmioRead32 ((UINTN)&Dwc3Reg->GCtl);
  Reg &= ~DWC3_GCTL_SCALEDOWN_MASK;
  Reg &= ~DWC3_GCTL_DISSCRAMBLE;

  Dwc3Hwparams1 = MmioRead32 ((UINTN)&Dwc3Reg->GHwParams1);

  if (DWC3_GHWPARAMS1_EN_PWROPT (Dwc3Hwparams1) ==
      DWC3_GHWPARAMS1_EN_PWROPT_CLK)
  {
    Reg &= ~DWC3_GCTL_DSBLCLKGTNG;
  } else {
    DEBUG ((DEBUG_WARN, "No power optimization available.\n"));
  }

  if ((Revision & DWC3_RELEASE_MASK) < DWC3_RELEASE_190a) {
    Reg |= DWC3_GCTL_U2RSTECN;
  }

  MmioWrite32 ((UINTN)&Dwc3Reg->GCtl, Reg);

  return EFI_SUCCESS;
}

/**
  The PHY interface settings and quirks both roles want, once the port
  capability direction is set.
**/
STATIC
VOID
Dwc3CommonSetup (
  IN  UINTN    UsbReg,
  IN  BOOLEAN  SuperSpeedEnabled
  )
{
  DWC3  *Dwc3Reg;

  Dwc3Reg = (VOID *)(UsbReg + DWC3_REG_OFFSET);

  Dwc3SetFladj (Dwc3Reg, GFLADJ_30MHZ_DEFAULT);

  /* UTMI+ mode */
  MmioAndThenOr32 ((UINTN)&Dwc3Reg->GUsb2PhyCfg[0], ~DWC3_GUSB2PHYCFG_USBTRDTIM_MASK, DWC3_GUSB2PHYCFG_USBTRDTIM (5));
  MmioOr32 ((UINTN)&Dwc3Reg->GUsb2PhyCfg[0], DWC3_GUSB2PHYCFG_PHYIF);

  /* snps,dis_enblslpm_quirk */
  MmioAndThenOr32 ((UINTN)&Dwc3Reg->GUsb2PhyCfg[0], ~DWC3_GUSB2PHYCFG_ENBLSLPM, 0);
  /* snps,dis-u2-freeclk-exists-quirk */
  MmioAndThenOr32 ((UINTN)&Dwc3Reg->GUsb2PhyCfg[0], ~DWC3_GUSB2PHYCFG_U2_FREECLK_EXISTS, 0);
  /* snps,dis_u2_susphy_quirk */
  MmioAndThenOr32 ((UINTN)&Dwc3Reg->GUsb2PhyCfg[0], ~DWC3_GUSB2PHYCFG_SUSPHY, 0);
  /* snps,dis-del-phy-power-chg-quirk */
  MmioAndThenOr32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], ~DWC3_GUSB3PIPECTL_DEPOCHANGE, 0);
  /* snps,dis_rxdet_inp3_quirk (GUSB3PIPECTL bit 28):
   * Prevent SS Rx.Detect when the pipe PHY is in P3 (low-power / SS.Inactive)
   * state. Without this bit the DWC3 may repeatedly assert Rx.Detect on a
   * pipe that is transitioning through P3, causing false CCS events.
   * Present in the vendor DTS for usb_drd1; applied here to all controllers.
   * This does NOT disable initial SS link training from Polling state. */
  MmioOr32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], DWC3_GUSB3PIPECTL_DISRXDETINP3);
  /* snps,dis-tx-ipgap-linecheck-quirk */
  MmioOr32 ((UINTN)&Dwc3Reg->GUctl1, DWC3_GUCTL1_TX_IPGAP_LINECHECK_DIS);
  /* snps,parkmode-disable-ss-quirk */
  MmioOr32 ((UINTN)&Dwc3Reg->GUctl1, DWC3_GUCTL1_PARKMODE_DISABLE_SS);
  /* snps,parkmode-disable-hs-quirk */
  MmioOr32 ((UINTN)&Dwc3Reg->GUctl1, DWC3_GUCTL1_PARKMODE_DISABLE_HS);

  /* Set max speed.
   * DCFG[2:0] (DEVSPD) is reserved/unused in HOST mode per DWC3 spec, but
   * setting it to the controller's actual capability makes the intent clear. */
  MmioAndThenOr32 ((UINTN)&Dwc3Reg->DCfg, ~DCFG_SPEED_MASK,
                   SuperSpeedEnabled ? DCFG_SPEED_SS : DCFG_SPEED_HS);

  /* snps,dis-u1-entry-quirk and snps,dis-u2-entry-quirk:
   * Disable SS link U1/U2 entry via GUCTL3 (offset 0xC60C from UsbReg).
   * GUCTL3 is not in the DWC3 struct; use direct MMIO. */
  MmioOr32 (UsbReg + DWC3_GUCTL3_OFFSET,
             DWC3_GUCTL3_DIS_U1_ENTRY | DWC3_GUCTL3_DIS_U2_ENTRY);
}

STATIC
EFI_STATUS
XhciCoreInit (
  IN  UINTN    UsbReg,
  IN  BOOLEAN  SuperSpeedEnabled
  )
{
  EFI_STATUS  Status;
  DWC3        *Dwc3Reg;

  Dwc3Reg = (VOID *)(UsbReg + DWC3_REG_OFFSET);

  Status = Dwc3CoreInit (Dwc3Reg);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "Dwc3CoreInit Failed for controller 0x%x (0x%r) \n",
      UsbReg,
      Status
      ));

    return Status;
  }

  if (!SuperSpeedEnabled) {
    /*
     * Set SUSPHY before HOST mode so the SS port never enters Rx.Detect.
     *
     * Linux dwc3 pattern (dwc3_core_init before dwc3_set_prtcap):
     *   if (max_speed < USB_SPEED_SUPER) reg |= SUSPHY;
     *
     * DWC3 PG §6.2.4.5: "When SUSPHY=1, the USB3 PHY port is unconditionally
     * placed in P3 and the SS port enters SSDisabled. Useful when USB3 PHY is
     * not connected."  SUSPHY alone achieves this without PHYSOFTRST:
     * adding PHYSOFTRST while SUSPHY is pending creates a deadlock on an
     * uninitialised PHY: PIPE3 is held in hard reset so P3_ACK never
     * arrives, the LTSSM stays in Polling and the HS companion port is
     * blocked from enumerating the USB-A device.
     */
    MmioOr32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], DWC3_GUSB3PIPECTL_SUSPHY);
    DEBUG ((DEBUG_WARN,
      "[USB] DWC3@0x%08x: SUSPHY set pre-HOST (SS->SSDisabled; SS PHY unavailable)"
      ", HS-only\n", UsbReg));
  }

  Dwc3SetMode (Dwc3Reg, DWC3_GCTL_PRTCAP_HOST);

  /*
   * HS-only controller (SS PHY not available for this DWC3): clear PP on the
   * SS port immediately after SetMode(HOST).
   *
   * Why this is necessary:
   *   SUSPHY=1 requests that the PHY enter P3, but if the PHY has no reference
   *   clock, P3_ACK never arrives.  The DWC3 LTSSM starts Rx.Detect/Polling
   *   as soon as PRTCAPDIR=HOST is written, before SUSPHY can take effect.
   *
   *   XhciDxe's XhcHaltHC writes USBCMD.RS=0 then waits up to 16 ms for
   *   USBSTS.HCH=1.  DWC3 will not assert HCH while the SS LTSSM is actively
   *   training (Polling state), causing XhcHaltHC to time-out and
   *   XhcDriverBindingStart to fail for this controller.
   *
   *   Setting PORTSC[0].PP=0 (xHCI §4.15.2.1) unconditionally powers off the
   *   SS port at the xHCI layer, with no PHY cooperation needed.  The LTSSM stops
   *   immediately and DWC3 asserts HCH within microseconds of RS=0.
   *
   *   Note: XhciDxe's XhcResetHC (HCRST) will reset PORTSC back to defaults
   *   (PP=1) afterward, so the Polling LTSSM will restart post-HCRST.  The
   *   UsbHcProtocolNotify callback (fires after XhcRunHC via Install-
   *   ProtocolInterface) applies PP=0 a second time for the permanent fix.
   *   This is intentionally a two-stage approach.
   *
   *   RWC bits [23:17] must be written 0 to avoid accidentally clearing
   *   pending change bits on the HS companion port (port 1).
   */
  if (!SuperSpeedEnabled) {
    UINT8   CapLen = MmioRead8 (UsbReg);
    UINTN   OpBase = UsbReg + (UINTN)CapLen;
    UINT32  Ps     = MmioRead32 (OpBase + 0x400U);
    MmioWrite32 (OpBase + 0x400U,
                 Ps & ~((UINT32)(1u << 9) | (UINT32)(0x7Fu << 17)));  /* PP=0, RWC=0 */
    DEBUG ((DEBUG_WARN,
      "[USB] DWC3@0x%08x: PORTSC[0] PP cleared pre-XhciDxe (was 0x%08x now 0x%08x)"
      ": LTSSM stopped; XhcHaltHC will complete cleanly\n",
      UsbReg, Ps, MmioRead32 (OpBase + 0x400U)));
    /*
     * 20 ms settle: give the DWC3 internal FSM time to fully acknowledge the
     * PP=0 write and transition the SS port to Powered-Off before XhciDxe's
     * XhcHaltHC (RS=0 → wait HCH=1) runs.  Without this window, XhcHaltHC
     * may still see the LTSSM mid-transition and take much longer to assert
     * HCH, delaying XhcRunHC and shrinking the window in which UsbBusDxe can
     * observe CCS=1 on the HS companion port (PORTSC[1]).
     */
    MicroSecondDelay (20 * 1000);
  }

  Dwc3CommonSetup (UsbReg, SuperSpeedEnabled);

  return Status;
}

STATIC
VOID
DumpXhciPortsc (
  IN  UINTN  UsbReg
  )
{
  UINT8   CapLength;
  UINTN   OpBase;
  UINT32  HcSParams1;
  UINT32  MaxPorts;
  UINT32  Portsc;
  UINT32  Idx;

  CapLength  = MmioRead8 (UsbReg);           /* CAPLENGTH at CapBase+0, bits[7:0] */
  OpBase     = UsbReg + CapLength;
  HcSParams1 = MmioRead32 (UsbReg + 0x04);  /* HCSPARAMS1 at CapBase+0x04 */
  MaxPorts   = (HcSParams1 >> 24) & 0xFF;
  if (MaxPorts == 0 || MaxPorts > 16) {
    MaxPorts = 2;
  }

  DEBUG ((DEBUG_INFO,
    "XHCI[0x%lX]: CapLen=0x%x OpBase=0x%lX HCSPARAMS1=0x%08x MaxPorts=%d\n",
    UsbReg, CapLength, OpBase, HcSParams1, MaxPorts));
  Print (L"XHCI[0x%08x]: MaxPorts=%d\n", UsbReg, MaxPorts);

  for (Idx = 0; Idx < MaxPorts; Idx++) {
    Portsc = MmioRead32 (OpBase + 0x400 + Idx * 0x10);
    DEBUG ((DEBUG_INFO,
      "  PORTSC[%d]=0x%08x CCS=%d PED=%d PP=%d PLS=0x%x CSC=%d\n",
      Idx, Portsc,
      (Portsc >> 0) & 1,    /* CCS: Current Connect Status  */
      (Portsc >> 1) & 1,    /* PED: Port Enabled/Disabled   */
      (Portsc >> 9) & 1,    /* PP:  Port Power              */
      (Portsc >> 5) & 0xF,  /* PLS: Port Link State         */
      (Portsc >> 17) & 1    /* CSC: Connect Status Change   */
      ));
    Print (L"  PORTSC[%d]=0x%08x CCS=%d PP=%d PLS=0x%x\n",
      Idx, Portsc,
      (Portsc >> 0) & 1,
      (Portsc >> 9) & 1,
      (Portsc >> 5) & 0xF);
  }
}

EFIAPI
EFI_STATUS
InitializeXhciController (
  IN  NON_DISCOVERABLE_DEVICE  *This
  )
{
  EFI_STATUS            Status;
  EFI_PHYSICAL_ADDRESS  UsbReg = This->Resources->AddrRangeMin;

  DEBUG ((DEBUG_INFO, "XHCI: Initialize DWC3 at 0x%lX\n", UsbReg));

  Status = XhciCoreInit (UsbReg, TRUE);

  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "XHCI: Controller init Failed for 0x%lX (0x%r)\n",
      UsbReg,
      Status
      ));
    return EFI_DEVICE_ERROR;
  }

  //
  // Change beat burst and outstanding pipelined transfers requests
  //
  XhciSetBeatBurstLength (UsbReg);

  DumpXhciPortsc (UsbReg);

  return EFI_SUCCESS;
}

#pragma pack (1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  UINT32                      BaseAddress;
  EFI_DEVICE_PATH_PROTOCOL    End;
} OHCI_DEVICE_PATH;
#pragma pack ()

STATIC
EFI_STATUS
EFIAPI
RegisterOhciController (
  IN UINT32  BaseAddress
  )
{
  EFI_STATUS            Status;
  OHCI_DEVICE_PROTOCOL  *OhciDevice;
  OHCI_DEVICE_PATH      *OhciDevicePath;
  EFI_HANDLE            Handle;

  OhciDevice = (OHCI_DEVICE_PROTOCOL *)AllocateZeroPool (sizeof (*OhciDevice));
  if (OhciDevice == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  OhciDevice->BaseAddress = BaseAddress;

  OhciDevicePath = (OHCI_DEVICE_PATH *)CreateDeviceNode (
                                         HARDWARE_DEVICE_PATH,
                                         HW_VENDOR_DP,
                                         sizeof (*OhciDevicePath)
                                         );
  if (OhciDevicePath == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto FreeOhciDevice;
  }

  CopyGuid (&OhciDevicePath->Vendor.Guid, &gOhciDeviceProtocolGuid);

  /* Device paths must be unique */
  OhciDevicePath->BaseAddress = OhciDevice->BaseAddress;

  SetDevicePathNodeLength (
    &OhciDevicePath->Vendor,
    sizeof (*OhciDevicePath) - sizeof (OhciDevicePath->End)
    );
  SetDevicePathEndNode (&OhciDevicePath->End);

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gEfiDevicePathProtocolGuid,
                  OhciDevicePath,
                  &gOhciDeviceProtocolGuid,
                  OhciDevice,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    goto FreeOhciDevicePath;
  }

  return EFI_SUCCESS;

FreeOhciDevicePath:
  FreePool (OhciDevicePath);
FreeOhciDevice:
  FreePool (OhciDevice);

  return Status;
}

/**
  This function gets registered as a callback to perform USB controller intialization

  @param  Event         Event whose notification function is being invoked.
  @param  Context       Pointer to the notification function's context.

**/
VOID
EFIAPI
UsbEndOfDxeCallback (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS  Status;
  UINT32      NumUsb2Controller;
  UINTN       XhciControllerAddrArraySize;
  UINT8       *XhciControllerAddrArrayPtr;
  UINT32      XhciControllerAddr;
  UINT32      EhciControllerAddr;
  UINT32      OhciControllerAddr;
  UINT32      Index;

  gBS->CloseEvent (Event);

  mUsbcDp = (FixedPcdGetBool (PcdUsbcDpSupported) && (PcdGet8 (PcdUsbcDp) != 0)) ? 1 : 0;
  if (mUsbcDp != 0) {
    DEBUG ((DEBUG_INFO, "UsbHcd: USB-C DisplayPort is on (setup), boot state 0x%x\n", PcdGet32 (PcdUsbcDpBootState)));
  }

  XhciControllerAddrArrayPtr  = PcdGetPtr (PcdDwc3BaseAddresses);
  XhciControllerAddrArraySize = PcdGetSize (PcdDwc3BaseAddresses);

  if (XhciControllerAddrArraySize % sizeof (UINT32) != 0) {
    DEBUG ((DEBUG_ERROR, "Invalid DWC3 address byte array size, skipping init.\n"));
    XhciControllerAddrArraySize = 0;
  }

  NumUsb2Controller = PcdGet32 (PcdNumEhciController);

  /* Enable USB PHYs */
  Usb2PhyResume ();

  UsbPortPowerEnable ();

  /* Register USB3 controllers.
   *
   * IMPORTANT: Do NOT rely solely on the NonDiscoverable init-callback
   * (InitializeXhciController) to initialize the DWC3 hardware.  In
   * practice the callback is only invoked by XhciDxe via PciIo->Attributes
   * for the FIRST registered controller; the second one (DWC3@0x23400000)
   * never received the callback, so it was left in reset.  Pre-initialize
   * every controller HERE, explicitly, before handing it to XhciDxe. */
  for (Index = 0; Index < XhciControllerAddrArraySize; Index += sizeof (UINT32)) {
    XhciControllerAddr = XhciControllerAddrArrayPtr[Index] |
                         XhciControllerAddrArrayPtr[Index + 1] << 8 |
                         XhciControllerAddrArrayPtr[Index + 2] << 16 |
                         XhciControllerAddrArrayPtr[Index + 3] << 24;

    /*
     * SS capability for RK3576/ROCK 4D:
     *   DWC3@0x23000000 (USB-C, DRD0) → Samsung USBDP combo PHY (u3phy0).
     *     UsbDpPhyDxe is RK3588-only and currently DISABLED for RK3576,
     *     so the SS PHY is not initialized → must run HS-only.
     *   DWC3@0x23400000 (USB-A, DRD1) → ComboPHY1 (Naneng).
     *     SS+HS when PcdComboPhy1Mode == COMBO_PHY_MODE_USB3 (default).
     *     HS-only when combphy1 is configured for PCIe or SATA (HII setting).
     */
    BOOLEAN  SsEnabled = (XhciControllerAddr == 0x23400000U) &&
                         (PcdGet32 (PcdComboPhy1Mode) == COMBO_PHY_MODE_USB3);

    Print (L"XHCI: init DWC3 @ 0x%08x (%s) ... ",
           XhciControllerAddr, SsEnabled ? L"SS+HS" : L"HS-only");
    DEBUG ((DEBUG_INFO, "XHCI: init DWC3 @ 0x%08x SsEnabled=%d\n",
            XhciControllerAddr, SsEnabled));

    Status = XhciCoreInit ((UINTN)XhciControllerAddr, SsEnabled);
    if (EFI_ERROR (Status)) {
      Print (L"FAILED (%r)\n", Status);
      DEBUG ((DEBUG_ERROR, "XHCI: DWC3 @ 0x%08x init failed: %r\n",
        XhciControllerAddr, Status));
    } else {
      XhciSetBeatBurstLength ((UINTN)XhciControllerAddr);
      Print (L"OK\n");
      DEBUG ((DEBUG_INFO, "XHCI: DWC3 @ 0x%08x init OK\n", XhciControllerAddr));
      DumpXhciPortsc ((UINTN)XhciControllerAddr);
    }

    /* Register with NULL InitFunc: DWC3 hardware is already initialized
     * above, so NonDiscoverablePciDeviceDxe just marks the device enabled. */
    Status = RegisterNonDiscoverableMmioDevice (
               NonDiscoverableDeviceTypeXhci,
               NonDiscoverableDeviceDmaTypeNonCoherent,
               NULL,
               NULL,
               1,
               XhciControllerAddr,
               PcdGet32 (PcdDwc3Size)
               );

    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "Failed to register XHCI device 0x%x, error %r\n",
        XhciControllerAddr,
        Status
        ));
    }
  }

  /* Register USB2 controllers */
  for (Index = 0; Index < NumUsb2Controller; Index++) {
    EhciControllerAddr = PcdGet32 (PcdEhciBaseAddress) +
                         (Index * (PcdGet32 (PcdEhciSize) + PcdGet32 (PcdOhciSize)));
    OhciControllerAddr = EhciControllerAddr + PcdGet32 (PcdOhciSize);

    Status = RegisterNonDiscoverableMmioDevice (
               NonDiscoverableDeviceTypeEhci,
               NonDiscoverableDeviceDmaTypeNonCoherent,
               NULL,
               NULL,
               1,
               EhciControllerAddr,
               PcdGet32 (PcdEhciSize)
               );

    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "Failed to register EHCI device 0x%x, error 0x%r \n",
        EhciControllerAddr,
        Status
        ));
    }

    Status = RegisterOhciController (OhciControllerAddr);

    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "Failed to register OHCI device 0x%x, error 0x%r \n",
        OhciControllerAddr,
        Status
        ));
    }
  }
}

/*
 * PcdDwc3BaseAddresses is a byte array of UINT32 controller base addresses.
 * Save the array pointer and size so the ReadyToBoot callback can re-dump
 * PORTSC after XhciDxe has started all controllers.
 */
STATIC UINT8   *gXhciAddrArray;
STATIC UINTN    gXhciAddrArraySize;

/* Registration token for gBS->LocateHandleBuffer(ByRegisterNotify, ...) */
STATIC VOID  *gUsb2HcRegistration;

/*
 * Bitmask tracking which gXhciAddrArray entries have already been matched by
 * UsbHcProtocolNotify.  Prevents the MaxPorts=2 tie (both DRD0 and DRD1 report
 * the same MaxPorts value) from causing every notification to match DRD0.
 * Bit N corresponds to gXhciAddrArray[N*4].  Set when matched; cleared only at
 * module load (static zero-init).
 */
STATIC UINTN  gXhciNotifiedMask = 0;

/*
 * RK3576 USB2PHY GRF status register addresses (absolute physical addresses).
 * utmi_ls   = bits[5:4]: 00=SE0/idle, 10=J(FS device), 01=K, 11=SE1
 * utmi_avalid = bit[1], utmi_bvalid = bit[0]
 *   GRF base 0x2602E000: u2phy0 status at +0x0080, u2phy1 status at +0x2080
 */
#define RK3576_U2PHY0_GRF_STATUS  0x2602E080UL
#define RK3576_U2PHY1_GRF_STATUS  0x26030080UL

/*
 * EFI_USB2_HC_PROTOCOL notification callback: functional fixup only.
 *
 * Fires synchronously inside XhcDriverBindingStart (at InstallProtocolInterface),
 * while XhciDxe is already emitting its own startup burst.  This callback must
 * produce ZERO debug output to avoid UART FIFO overflow that would swallow the
 * second controller's startup sequence.  All diagnostics go to ReadyToBoot.
 */
STATIC
VOID
EFIAPI
UsbHcProtocolNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS             Status;
  UINTN                  Count;
  EFI_HANDLE            *Handles;
  UINTN                  Hi;
  EFI_USB2_HC_PROTOCOL  *Usb2Hc;
  UINT8                  MaxSpeed;
  UINT8                  NumOfPort;
  UINT8                  Is64Bit;
  UINTN                  Index;
  UINTN                  MatchAddr;
  UINTN                  RawOpBase;
  UINT8                  RawCapLen;

  Count   = 0;
  Handles = NULL;
  Status  = gBS->LocateHandleBuffer (
                   ByRegisterNotify,
                   &gEfiUsb2HcProtocolGuid,
                   gUsb2HcRegistration,
                   &Count,
                   &Handles
                   );
  if (EFI_ERROR (Status) || (Count == 0) || (Handles == NULL)) {
    return;
  }

  for (Hi = 0; Hi < Count; Hi++) {
    Status = gBS->HandleProtocol (
                    Handles[Hi],
                    &gEfiUsb2HcProtocolGuid,
                    (VOID **)&Usb2Hc
                    );
    if (EFI_ERROR (Status)) {
      continue;
    }

    Status = Usb2Hc->GetCapability (Usb2Hc, &MaxSpeed, &NumOfPort, &Is64Bit);
    if (EFI_ERROR (Status)) {
      continue;
    }

    /*
     * Match this EFI_USB2_HC_PROTOCOL handle to its DWC3 MMIO base by
     * registration order.
     *
     * GetCapability() returns NumOfPort = number of USB2 HS ports (= 1 for
     * both DRD0 and DRD1).  HCSPARAMS1[31:24] is total xHCI ports including
     * SS (1 for DRD0 without UsbDpPhy, 2 for DRD1).  They count different
     * things, so comparing them produces an ambiguous or wrong match.
     *
     * XhciDxe calls InstallProtocolInterface in the same order as
     * RegisterNonDiscoverableMmioDevice was called, which follows
     * gXhciAddrArray order (DRD0=0x23000000 first, DRD1=0x23400000 second).
     * EFI_USB2_HC_PROTOCOL notifications therefore fire in that same order.
     * Claim the first unclaimed entry on each notification.
     */
    MatchAddr = 0;
    for (Index = 0; Index < gXhciAddrArraySize; Index += sizeof (UINT32)) {
      UINTN  ArrIdx = Index / sizeof (UINT32);
      if (!(gXhciNotifiedMask & (1u << ArrIdx))) {
        MatchAddr          = gXhciAddrArray[Index]                       |
                             (UINTN)gXhciAddrArray[Index + 1] << 8   |
                             (UINTN)gXhciAddrArray[Index + 2] << 16  |
                             (UINTN)gXhciAddrArray[Index + 3] << 24;
        gXhciNotifiedMask |= (1u << ArrIdx);
        break;
      }
    }

    if (MatchAddr == 0) {
      continue;
    }

    RawCapLen = MmioRead8 (MatchAddr);
    RawOpBase = MatchAddr + RawCapLen;

    /*
     * Keep this callback silent.  It fires synchronously inside XhciDxe's
     * InstallProtocolInterface, which is also emitting its own startup burst
     * (XhcCreateUsb3Hc, XhcResetHC, XhcInitSched lines).  Any DEBUG output
     * we add here competes for the 1.5 Mbaud UART FIFO and causes overflow
     * that swallows the second controller's entire startup sequence.
     *
     * Functional work only, no diagnostics.  Full register dumps happen in
     * UsbReadyToBootCallback after all XhciDxe/UsbBusDxe activity is done.
     */

    if (MatchAddr == 0x23000000U) {
      /*
       * DRD0 (0x23000000, USB-C): wait for stable device connection.
       *
       * Bus-powered portable HDDs go through an internal init cycle after
       * VBUS is applied: the USB bridge chip appears briefly, then disconnects
       * and reconnects once the storage layer (SATA spin-up, SCSI init) is
       * ready.  If BDS ConnectAll fires during this reconnect window the
       * xHCI Configure Endpoint command times out, the UsbBusDxe enumeration
       * fails, and no boot option is created for the drive.
       *
       * Poll PORTSC[0].CCS (bit 0) here for up to USB_CCS_POLL_MS milliseconds.
       * Once CCS=1 is seen, wait USB_CCS_STABLE_MS more for the bridge chip /
       * HDD spindle to complete its internal reset and present a stable
       * connection before UsbBusDxe starts enumeration.
       *
       * No debug output: this callback fires synchronously inside XhciDxe's
       * InstallProtocolInterface and must not flood the 1.5 Mbaud UART FIFO.
       */
#define USB_CCS_POLL_MS    FixedPcdGet32 (PcdUsbCDeviceWaitMs)   /* max wait for device to appear; 0 on a board that does not power the port */
#define USB_CCS_STABLE_MS  3000U   /* extra settle time once CCS=1     */
      /*
       * PcdUsbCDeviceWaitMs = 0 turns the whole wait off, the 3 s settle for
       * a device already present included: a board that sets 0 has no
       * device on this port worth waiting for at every boot.
       */
      if (USB_CCS_POLL_MS != 0) {
        UINTN   HsPortscAddr = RawOpBase + 0x0400U;  /* PORTSC[0] HS port */
        UINTN   PollMs;
        for (PollMs = 0; PollMs < USB_CCS_POLL_MS; PollMs++) {
          if ((MmioRead32 (HsPortscAddr) & 0x1U) != 0) {
            break;  /* device physically present, move to settle phase */
          }
          MicroSecondDelay (1000U);  /* 1 ms per iteration */
        }
        /* If a device was seen, give it time to finish its internal init */
        if ((MmioRead32 (HsPortscAddr) & 0x1U) != 0) {
          MicroSecondDelay (USB_CCS_STABLE_MS * 1000U);
        }
      }
    }

    if (MatchAddr == 0x23400000U) {
      if (PcdGet32 (PcdComboPhy1Mode) != COMBO_PHY_MODE_USB3) {
        /*
         * combphy1 not in USB3 mode (PCIe/SATA/unconnected): SS PHY
         * has no reference clock so Polling never completes.  Kill SS
         * port PP=0 and re-assert SUSPHY so UsbBusDxe sees CCS=0 on
         * port 0 and falls through cleanly to the HS companion port.
         * RWC bits [23:17] written 0 to preserve pending CSC/PEC on port 1.
         */
        UINTN  SsPortscAddr = RawOpBase + 0x0400U;
        UINT32 SsPortsc     = MmioRead32 (SsPortscAddr);
        MmioWrite32 (SsPortscAddr,
                     SsPortsc & ~((UINT32)(1u << 9) |      /* PP=0 */
                                  (UINT32)(0x7Fu << 17))); /* RWC=0 */
        MmioOr32 ((UINTN)(MatchAddr + 0xC2C0UL), DWC3_GUSB3PIPECTL_SUSPHY);
      }
      /*
       * combphy1 in USB3 mode: leave SS port alone.  XhciCoreInit did not
       * set SUSPHY, so the LTSSM is free to train.  A connected device will
       * have CCS=1 / PLS=Polling here; enumeration continues normally.
       */
    }
  }

  FreePool (Handles);
}

STATIC
VOID
EFIAPI
UsbReadyToBootCallback (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINTN                 Index;
  UINT32                Addr;
  UINT32                Sts;
  UINT8                 RawCapLen;
  UINT32                RawHcSParams1;
  UINT8                 RawMaxPorts;
  UINTN                 RawOpBase;
  UINT32                RawPortsc;
  UINT32                Pi;
  UINTN                 NumHandles;
  EFI_HANDLE           *HandleBuffer;

  gBS->CloseEvent (Event);

  DEBUG ((DEBUG_WARN, "\n[USB-RTB] === ReadyToBoot USB diagnostics ===\n"));

  /* 1. Count EFI_USB2_HC_PROTOCOL handles */
  NumHandles = 0;
  HandleBuffer = NULL;
  gBS->LocateHandleBuffer (
         ByProtocol, &gEfiUsb2HcProtocolGuid, NULL, &NumHandles, &HandleBuffer);
  DEBUG ((DEBUG_WARN,
    "[USB-RTB] EFI_USB2_HC_PROTOCOL handles: %u (expect 2)\n", (UINT32)NumHandles));
  if (HandleBuffer != NULL) {
    FreePool (HandleBuffer);
    HandleBuffer = NULL;
  }

  /* 2. Raw MMIO PORTSC dump: one line per port, always explicit.
   * Iterate in REVERSE so DRD1 (USB-A, last entry) prints first; the
   * UEFI menu can appear within ~6 lines and would otherwise cut DRD1 data.
   */
  DEBUG ((DEBUG_WARN, "[USB-RTB] --- Raw MMIO PORTSC ---\n"));
  for (Index = gXhciAddrArraySize - sizeof (UINT32);
       (INTN)Index >= 0;
       Index -= sizeof (UINT32)) {
    Addr = gXhciAddrArray[Index] |
           (UINT32)gXhciAddrArray[Index + 1] << 8 |
           (UINT32)gXhciAddrArray[Index + 2] << 16 |
           (UINT32)gXhciAddrArray[Index + 3] << 24;

    RawCapLen    = MmioRead8 (Addr);
    RawHcSParams1 = MmioRead32 (Addr + 0x04);
    RawOpBase    = Addr + RawCapLen;
    RawMaxPorts  = (RawHcSParams1 >> 24) & 0xFF;
    if (RawMaxPorts == 0 || RawMaxPorts > 4) {
      RawMaxPorts = 2;
    }

    DEBUG ((DEBUG_WARN, "[USB-RTB] 0x%08x CapLen=%d MaxPorts=%d\n",
      Addr, RawCapLen, RawMaxPorts));
    for (Pi = 0; Pi < RawMaxPorts; Pi++) {
      RawPortsc = MmioRead32 (RawOpBase + 0x400 + Pi * 0x10);
      DEBUG ((DEBUG_WARN,
        "[USB-RTB]   PORTSC[%u]=0x%08x CCS=%d PED=%d PP=%d PLS=0x%x CSC=%d\n",
        Pi, RawPortsc,
        (RawPortsc >>  0) & 1,   /* CCS */
        (RawPortsc >>  1) & 1,   /* PED */
        (RawPortsc >>  9) & 1,   /* PP  */
        (RawPortsc >>  5) & 0xF, /* PLS */
        (RawPortsc >> 17) & 1)); /* CSC */
    }

    /* DWC3 global register state at ReadyToBoot:
     * GUSB3PIPECTL[0] = UsbReg+0xC2C0, GUSB2PHYCFG[0] = UsbReg+0xC200
     * GDbgLtssm      = UsbReg+0xC164  (SS LTSSM debug state)
     */
    {
      UINT32 G3P = MmioRead32 (Addr + 0xC2C0U);
      UINT32 G2P = MmioRead32 (Addr + 0xC200U);
      UINT32 GLT = MmioRead32 (Addr + 0xC164U);
      UINT32 GCT = MmioRead32 (Addr + 0xC110U);
      DEBUG ((DEBUG_WARN,
        "[USB-RTB]   GCTL=0x%08x PRTCAP=%d  GUSB3PIPECTL=0x%08x PHYSOFTRST=%d DISRXDETINP3=%d SUSPHY=%d\n",
        GCT, (GCT >> 12) & 3,
        G3P, (G3P >> 31) & 1, (G3P >> 28) & 1, (G3P >> 17) & 1));
      DEBUG ((DEBUG_WARN,
        "[USB-RTB]   GUSB2PHYCFG=0x%08x PHYSOFTRST=%d SUSPHY=%d  GDbgLtssm=0x%08x LTDBSTATE=0x%x LTDBSUB=0x%x\n",
        G2P, (G2P >> 31) & 1, (G2P >> 6) & 1,
        GLT, (GLT >> 18) & 0xF, (GLT >> 22) & 0xF));
    }
  }

  /* 3. USB2PHY UTMI line-state, u2phy1 (USB-A) printed first */
  Sts = MmioRead32 (RK3576_U2PHY1_GRF_STATUS);
  DEBUG ((DEBUG_WARN,
    "[USB-RTB] u2phy1 GRF[0x80]=0x%08x utmi_ls=%d bvalid=%d avalid=%d\n",
    Sts, (Sts >> 4) & 3, Sts & 1, (Sts >> 1) & 1));

  Sts = MmioRead32 (RK3576_U2PHY0_GRF_STATUS);
  DEBUG ((DEBUG_WARN,
    "[USB-RTB] u2phy0 GRF[0x80]=0x%08x utmi_ls=%d bvalid=%d avalid=%d\n",
    Sts, (Sts >> 4) & 3, Sts & 1, (Sts >> 1) & 1));

  DEBUG ((DEBUG_WARN, "[USB-RTB] === done ===\n"));
}

/*
 * USB_GRF_USB3OTG0_CON1 (USB GRF 0x2601E000 + 0x30): the U3 port of DRD0, the
 * USB-C controller at 0x23000000. Mainline phy-rockchip-usbdp.c writes 0x1100
 * to enable it and 0x0188 to disable it (its usb3otg0_cfg macro lists them as
 * "disable, enable", but rk_udphy_u3_port_disable() passes its argument as the
 * enable flag, so the names read backwards; naneng-combphy's u3otg*_port_en
 * confirms 0x1100 = enabled).
 *
 * The board comes up with 0x0188, and then DRD0's xHCI reports MaxPorts = 1
 * while its USB3 Supported Protocol capability still says "ports from 2,
 * count 0". UEFI's XhciDxe and Linux skip a zero count; Windows' usbxhci
 * rejects it and fails the controller with STATUS_INVALID_PARAMETER (code 10).
 * With 0x1100 the capability reads "port 2, count 1", MaxPorts = 2, and it is
 * live (no controller reset needed).
 *
 * Written at ExitBootServices rather than at init: UEFI runs DRD0 HS-only
 * because the USBDP PHY is never initialised here, and that path works with
 * the port disabled. Measured on CM5-IO, 2026-10-01: with this written after
 * UEFI's USB init, Windows started XHC0 and enumerated a device on the USB-C
 * port. The SS port has no PHY behind it, so nothing will train at 5 Gb/s on
 * it; Linux rewrites this register itself from its usbdp driver.
 */
#define RK3576_USB_GRF_USB3OTG0_CON1  0x2601E030UL
#define RK3576_USB3OTG0_U3_PORT_EN    0x1100U
#define RK3576_USB3OTG0_U3_PORT_DIS   0x0188U

/**
  Say whether DRD0's SuperSpeed link trained, so each boot's log shows the
  USB-C port's speed instead of leaving it to be inferred from Windows'
  driver choice. Waits up to 300 ms for the DWC3 LTSSM to reach U0.
  Only called with the PHY locked: an SS PORTSC read without it is the
  synchronous external abort this PHY bring-up exists to prevent.
**/
STATIC
VOID
Rk3576UsbDpLogLink (
  VOID
  )
{
  STATIC CONST CHAR8  *CONST  Names[] = {
    "U0", "U1", "U2", "U3", "SS.Disabled", "Rx.Detect", "SS.Inactive", "Polling",
    "Recovery", "Hot Reset", "Compliance", "Loopback"
  };
  UINTN   Ms;
  UINT32  Ltssm;
  UINT32  State;
  UINT32  PortSc;

  State = 0xF;
  Ltssm = 0;
  for (Ms = 0; Ms <= 300; Ms++) {
    Ltssm = MmioRead32 (0x23000000UL + 0xC164);    // DRD0 GDBGLTSSM
    State = (Ltssm >> 22) & 0xF;                   // link state, 25:22
    if (State == 0) {
      break;
    }

    MicroSecondDelay (1000);
  }

  PortSc = MmioRead32 (0x23000000UL + 0x20 + 0x400 + 0x10);   // port 2 PORTSC
  DEBUG ((
    DEBUG_INFO,
    "UsbDpPhy: DRD0 SS link %a after %u ms (GDBGLTSSM 0x%08x), PORTSC2 0x%08x CCS=%u speed=%u\n",
    (State < ARRAY_SIZE (Names)) ? Names[State] : "?",
    Ms,
    Ltssm,
    PortSc,
    PortSc & 1,
    (PortSc >> 10) & 0xF
    ));
}

STATIC
VOID
EFIAPI
UsbExitBootServicesCallback (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINTN                  Index;
  UINTN                  Base;
  USB_TYPEC_ORIENTATION  Orientation;
  USB_TYPEC_DP_STATE     Dp;
  BOOLEAN                PhyUp;
  BOOLEAN                Flip;
  UINT32                 BootState;
  UINT32                 Flags;

  //
  // A plain dynamic PCD, so readable here.  UsbcDpDisplayDxe clears ACTIVE
  // when its monitor is unplugged, so what it says is at most 0.4 s old.
  //
  BootState = (mUsbcDp != 0) ? PcdGet32 (PcdUsbcDpBootState) : 0;

  //
  // DisplayPort Alt Mode entered at boot (UsbcDpDisplayDxe, for the
  // firmware's own picture on USB-C): the partner is in the alt mode, the
  // PHY runs with two DP lanes and the DP output may be the screen the OS
  // is handed.  Probing the FUSB302 again would reset it and drop the PD
  // contract, and the PHY bring-up would reset the DP half, so neither is
  // repeated; the state Windows gets is the same as when the alt mode is
  // entered here (docs/usbc-dp.md).  The PHY is brought up again only if
  // its LCPLL lost lock since boot.
  //
  if ((BootState & USBC_DP_BOOT_ACTIVE) != 0) {
    Flip        = (BootState & USBC_DP_BOOT_FLIPPED) != 0;
    Orientation = Flip ? UsbTypeCOrientationReverse : UsbTypeCOrientationNormal;
    PhyUp       = Rk3576UsbDpPhyLcpllLocked ();
    DEBUG ((DEBUG_INFO, "UsbHcd ExitBootServices: DP alt mode from boot kept, %a, LCPLL %a\n",
            Flip ? "flipped" : "unflipped", PhyUp ? "locked" : "NOT locked, PHY brought up again"));
    if (!PhyUp) {
      PhyUp = Rk3576UsbDpPhyInit (Orientation, TRUE);
    }

    if (PhyUp) {
      Rk3576UsbDpPhyDpEnable (Flip, (BootState & USBC_DP_BOOT_HPD) != 0);
    }

    goto PhyReady;
  }

  //
  // The U3 port only with its PHY running: an enabled SS port with nothing
  // behind it is what made Windows take the synchronous external abort. If
  // the PHY does not come up, leave the port disabled and let Windows fail
  // XHC0 (code 10) rather than bugcheck.
  //
  Orientation = UsbTypeCGetOrientation (0);

  //
  // DisplayPort Alt Mode (setup option): the board negotiates it with its
  // Type-C controller now, before the lanes are muxed.  With it off nothing
  // below differs from before.  Not again for a sink that had no DisplayPort
  // at boot and is still plugged in the same way, and never at the price of
  // its 5 V: it may be the disk the OS is started from.
  //
  Flip       = Orientation == UsbTypeCOrientationReverse;
  Dp.Active  = FALSE;
  Dp.Hpd     = FALSE;
  if (mUsbcDp != 0) {
    Flags = USB_TYPEC_DP_KEEP_VBUS;
    if (((BootState & USBC_DP_BOOT_NO_DP) != 0) && (Flip == ((BootState & USBC_DP_BOOT_FLIPPED) != 0))) {
      Flags |= USB_TYPEC_DP_CHECK_ONLY;
    }

    if (EFI_ERROR (UsbTypeCDpAltModeEnter (0, Flags, &Dp))) {
      Dp.Active = FALSE;
    }

    if (Dp.Active && (Orientation == UsbTypeCOrientationUnknown)) {
      Dp.Active = FALSE;
    }
  }

  //
  // With the option on the DP half's init reset is released and PD_VO1 is
  // powered whatever is plugged in, so that the OS's drivers (rkusbcpd,
  // maliwddm) can light a monitor that comes later without a PHY reset.
  //
  PhyUp = Rk3576UsbDpPhyInit (Orientation, mUsbcDp != 0);
  if (PhyUp && Dp.Active) {
    Rk3576UsbDpPhyDpEnable (Flip, Dp.Hpd);
  } else if (mUsbcDp != 0) {
    DEBUG ((DEBUG_INFO, "UsbHcd ExitBootServices: no DisplayPort on USB-C, PD_VO1 %a for a monitor plugged in later\n",
            Rk3576UsbDpPhyDpPower () ? "on" : "NOT on"));
  }

PhyReady:
  if (PhyUp) {
    MmioWrite32 (RK3576_USB_GRF_USB3OTG0_CON1,
                 (0xFFFFU << 16) | RK3576_USB3OTG0_U3_PORT_EN);
    //
    // DISRXDETINP3 off on DRD0. The init path sets it on every controller,
    // but mainline gives snps,dis_rxdet_inp3_quirk to DRD1 only, and Linux
    // runs DRD0 with GUSB3PIPECTL 0x010a0002 against our 0x110a0002. With
    // SUSPHY set the PHY sits in P3 during Rx.Detect, so with receiver
    // detection disabled in P3 the link never saw a device: 2026-10-17, an
    // NVMe enclosure on the correct (FUSB302-detected) lanes stayed in
    // Rx.Detect, PORTSC2 0x2A0.
    //
    MmioAnd32 (0x23000000UL + 0xC2C0, ~(UINT32)DWC3_GUSB3PIPECTL_DISRXDETINP3);

    //
    // Linux brings the PHY up before the DWC3 core; here the core was set
    // up first, HS-only, with its USB3 PIPE side suspended and no PHY
    // behind it. With the PHY now locked the link still never left
    // Rx.Detect, GDBGLTSSM reading exactly 0x4155065A on three boots, so
    // the core's PIPE side is reset to pick the PHY up. SUSPHY comes off
    // first (PHYSOFTRST with SUSPHY pending can deadlock, see the init
    // path) and goes back on afterwards, as Linux runs it.
    //
    {
      UINTN   Pipe;
      UINT32  Val;

      Pipe = 0x23000000UL + 0xC2C0;
      Val  = MmioRead32 (Pipe);
      MmioWrite32 (Pipe, Val & ~(UINT32)DWC3_GUSB3PIPECTL_SUSPHY);
      MicroSecondDelay (1000);
      MmioWrite32 (Pipe, (Val & ~(UINT32)DWC3_GUSB3PIPECTL_SUSPHY) | DWC3_GUSB3PIPECTL_PHYSOFTRST);
      MicroSecondDelay (10000);
      MmioWrite32 (Pipe, Val & ~(UINT32)DWC3_GUSB3PIPECTL_SUSPHY);
      MicroSecondDelay (1000);
      MmioWrite32 (Pipe, Val);
    }

    Rk3576UsbDpLogLink ();
  }

  //
  // Hand both PHY-suspend enables to the OS set, as Linux runs them.
  //
  // UEFI clears GUSB2PHYCFG.SUSPHY (the RK3588 vendor DT's
  // dis_u2_susphy_quirk) and leaves GUSB3PIPECTL.SUSPHY clear on DRD1 so its
  // SS link can train. Mainline rk3576.dtsi has neither susphy quirk, and on
  // CM5-IO under Linux both DRDs read GUSB2PHYCFG 0x00101448 and
  // GUSB3PIPECTL 0x..0a0002, bits 6 and 17 set; ours were 0x00101408 and
  // 0x11080002. The databook asks for SUSPHY=1 once the core is initialised.
  //
  // Without them, Windows bugchecked on every WinPE shutdown
  // (WHEA_INTERNAL_ERROR 9/0x11, a synchronous external abort): once UsbHub3
  // had put DRD1's SS link to the onboard hub into U3, usbxhci's read of
  // port 2's PORTSC (xHCI +0x430) faulted. Linux reads the same register in
  // the same U3 state without trouble. Measured 2026-10-03, n=1 dump.
  //
  for (Index = 0; Index + sizeof (UINT32) <= gXhciAddrArraySize; Index += sizeof (UINT32)) {
    Base = gXhciAddrArray[Index] |
           (UINTN)gXhciAddrArray[Index + 1] << 8 |
           (UINTN)gXhciAddrArray[Index + 2] << 16 |
           (UINTN)gXhciAddrArray[Index + 3] << 24;
    MmioOr32 (Base + DWC3_REG_OFFSET + 0x100, DWC3_GUSB2PHYCFG_SUSPHY);   // GUSB2PHYCFG(0)
    MmioOr32 (Base + DWC3_REG_OFFSET + 0x1C0, DWC3_GUSB3PIPECTL_SUSPHY);  // GUSB3PIPECTL(0)
  }

  //
  // What the OS gets on the USB-C controller: the DWC3 port capability
  // direction (GCTL 13:12, 1 = host, 2 = device, 3 = OTG) and the U3 port
  // enable. Windows has no DWC3 role switch, so host here is host for good.
  //
  {
    UINT32  Gctl;

    Gctl = MmioRead32 (0x23000000UL + 0xC110);
    DEBUG ((
      DEBUG_INFO,
      "UsbHcd ExitBootServices: DRD0 GCTL 0x%08x PRTCAP %a, USB3OTG0_CON1 0x%04x (U3 port %a)\n",
      Gctl,
      (((Gctl >> 12) & 3) == 1) ? "host" : (((Gctl >> 12) & 3) == 2) ? "device" : "otg/none",
      MmioRead32 (RK3576_USB_GRF_USB3OTG0_CON1) & 0xFFFF,
      ((MmioRead32 (RK3576_USB_GRF_USB3OTG0_CON1) & 0xFFFF) == RK3576_USB3OTG0_U3_PORT_EN) ? "enabled" : "disabled"
      ));
  }
}

EFI_STATUS
UsbHcdDeviceModeInit (
  IN     USB_TYPEC_ORIENTATION  Orientation,
  IN OUT BOOLEAN                *SuperSpeed
  )
{
  EFI_STATUS  Status;
  DWC3        *Dwc3Reg;

  Dwc3Reg = (VOID *)(USB_DRD0_BASE + DWC3_REG_OFFSET);

  //
  // PHY first, then the core, as Linux does it.  The U3 port only with its
  // PHY running, as at ExitBootServices above.
  //
  if (*SuperSpeed) {
    *SuperSpeed = Rk3576UsbDpPhyInit (Orientation, FALSE);
  }

  MmioWrite32 (
    RK3576_USB_GRF_USB3OTG0_CON1,
    (0xFFFFU << 16) | (*SuperSpeed ? RK3576_USB3OTG0_U3_PORT_EN : RK3576_USB3OTG0_U3_PORT_DIS)
    );

  Status = Dwc3CoreInit (Dwc3Reg);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (*SuperSpeed) {
    MmioAnd32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], ~(UINT32)DWC3_GUSB3PIPECTL_SUSPHY);
  } else {
    MmioOr32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], DWC3_GUSB3PIPECTL_SUSPHY);
  }

  Dwc3SetMode (Dwc3Reg, DWC3_GCTL_PRTCAP_DEVICE);
  Dwc3CommonSetup (USB_DRD0_BASE, *SuperSpeed);
  // Not on DRD0, see UsbExitBootServicesCallback.
  MmioAnd32 ((UINTN)&Dwc3Reg->GUsb3PipeCtl[0], ~(UINT32)DWC3_GUSB3PIPECTL_DISRXDETINP3);
  XhciSetBeatBurstLength (USB_DRD0_BASE);
  return EFI_SUCCESS;
}

VOID
UsbHcdDeviceModeOff (
  VOID
  )
{
  MmioWrite32 (RK3576_USB_GRF_USB3OTG0_CON1, (0xFFFFU << 16) | RK3576_USB3OTG0_U3_PORT_DIS);
}

/**
  The Entry Point of module. It follows the standard UEFI driver model.

  @param[in] ImageHandle   The firmware allocated handle for the EFI image.
  @param[in] SystemTable   A pointer to the EFI System Table.

  @retval EFI_SUCCESS      The entry point is executed successfully.
  @retval other            Some error occurs when executing this entry point.

**/
EFI_STATUS
EFIAPI
InitializeUsbHcd (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   EndOfDxeEvent;
  EFI_EVENT   ReadyToBootEvent;
  EFI_EVENT   ExitBootServicesEvent;

  gXhciAddrArray     = PcdGetPtr (PcdDwc3BaseAddresses);
  gXhciAddrArraySize = PcdGetSize (PcdDwc3BaseAddresses);
  if (gXhciAddrArraySize % sizeof (UINT32) != 0) {
    gXhciAddrArraySize = 0;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  UsbEndOfDxeCallback,
                  NULL,
                  &gEfiEndOfDxeEventGroupGuid,
                  &EndOfDxeEvent
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EfiCreateEventReadyToBootEx (
             TPL_CALLBACK,
             UsbReadyToBootCallback,
             NULL,
             &ReadyToBootEvent
             );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  UsbExitBootServicesCallback,
                  NULL,
                  &gEfiEventExitBootServicesGuid,
                  &ExitBootServicesEvent
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  /*
   * Register a notification that fires synchronously when XhciDxe installs
   * EFI_USB2_HC_PROTOCOL (inside XhcDriverBindingStart), before UsbBusDxe
   * connects.  The callback injects a port reset so that PRC=1 is set in
   * PORTSC when UsbBusDxe makes its first GetRootHubPortStatus call, ensuring
   * XhcInitializeDeviceSlot is called and device enumeration succeeds.
   */
  {
    EFI_EVENT  Usb2HcEvent;

    Status = gBS->CreateEvent (
                    EVT_NOTIFY_SIGNAL,
                    TPL_CALLBACK,
                    UsbHcProtocolNotify,
                    NULL,
                    &Usb2HcEvent
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Status = gBS->RegisterProtocolNotify (
                    &gEfiUsb2HcProtocolGuid,
                    Usb2HcEvent,
                    &gUsb2HcRegistration
                    );
  }

  if (!EFI_ERROR (Status)) {
    UsbDevicePortInstall ();
  }

  return Status;
}
