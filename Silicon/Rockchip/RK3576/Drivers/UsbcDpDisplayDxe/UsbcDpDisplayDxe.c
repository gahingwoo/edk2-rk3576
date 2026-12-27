/** @file
 *
 *  The firmware's own picture on a USB-C DisplayPort monitor.
 *
 *  With the setup option "USB-C DisplayPort" on (PcdUsbcDp) and DP0 among
 *  the board's display connectors, this driver enters DisplayPort Alt Mode
 *  at boot, before the GOP picks a connector:
 *
 *    1. UsbTypeCGetOrientation, UsbTypeCDpAltModeEnter: the board's FUSB302
 *       measures CC, sets VBUS for what is there, and negotiates PD and the
 *       alt mode (Rk3576Fusb302Pd.c).
 *    2. Rk3576UsbDpPhyInit / Rk3576UsbDpPhyDpEnable: the USBDP PHY with USB3
 *       and two DP lanes, PD_VO1, the DP clocks, lane select, HPD forced
 *       high: the same code UsbHcd runs at ExitBootServices.
 *    3. PcdUsbcDpBootState says so: UsbHcd then keeps this state at
 *       ExitBootServices (no second FUSB302 probe, which would reset the
 *       chip and drop the contract; no second PHY bring-up), the board's
 *       UsbPortPowerEnable leaves the USB-C VBUS alone, and DwHdmiQpLib does
 *       not treat HDMI as connected when its hot-plug never came.
 *    4. DP0 is set up (dw_dp_init_hw) and offered to LcdGraphicsOutputDxe as
 *       a connector: Detect reads the sink's DPCD, GetEdid its EDID over
 *       AUX, Enable trains the link and starts the stream; Vop2Dxe drives
 *       it from VP0 with a CRU pixel clock.
 *    5. Five times a second until ExitBootServices, UsbTypeCDpService: the
 *       partner's PD messages are answered, a monitor that comes back (its
 *       HPD rises again) gets its link and picture again, and one that is
 *       unplugged is given up: DP lanes off, HPD released, ACTIVE cleared,
 *       so that ExitBootServices looks at the port afresh.  A monitor
 *       plugged in while the firmware runs is not lit by the firmware; the
 *       OS gets it.
 *
 *  Anything short of an entered alt mode (no sink on USB-C, PD or the alt
 *  mode refused, the PHY not locking, PD_VO1 not coming up) installs no
 *  connector, and the boot goes on as without this driver.
 *
 *  Which screen: LcdGraphicsOutputDxe walks PcdDisplayConnectorsPriority
 *  and takes the first connector whose Detect succeeds: the DSI screen when
 *  the board has one attached, else HDMI when its hot-plug came up within
 *  DwHdmiQpLib's 5 s wait, else the USB-C DP monitor.  DP0 is never lit as a
 *  duplicate of HDMI or DSI (it needs VP0 with a CRU clock, they need VP0
 *  with theirs).
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>
#include <Library/Rk3576UsbDpPhyLib.h>
#include <Library/RockchipPlatformLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DrmModes.h>
#include <Library/MediaBusFormat.h>

#include "UsbcDpDisplay.h"

//
// How often the partner is looked after (the RK3588 boards' USB-C port has
// the same 200 ms), in 100 ns units.
//
#define USBC_DP_SERVICE_INTERVAL  (200 * 10000)

STATIC USBC_DP    mUsbcDp;
STATIC EFI_EVENT  mServiceEvent;

STATIC
EFI_STATUS
EFIAPI
UsbcDpConnectorPreInit (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  CONNECTOR_STATE  *ConnectorState;

  ConnectorState                  = &DisplayState->ConnectorState;
  ConnectorState->Type            = DRM_MODE_CONNECTOR_DisplayPort;
  ConnectorState->OutputInterface = VOP_OUTPUT_IF_DP0;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
UsbcDpConnectorInit (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  CONNECTOR_STATE  *ConnectorState;

  ConnectorState             = &DisplayState->ConnectorState;
  ConnectorState->OutputMode = ROCKCHIP_OUT_MODE_AAAA;
  ConnectorState->ColorSpace = V4L2_COLORSPACE_DEFAULT;
  return EFI_SUCCESS;
}

/**
  A DisplayPort sink answered on AUX (its DPCD, and a display behind a
  branch device).  HPD is not used: it is forced high once the partner took
  the alt mode configuration (an adapter's monitor may come up later than
  its HPD Attention, which nothing listens to).
**/
STATIC
EFI_STATUS
EFIAPI
UsbcDpConnectorDetect (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  USBC_DP          *Dp;
  CONNECTOR_STATE  *ConnectorState;
  EFI_STATUS       Status;

  Dp             = USBC_DP_FROM_CONNECTOR (This);
  ConnectorState = &DisplayState->ConnectorState;

  if (Dp->Gone) {
    return EFI_NOT_FOUND;
  }

  Dp->Busy = TRUE;
  Status   = DwDpReadCaps (Dp);
  Dp->Busy = FALSE;
  if (EFI_ERROR (Status)) {
    return EFI_NOT_FOUND;
  }

  //
  // What the link can carry at 24 bits per pixel: lanes * rate (DRM units,
  // 10 kb/s, which with 8b/10b is kB/s per lane) / 3 bytes = kHz.  The
  // preferred mode is chosen from the EDID within this (IsDisplayModeSupported).
  //
  ConnectorState->MaxPixelClock = Dp->MaxLanes * Dp->MaxRate / 3;
  DEBUG ((DEBUG_INFO, "UsbcDp: modes up to %u kHz\n", ConnectorState->MaxPixelClock));
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
UsbcDpConnectorGetEdid (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  USBC_DP          *Dp;
  CONNECTOR_STATE  *ConnectorState;
  EFI_STATUS       Status;

  Dp             = USBC_DP_FROM_CONNECTOR (This);
  ConnectorState = &DisplayState->ConnectorState;

  if (Dp->Gone) {
    return EFI_NOT_FOUND;
  }

  Dp->Busy = TRUE;
  Status   = Dp->Present ? EFI_SUCCESS : DwDpReadCaps (Dp);
  if (!EFI_ERROR (Status)) {
    if (ConnectorState->MaxPixelClock == 0) {
      ConnectorState->MaxPixelClock = Dp->MaxLanes * Dp->MaxRate / 3;
    }

    Status = DwDpReadEdid (Dp, ConnectorState->Edid, sizeof (ConnectorState->Edid));
  }

  Dp->Busy = FALSE;
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
UsbcDpConnectorEnable (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  USBC_DP     *Dp;
  EFI_STATUS  Status;

  Dp = USBC_DP_FROM_CONNECTOR (This);

  if (DisplayState->ConnectorState.BusFormat != MEDIA_BUS_FMT_RGB888_1X24) {
    DEBUG ((DEBUG_WARN, "UsbcDp: bus format 0x%x, sending RGB 8 bpc anyway\n", DisplayState->ConnectorState.BusFormat));
  }

  if (Dp->Gone) {
    return EFI_NOT_FOUND;
  }

  Dp->Busy = TRUE;
  Status   = Dp->Present ? EFI_SUCCESS : DwDpReadCaps (Dp);
  if (!EFI_ERROR (Status)) {
    Status = DwDpEnable (Dp, &DisplayState->ConnectorState.DisplayMode);
  }

  Dp->Busy = FALSE;
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "UsbcDp: no picture on USB-C (%r)\n", Status));
  }

  return Status;
}

STATIC
EFI_STATUS
EFIAPI
UsbcDpConnectorDisable (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  USBC_DP  *Dp;

  Dp = USBC_DP_FROM_CONNECTOR (This);
  if (!Dp->Gone) {
    Dp->Busy = TRUE;
    DwDpDisable (Dp);
    Dp->Busy = FALSE;
  }

  return EFI_SUCCESS;
}

STATIC
VOID
SetBootState (
  IN UINT32  BootState
  )
{
  EFI_STATUS  Status;

  Status = PcdSet32S (PcdUsbcDpBootState, BootState);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "UsbcDp: state 0x%x not stored: %r\n", BootState, Status));
  }
}

/**
  Step 5 of the file comment.  TPL_CALLBACK, so it may have interrupted the
  GOP in the middle of an AUX transfer or a link training (Busy): then the
  next tick is soon enough.
**/
STATIC
VOID
EFIAPI
UsbcDpService (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  USBC_DP           *Dp;
  UINT32            Events;
  BOOLEAN           Hpd;
  DRM_DISPLAY_MODE  Mode;

  Dp = &mUsbcDp;
  if (Dp->Busy) {
    return;
  }

  if ((PcdGet32 (PcdUsbcDpBootState) & USBC_DP_BOOT_ACTIVE) == 0) {
    // Taken by the USB disk mode, or gone: never again.
    gBS->SetTimer (Event, TimerCancel, 0);
    Dp->Gone = TRUE;
    return;
  }

  Events = UsbTypeCDpService (0, &Hpd);
  if ((Events & USB_TYPEC_DP_EVENT_GONE) != 0) {
    gBS->SetTimer (Event, TimerCancel, 0);
    Dp->Gone = TRUE;
    if (Dp->Streaming) {
      DwDpDisable (Dp);
    }

    Rk3576UsbDpPhyDpRelease ();
    SetBootState (0);
    DEBUG ((DEBUG_INFO, "UsbcDp: monitor gone from USB-C\n"));
    return;
  }

  if (((Events & USB_TYPEC_DP_EVENT_HPD) != 0) && Hpd && Dp->Streaming) {
    // Switched off and on, or another one behind the adapter.
    DEBUG ((DEBUG_INFO, "UsbcDp: HPD is back, link up again\n"));
    CopyMem (&Mode, &Dp->StreamMode, sizeof (Mode));
    DwDpDisable (Dp);
    if (!EFI_ERROR (DwDpReadCaps (Dp))) {
      DwDpEnable (Dp, &Mode);
    }

    // Tried again at the next rise even when it failed.
    CopyMem (&Dp->StreamMode, &Mode, sizeof (Mode));
    Dp->Streaming = TRUE;
  }
}

/**
  Steps 1 to 3 of the file comment.

  @retval EFI_SUCCESS  The alt mode is entered and DP0 is powered.
  @retval other        Nothing was left changed that the rest of the boot
                       does not already handle (see the file comment).
**/
STATIC
EFI_STATUS
UsbcDpEnterAtBoot (
  IN USBC_DP  *Dp
  )
{
  USB_TYPEC_ORIENTATION  Orientation;
  USB_TYPEC_DP_STATE     State;
  EFI_STATUS             Status;
  UINT32                 BootState;

  Orientation = UsbTypeCGetOrientation (0);
  ZeroMem (&State, sizeof (State));
  Status = UsbTypeCDpAltModeEnter (0, 0, &State);
  if (EFI_ERROR (Status)) {
    return EFI_NOT_FOUND;
  }

  BootState = USBC_DP_BOOT_MEASURED |
              ((Orientation == UsbTypeCOrientationReverse) ? USBC_DP_BOOT_FLIPPED : 0) |
              (State.Source ? USBC_DP_BOOT_SOURCE : 0) |
              (State.NoDp ? USBC_DP_BOOT_NO_DP : 0);
  SetBootState (BootState);
  if (!State.Active || (Orientation == UsbTypeCOrientationUnknown)) {
    DEBUG ((DEBUG_INFO, "UsbcDp: no DisplayPort monitor on USB-C at boot (state 0x%x)\n", BootState));
    return EFI_NOT_FOUND;
  }

  Dp->Flip       = (Orientation == UsbTypeCOrientationReverse);
  Dp->PartnerHpd = State.Hpd;
  Dp->Pin        = State.PinAssignment;

  if (!Rk3576UsbDpPhyInit (Orientation, TRUE)) {
    DEBUG ((DEBUG_ERROR, "UsbcDp: USBDP PHY did not lock at boot\n"));
    return EFI_DEVICE_ERROR;
  }

  // PD_VO1 hangs off PD_VOP, which Vop2Dxe only powers at EndOfDxe.
  if (!Rk3576UsbDpPhyVopPowerOn () ||
      !Rk3576UsbDpPhyDpEnable (Dp->Flip, Dp->PartnerHpd))
  {
    DEBUG ((DEBUG_ERROR, "UsbcDp: DP0 not powered at boot\n"));
    return EFI_DEVICE_ERROR;
  }

  BootState |= USBC_DP_BOOT_ACTIVE |
               (Dp->PartnerHpd ? USBC_DP_BOOT_HPD : 0) |
               ((UINT32)(UINT8)Dp->Pin << USBC_DP_BOOT_PIN_SHIFT);
  SetBootState (BootState);

  DEBUG ((
    DEBUG_INFO,
    "UsbcDp: DisplayPort Alt Mode entered at boot, pin %c, %a, partner HPD %u (state 0x%x)\n",
    Dp->Pin,
    Dp->Flip ? "flipped" : "unflipped",
    Dp->PartnerHpd,
    BootState
    ));
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
UsbcDpDisplayDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  Handle;

  if (!FixedPcdGetBool (PcdUsbcDpSupported) || (PcdGet8 (PcdUsbcDp) == 0)) {
    return EFI_UNSUPPORTED;
  }

  if ((PcdGet32 (PcdDisplayConnectorsMask) & VOP_OUTPUT_IF_DP0) == 0) {
    DEBUG ((DEBUG_INFO, "UsbcDp: DP0 is not one of this board's display connectors\n"));
    return EFI_UNSUPPORTED;
  }

  ZeroMem (&mUsbcDp, sizeof (mUsbcDp));
  mUsbcDp.Signature = USBC_DP_SIGNATURE;
  mUsbcDp.Base      = RK3576_DP0_BASE;

  Status = UsbcDpEnterAtBoot (&mUsbcDp);
  if (EFI_ERROR (Status)) {
    return EFI_UNSUPPORTED;
  }

  DwDpInitHw (&mUsbcDp);

  // rk_udphy_dp_phy_power_on: AUX is not ready straight after the PHY.
  MicroSecondDelay (10000);

  mUsbcDp.Connector.Private   = NULL;
  mUsbcDp.Connector.Preinit   = UsbcDpConnectorPreInit;
  mUsbcDp.Connector.Init      = UsbcDpConnectorInit;
  mUsbcDp.Connector.Deinit    = NULL;
  mUsbcDp.Connector.Detect    = UsbcDpConnectorDetect;
  mUsbcDp.Connector.GetTiming = NULL;
  mUsbcDp.Connector.GetEdid   = UsbcDpConnectorGetEdid;
  mUsbcDp.Connector.Prepare   = NULL;
  mUsbcDp.Connector.Enable    = UsbcDpConnectorEnable;
  mUsbcDp.Connector.Disable   = UsbcDpConnectorDisable;
  mUsbcDp.Connector.Unprepare = NULL;

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gRockchipConnectorProtocolGuid,
                  &mUsbcDp.Connector,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // Only DP's own messages are at stake if there is no timer.
  //
  if (EFI_ERROR (gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, UsbcDpService, NULL, &mServiceEvent)) ||
      EFI_ERROR (gBS->SetTimer (mServiceEvent, TimerPeriodic, USBC_DP_SERVICE_INTERVAL)))
  {
    DEBUG ((DEBUG_ERROR, "UsbcDp: no timer, the partner's messages are not answered\n"));
  }

  return EFI_SUCCESS;
}
