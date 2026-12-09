/** @file
 *
 *  RK3576 DP0 (Synopsys DesignWare DP TX), polled: AUX, DPCD, EDID over
 *  I2C-over-AUX, link training and the video stream.
 *
 *  A port of mainline Linux drivers/gpu/drm/bridge/synopsys/dw-dp.c
 *  (dw_dp_init_hw, dw_dp_aux_transfer, dw_dp_link_parse,
 *  dw_dp_link_train_full, dw_dp_video_enable) with the parts of
 *  drivers/gpu/drm/display/drm_dp_helper.c it relies on (drm_dp_dpcd_access
 *  retries, drm_dp_i2c_xfer, drm_dp_read_dpcd_caps, the training delays and
 *  the link status checks).  The platform data is rk3576_dp_plat_data
 *  (dw_dp-rockchip.c): HBR3 at most, dual pixel mode.  RGB 8 bpc only, as
 *  LcdGraphicsOutputDxe asks for MEDIA_BUS_FMT_RGB888_1X24.
 *
 *  What differs from mainline, and why:
 *    - Interrupts are not used: the AUX reply and HPD events are polled in
 *      DW_DP_GENERAL_INTERRUPT (write 1 to clear, as dw_dp_irq does).
 *    - The clock recovery loop is bounded (mainline loops while the sink
 *      keeps changing its request).
 *    - Lanes are at most two: the other two pads carry USB3 (pin
 *      assignment D, or C/E on the same pads; docs/usbc-dp.md).
 *    - No mode timing fix-ups (dw_dp_bridge_atomic_check's even front porch,
 *      9-pixel sync, 16-pixel back porch): the VOP has already been set up
 *      with the mode when the connector is enabled.  The modes the firmware
 *      uses (EDID detailed, CEA, DMT) meet them.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DrmModes.h>
#include <Library/IoLib.h>
#include <Library/Rk3576UsbDpPhyLib.h>
#include <Library/TimerLib.h>

#include "UsbcDpDisplay.h"

#define AUX_REPLY_TIMEOUT_US    10000   // dw_dp_aux_transfer: 10 ms
#define DPCD_RETRIES            32      // drm_dp_dpcd_access
#define DPCD_RETRY_US           500
#define I2C_RETRIES             7       // drm_dp_i2c_do_msg
#define I2C_DEFER_US            400
#define CR_MAX_ITERATIONS       10

STATIC
UINT32
DpRead (
  IN USBC_DP  *Dp,
  IN UINT32   Offset
  )
{
  return MmioRead32 (Dp->Base + Offset);
}

STATIC
VOID
DpWrite (
  IN USBC_DP  *Dp,
  IN UINT32   Offset,
  IN UINT32   Value
  )
{
  MmioWrite32 (Dp->Base + Offset, Value);
}

STATIC
VOID
DpUpdate (
  IN USBC_DP  *Dp,
  IN UINT32   Offset,
  IN UINT32   Mask,
  IN UINT32   Value
  )
{
  MmioAndThenOr32 (Dp->Base + Offset, ~Mask, Value & Mask);
}

/**
  dw_dp_reset's controller reset, then dw_dp_init_hw.  HPD is forced high
  through VO1_GRF (Rk3576UsbDpPhyDpEnable), so the controller should see a
  plug; that is waited for (200 ms, as dw_dp_reset) and logged.
**/
VOID
DwDpInitHw (
  IN USBC_DP  *Dp
  )
{
  UINTN   Us;
  UINT32  Hpd;

  DpUpdate (Dp, DW_DP_SOFT_RESET_CTRL, SOFT_RESET_CONTROLLER, SOFT_RESET_CONTROLLER);
  MicroSecondDelay (20);
  DpUpdate (Dp, DW_DP_SOFT_RESET_CTRL, SOFT_RESET_CONTROLLER, 0);

  DpUpdate (Dp, DW_DP_CCTL, CCTL_DEFAULT_FAST_LINK_TRAIN_EN, 0);
  DpUpdate (Dp, DW_DP_HPD_INTERRUPT_ENABLE, 0x7, 0x7);   // unplug, plug, irq
  DpUpdate (
    Dp,
    DW_DP_GENERAL_INTERRUPT_ENABLE,
    GEN_INT_AUX_REPLY_EVENT | GEN_INT_HPD_EVENT,
    GEN_INT_AUX_REPLY_EVENT | GEN_INT_HPD_EVENT
    );

  Hpd = 0;
  for (Us = 0; Us < 200000; Us += 200) {
    Hpd = DpRead (Dp, DW_DP_HPD_STATUS);
    if ((Hpd & HPD_STATUS_HOT_PLUG) != 0) {
      break;
    }

    MicroSecondDelay (200);
  }

  DpWrite (Dp, DW_DP_HPD_STATUS, HPD_STATUS_HOT_PLUG);
  DEBUG ((
    DEBUG_INFO,
    "UsbcDp: controller up, HPD state %u%a\n",
    HPD_STATUS_STATE (Hpd),
    (HPD_STATUS_STATE (Hpd) == HPD_STATE_PLUG) ? " (plugged)" : ""
    ));
}

/**
  One AUX transaction, dw_dp_aux_transfer, polled.

  @param[out]  Reply  The reply field: native in bits 1:0, I2C in bits 3:2.

  @retval EFI_SUCCESS    A reply came (it may be a NACK or a DEFER); for an
                         acknowledged read, Size bytes are in Buffer.
  @retval EFI_TIMEOUT    No reply (the controller's own AUX timeout, or ours).
  @retval EFI_NOT_READY  A read was acknowledged with another byte count
                         (mainline -EBUSY: retried by the caller).
**/
STATIC
EFI_STATUS
DpAuxTransfer (
  IN     USBC_DP  *Dp,
  IN     UINT32   Request,
  IN     UINT32   Address,
  IN OUT UINT8    *Buffer,
  IN     UINTN    Size,
  OUT    UINT32   *Reply
  )
{
  UINTN   Index;
  UINTN   Us;
  UINT32  Value;
  UINT32  Status;
  UINTN   Count;

  *Reply = 0xF;
  if (Size > 16) {
    return EFI_INVALID_PARAMETER;
  }

  if (((Request & 1) == 0) && (Size > 0)) {
    for (Index = 0; Index < Size; Index += 4) {
      Value = 0;
      for (Count = 0; (Count < 4) && (Index + Count < Size); Count++) {
        Value |= (UINT32)Buffer[Index + Count] << (Count * 8);
      }

      DpWrite (Dp, DW_DP_AUX_DATA0 + (UINT32)Index, Value);
    }
  }

  DpWrite (Dp, DW_DP_GENERAL_INTERRUPT, GEN_INT_AUX_REPLY_EVENT | GEN_INT_AUX_CMD_INVALID);

  Value  = (Size > 0) ? (UINT32)(Size - 1) : AUX_CMD_I2C_ADDR_ONLY;
  Value |= (Request & 0xF) << 28;
  Value |= (Address & 0xFFFFF) << 8;
  DpWrite (Dp, DW_DP_AUX_CMD, Value);

  Status = 0;
  for (Us = 0; Us < AUX_REPLY_TIMEOUT_US; Us += 10) {
    Status = DpRead (Dp, DW_DP_GENERAL_INTERRUPT);
    if ((Status & (GEN_INT_AUX_REPLY_EVENT | GEN_INT_AUX_CMD_INVALID)) != 0) {
      break;
    }

    MicroSecondDelay (10);
  }

  DpWrite (Dp, DW_DP_GENERAL_INTERRUPT, GEN_INT_AUX_REPLY_EVENT | GEN_INT_AUX_CMD_INVALID);
  if ((Status & (GEN_INT_AUX_REPLY_EVENT | GEN_INT_AUX_CMD_INVALID)) == 0) {
    return EFI_TIMEOUT;
  }

  if ((Status & GEN_INT_AUX_CMD_INVALID) != 0) {
    return EFI_DEVICE_ERROR;
  }

  Value = DpRead (Dp, DW_DP_AUX_STATUS);
  if ((Value & AUX_STATUS_TIMEOUT) != 0) {
    return EFI_TIMEOUT;
  }

  *Reply = AUX_STATUS_REPLY (Value);

  if ((Size > 0) && (*Reply == 0) && ((Request & 1) != 0)) {
    if (AUX_STATUS_BYTES_READ (Value) == 0) {
      return EFI_NOT_READY;
    }

    Count = AUX_STATUS_BYTES_READ (Value) - 1;
    if (Count != Size) {
      return EFI_NOT_READY;
    }

    for (Index = 0; Index < Size; Index += 4) {
      Value = DpRead (Dp, DW_DP_AUX_DATA0 + (UINT32)Index);
      for (Count = 0; (Count < 4) && (Index + Count < Size); Count++) {
        Buffer[Index + Count] = (UINT8)(Value >> (Count * 8));
      }
    }
  }

  return EFI_SUCCESS;
}

/**
  Native AUX read or write of DPCD, drm_dp_dpcd_access: 16 bytes at a
  time, each retried up to 32 times (500 us apart after a NACK or DEFER,
  at once after a timeout).
**/
STATIC
EFI_STATUS
DpcdAccess (
  IN     USBC_DP  *Dp,
  IN     UINT32   Request,
  IN     UINT32   Address,
  IN OUT UINT8    *Buffer,
  IN     UINTN    Size
  )
{
  EFI_STATUS  Status;
  UINTN       Offset;
  UINTN       Chunk;
  UINTN       Retry;
  UINT32      Reply;

  for (Offset = 0; Offset < Size; Offset += Chunk) {
    Chunk  = MIN (Size - Offset, 16);
    Status = EFI_TIMEOUT;
    for (Retry = 0; Retry < DPCD_RETRIES; Retry++) {
      if ((Retry > 0) && (Status != EFI_TIMEOUT)) {
        MicroSecondDelay (DPCD_RETRY_US);
      }

      Status = DpAuxTransfer (Dp, Request, Address + (UINT32)Offset, Buffer + Offset, Chunk, &Reply);
      if (!EFI_ERROR (Status)) {
        if ((Reply & 0x3) == 0) {
          break;
        }

        Status = EFI_DEVICE_ERROR;
      }
    }

    if (EFI_ERROR (Status)) {
      Dp->AuxErrors++;
      return Status;
    }
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
DpcdRead (
  IN  USBC_DP  *Dp,
  IN  UINT32   Address,
  OUT UINT8    *Buffer,
  IN  UINTN    Size
  )
{
  return DpcdAccess (Dp, DP_AUX_NATIVE_READ, Address, Buffer, Size);
}

STATIC
EFI_STATUS
DpcdWrite (
  IN USBC_DP      *Dp,
  IN UINT32       Address,
  IN CONST UINT8  *Buffer,
  IN UINTN        Size
  )
{
  return DpcdAccess (Dp, DP_AUX_NATIVE_WRITE, Address, (UINT8 *)Buffer, Size);
}

STATIC
EFI_STATUS
DpcdWriteByte (
  IN USBC_DP  *Dp,
  IN UINT32   Address,
  IN UINT8    Value
  )
{
  return DpcdWrite (Dp, Address, &Value, 1);
}

/**
  One I2C-over-AUX transaction with drm_dp_i2c_do_msg's retries: a DEFER
  of either kind waits 400 us and is retried (I2C DEFERs extend the count),
  a NACK of either kind fails.
**/
STATIC
EFI_STATUS
DpI2cDoMsg (
  IN     USBC_DP  *Dp,
  IN     UINT32   Request,
  IN     UINT32   Address,
  IN OUT UINT8    *Buffer,
  IN     UINTN    Size
  )
{
  EFI_STATUS  Status;
  UINTN       Retry;
  UINTN       Defer;
  UINT32      Reply;

  Status = EFI_TIMEOUT;
  for (Retry = 0, Defer = 0; Retry < I2C_RETRIES + Defer; Retry++) {
    Status = DpAuxTransfer (Dp, Request, Address, Buffer, Size, &Reply);
    if ((Status == EFI_NOT_READY) || (Status == EFI_TIMEOUT)) {
      continue;
    }

    if (EFI_ERROR (Status)) {
      return Status;
    }

    switch (Reply & 0x3) {
      case 0:
        break;
      case DP_AUX_NATIVE_REPLY_DEFER:
        MicroSecondDelay (I2C_DEFER_US);
        continue;
      default:
        return EFI_DEVICE_ERROR;
    }

    switch (Reply & 0xC) {
      case 0:
        return EFI_SUCCESS;
      case DP_AUX_I2C_REPLY_DEFER:
        if (Defer < 7) {
          Defer++;
        }

        MicroSecondDelay (I2C_DEFER_US);
        continue;
      default:
        return EFI_DEVICE_ERROR;
    }
  }

  return EFI_ERROR (Status) ? Status : EFI_TIMEOUT;
}

typedef struct {
  UINT8      Address;   // 7-bit
  BOOLEAN    Read;
  UINT8      *Buffer;
  UINTN      Size;
} DP_I2C_MSG;

/**
  drm_dp_i2c_xfer: each message opens with a bare address (MOT), moves its
  data 16 bytes at a time (MOT), and the whole transfer is closed with a
  bare address without MOT.
**/
STATIC
EFI_STATUS
DpI2cXfer (
  IN USBC_DP     *Dp,
  IN DP_I2C_MSG  *Msgs,
  IN UINTN       Count
  )
{
  EFI_STATUS  Status;
  UINTN       Index;
  UINTN       Offset;
  UINTN       Chunk;
  UINT32      Request;

  Status  = EFI_SUCCESS;
  Request = DP_AUX_I2C_WRITE;
  for (Index = 0; Index < Count; Index++) {
    Request = (Msgs[Index].Read ? DP_AUX_I2C_READ : DP_AUX_I2C_WRITE) | DP_AUX_I2C_MOT;
    Status  = DpI2cDoMsg (Dp, Request, Msgs[Index].Address, NULL, 0);
    if (EFI_ERROR (Status)) {
      break;
    }

    for (Offset = 0; Offset < Msgs[Index].Size; Offset += Chunk) {
      Chunk  = MIN (Msgs[Index].Size - Offset, 16);
      Status = DpI2cDoMsg (Dp, Request, Msgs[Index].Address, Msgs[Index].Buffer + Offset, Chunk);
      if (EFI_ERROR (Status)) {
        break;
      }
    }

    if (EFI_ERROR (Status)) {
      break;
    }
  }

  DpI2cDoMsg (Dp, Request & ~(UINT32)DP_AUX_I2C_MOT, (Count > 0) ? Msgs[Count - 1].Address : 0x50, NULL, 0);
  return Status;
}

STATIC
UINT32
DpRateFromBwCode (
  IN UINT8  Code
  )
{
  // drm_dp_bw_code_to_link_rate, rounded down to a rate this PHY has.
  if (Code >= 0x1E) {
    return 810000;
  } else if (Code >= 0x14) {
    return 540000;
  } else if (Code >= 0x0A) {
    return 270000;
  }

  return 162000;
}

/**
  The sink's receiver capabilities (drm_dp_read_dpcd_caps, with the
  extended field at 0x2200 when the sink says it has one) and what the link
  can be (dw_dp_link_parse): rate up to HBR3, lanes up to two.  A branch
  device (a DP-to-HDMI adapter) with no display behind it is not a sink.

  @retval EFI_SUCCESS    A sink answered.
  @retval EFI_NOT_FOUND  Nothing answered on AUX, or a branch with no sink.
**/
EFI_STATUS
DwDpReadCaps (
  IN USBC_DP  *Dp
  )
{
  EFI_STATUS  Status;
  UINT8       Ext[DP_RECEIVER_CAP_SIZE];
  UINT8       SinkCount;

  Dp->Present = FALSE;

  Status = DpcdRead (Dp, DP_DPCD_REV, Dp->Dpcd, sizeof (Dp->Dpcd));
  if (EFI_ERROR (Status) || (Dp->Dpcd[DP_DPCD_REV] == 0)) {
    DEBUG ((DEBUG_ERROR, "UsbcDp: no DPCD over AUX (%r, rev 0x%02x)\n", Status, Dp->Dpcd[DP_DPCD_REV]));
    return EFI_NOT_FOUND;
  }

  if ((Dp->Dpcd[DP_TRAINING_AUX_RD_INTERVAL] & DP_EXTENDED_RECEIVER_CAP_FIELD_PRESENT) != 0) {
    if (!EFI_ERROR (DpcdRead (Dp, DP_DP13_DPCD_REV, Ext, sizeof (Ext))) &&
        (Ext[DP_DPCD_REV] >= Dp->Dpcd[DP_DPCD_REV]))
    {
      CopyMem (Dp->Dpcd, Ext, sizeof (Ext));
    }
  }

  Dp->Revision = Dp->Dpcd[DP_DPCD_REV];

  if ((Dp->Revision >= 0x11) &&
      ((Dp->Dpcd[DP_DOWNSTREAMPORT_PRESENT] & DP_DWN_STRM_PORT_PRESENT) != 0))
  {
    Status = DpcdRead (Dp, DP_SINK_COUNT, &SinkCount, 1);
    if (EFI_ERROR (Status)) {
      return EFI_NOT_FOUND;
    }

    SinkCount = (UINT8)(((SinkCount & 0x80) >> 1) | (SinkCount & 0x3F));
    if (SinkCount == 0) {
      DEBUG ((DEBUG_INFO, "UsbcDp: DP branch device (adapter) with no display behind it\n"));
      return EFI_NOT_FOUND;
    }
  }

  Dp->MaxRate         = DpRateFromBwCode (Dp->Dpcd[DP_MAX_LINK_RATE]);
  Dp->MaxLanes        = MIN (2U, (UINT32)(Dp->Dpcd[DP_MAX_LANE_COUNT] & DP_MAX_LANE_COUNT_MASK));
  Dp->EnhancedFraming = (Dp->Revision >= 0x11) && ((Dp->Dpcd[DP_MAX_LANE_COUNT] & DP_ENHANCED_FRAME_CAP) != 0);
  Dp->Tps3            = (Dp->Revision >= 0x12) && ((Dp->Dpcd[DP_MAX_LANE_COUNT] & DP_TPS3_SUPPORTED) != 0);
  Dp->Tps4            = (Dp->Revision >= 0x14) && ((Dp->Dpcd[DP_MAX_DOWNSPREAD] & DP_TPS4_SUPPORTED) != 0);
  Dp->ChannelCoding   = (Dp->Dpcd[DP_MAIN_LINK_CHANNEL_CODING] & DP_CAP_ANSI_8B10B) != 0;
  Dp->Ssc             = (Dp->Dpcd[DP_MAX_DOWNSPREAD] & DP_MAX_DOWNSPREAD_0_5) != 0;

  if (Dp->MaxLanes == 0) {
    DEBUG ((DEBUG_ERROR, "UsbcDp: DPCD says 0 lanes\n"));
    return EFI_NOT_FOUND;
  }

  Dp->Present = TRUE;
  DEBUG ((
    DEBUG_INFO,
    "UsbcDp: sink DPCD %u.%u, %u lane(s) at %u Mb/s max (sink offers %u at bw 0x%02x)%a%a%a\n",
    Dp->Revision >> 4,
    Dp->Revision & 0xF,
    Dp->MaxLanes,
    Dp->MaxRate / 100,
    Dp->Dpcd[DP_MAX_LANE_COUNT] & DP_MAX_LANE_COUNT_MASK,
    Dp->Dpcd[DP_MAX_LINK_RATE],
    Dp->Tps4 ? ", TPS4" : (Dp->Tps3 ? ", TPS3" : ""),
    Dp->EnhancedFraming ? ", enhanced framing" : "",
    Dp->Ssc ? ", SSC" : ""
    ));
  return EFI_SUCCESS;
}

/**
  The EDID over I2C-over-AUX (drm_do_get_edid through the AUX DDC adapter):
  segment pointer at 0x30 for blocks 2 and up, offset and data at 0x50.
  Each block is read up to three times until its checksum is right.

  @retval EFI_SUCCESS       Block 0 and the extensions that fit in Size.
  @retval EFI_DEVICE_ERROR  Block 0 could not be read correctly.
**/
EFI_STATUS
DwDpReadEdid (
  IN  USBC_DP  *Dp,
  OUT UINT8    *Edid,
  IN  UINTN    Size
  )
{
  EFI_STATUS  Status;
  DP_I2C_MSG  Msgs[3];
  UINTN       Blocks;
  UINTN       Block;
  UINTN       Try;
  UINT8       Segment;
  UINT8       Offset;
  UINTN       Count;

  Blocks = 1;
  for (Block = 0; Block < Blocks; Block++) {
    Status = EFI_DEVICE_ERROR;
    for (Try = 0; Try < 3; Try++) {
      Segment = (UINT8)(Block / 2);
      Offset  = (UINT8)((Block % 2) * EDID_BLOCK_SIZE);
      Count   = 0;
      if (Segment != 0) {
        Msgs[Count].Address = 0x30;
        Msgs[Count].Read    = FALSE;
        Msgs[Count].Buffer  = &Segment;
        Msgs[Count].Size    = 1;
        Count++;
      }

      Msgs[Count].Address = 0x50;
      Msgs[Count].Read    = FALSE;
      Msgs[Count].Buffer  = &Offset;
      Msgs[Count].Size    = 1;
      Count++;
      Msgs[Count].Address = 0x50;
      Msgs[Count].Read    = TRUE;
      Msgs[Count].Buffer  = Edid + Block * EDID_BLOCK_SIZE;
      Msgs[Count].Size    = EDID_BLOCK_SIZE;
      Count++;

      Status = DpI2cXfer (Dp, Msgs, Count);
      if (!EFI_ERROR (Status)) {
        Status = CheckEdidBlock (Edid + Block * EDID_BLOCK_SIZE, (UINT8)Block);
        if (!EFI_ERROR (Status)) {
          break;
        }
      }
    }

    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "UsbcDp: EDID block %u not read (%r)\n", Block, Status));
      if (Block == 0) {
        return EFI_DEVICE_ERROR;
      }

      // Keep the base block; LcdGraphicsOutputDxe checks the extensions.
      ((EDID_BASE *)Edid)->ExtensionFlag = (UINT8)(Block - 1);
      ((EDID_BASE *)Edid)->Checksum      = 0;
      ((EDID_BASE *)Edid)->Checksum      = (UINT8)(0x100 - CalculateSum8 (Edid, EDID_BLOCK_SIZE));
      break;
    }

    if (Block == 0) {
      Blocks = MIN (1 + (UINTN)((EDID_BASE *)Edid)->ExtensionFlag, Size / EDID_BLOCK_SIZE);
    }
  }

  DEBUG ((DEBUG_INFO, "UsbcDp: EDID %u block(s) over AUX\n", Block));
  return EFI_SUCCESS;
}

//
// ---- Link training (dw_dp_link_train_full) ----
//

STATIC
BOOLEAN
DpBandwidthOk (
  IN CONST DRM_DISPLAY_MODE  *Mode,
  IN UINT32                  Lanes,
  IN UINT32                  Rate
  )
{
  // dw_dp_bandwidth_ok at 24 bpp: kHz * bytes against lanes * rate.
  return (UINT64)Mode->Clock * 24 / 8 <= (UINT64)Lanes * Rate;
}

STATIC
VOID
DpPhyXmitEnable (
  IN USBC_DP  *Dp,
  IN UINT32   Lanes
  )
{
  DpUpdate (Dp, DW_DP_PHYIF_CTRL, PHYIF_XMIT_ENABLE_MASK, ((1U << Lanes) - 1) << PHYIF_XMIT_ENABLE_SHIFT);
}

/**
  dw_dp_phy_configure and dw_dp_link_configure: the PHY to P3, the rate in
  the USBDP PHY, the lane count, P0, the transmitters on; then the sink is
  told the rate, lane count, framing, spread and coding.
**/
STATIC
EFI_STATUS
DpLinkConfigure (
  IN USBC_DP  *Dp
  )
{
  EFI_STATUS  Status;
  UINT8       Buf[2];

  DpUpdate (Dp, DW_DP_PHYIF_CTRL, PHYIF_POWERDOWN_MASK, 3U << PHYIF_POWERDOWN_SHIFT);
  Status = Rk3576UsbDpPhyDpSetRate (Dp->Rate, Dp->Ssc);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  DpUpdate (Dp, DW_DP_PHYIF_CTRL, PHYIF_LANES_MASK, (Dp->Lanes / 2) << PHYIF_LANES_SHIFT);
  DpUpdate (Dp, DW_DP_PHYIF_CTRL, PHYIF_POWERDOWN_MASK, 0);
  DpPhyXmitEnable (Dp, Dp->Lanes);

  Buf[0] = (UINT8)(Dp->Rate / 27000);   // drm_dp_link_rate_to_bw_code
  Buf[1] = (UINT8)Dp->Lanes;
  if (Dp->EnhancedFraming) {
    Buf[1] |= DP_LANE_COUNT_ENHANCED_FRAME_EN;
    DpUpdate (Dp, DW_DP_CCTL, CCTL_ENHANCE_FRAMING_EN, CCTL_ENHANCE_FRAMING_EN);
  } else {
    DpUpdate (Dp, DW_DP_CCTL, CCTL_ENHANCE_FRAMING_EN, 0);
  }

  Status = DpcdWrite (Dp, DP_LINK_BW_SET, Buf, 2);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Buf[0] = Dp->Ssc ? DP_SPREAD_AMP_0_5 : 0;
  Buf[1] = Dp->ChannelCoding ? DP_SET_ANSI_8B10B : 0;
  return DpcdWrite (Dp, DP_DOWNSPREAD_CTRL, Buf, 2);
}

STATIC
EFI_STATUS
DpSetPattern (
  IN USBC_DP  *Dp,
  IN UINT8    Pattern
  )
{
  UINT8   Buf;
  UINT32  Tps;

  Buf = 0;
  if ((Pattern != DP_TRAINING_PATTERN_DISABLE) && (Pattern != DP_TRAINING_PATTERN_4)) {
    Buf |= DP_LINK_SCRAMBLING_DISABLE;
    DpUpdate (Dp, DW_DP_CCTL, CCTL_SCRAMBLE_DIS, CCTL_SCRAMBLE_DIS);
  } else {
    DpUpdate (Dp, DW_DP_CCTL, CCTL_SCRAMBLE_DIS, 0);
  }

  switch (Pattern) {
    case DP_TRAINING_PATTERN_DISABLE: Tps = DW_DP_PHY_PATTERN_NONE;  break;
    case DP_TRAINING_PATTERN_1:       Tps = DW_DP_PHY_PATTERN_TPS_1; break;
    case DP_TRAINING_PATTERN_2:       Tps = DW_DP_PHY_PATTERN_TPS_2; break;
    case DP_TRAINING_PATTERN_3:       Tps = DW_DP_PHY_PATTERN_TPS_3; break;
    case DP_TRAINING_PATTERN_4:       Tps = DW_DP_PHY_PATTERN_TPS_4; break;
    default:                          return EFI_INVALID_PARAMETER;
  }

  DpUpdate (Dp, DW_DP_PHYIF_CTRL, PHYIF_TPS_SEL_MASK, Tps);
  return DpcdWriteByte (Dp, DP_TRAINING_PATTERN_SET, Buf | Pattern);
}

/**
  dw_dp_link_train_update_vs_emph: the drive levels to the PHY, then to the
  sink with the "max reached" flags.
**/
STATIC
EFI_STATUS
DpUpdateDrive (
  IN USBC_DP  *Dp
  )
{
  EFI_STATUS  Status;
  UINT8       Buf[2];
  UINT32      Lane;

  Status = Rk3576UsbDpPhyDpSetVoltages (Dp->Flip, Dp->Rate, Dp->Lanes, Dp->Swing, Dp->PreEmph);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (Lane = 0; Lane < Dp->Lanes; Lane++) {
    Buf[Lane] = (UINT8)(Dp->Swing[Lane] | (Dp->PreEmph[Lane] << DP_TRAIN_PRE_EMPHASIS_SHIFT));
    if (Dp->SwingMax[Lane]) {
      Buf[Lane] |= DP_TRAIN_MAX_SWING_REACHED;
    }

    if (Dp->PreEmphMax[Lane]) {
      Buf[Lane] |= DP_TRAIN_MAX_PRE_EMPHASIS_REACHED;
    }
  }

  return DpcdWrite (Dp, DP_TRAINING_LANE0_SET, Buf, Dp->Lanes);
}

STATIC
UINT8
DpLaneStatus (
  IN CONST UINT8  *LinkStatus,
  IN UINT32       Lane
  )
{
  return (UINT8)((LinkStatus[Lane >> 1] >> ((Lane & 1) * 4)) & 0xF);
}

STATIC
BOOLEAN
DpClockRecoveryOk (
  IN USBC_DP      *Dp,
  IN CONST UINT8  *LinkStatus
  )
{
  UINT32  Lane;

  for (Lane = 0; Lane < Dp->Lanes; Lane++) {
    if ((DpLaneStatus (LinkStatus, Lane) & DP_LANE_CR_DONE) == 0) {
      return FALSE;
    }
  }

  return TRUE;
}

STATIC
BOOLEAN
DpChannelEqOk (
  IN USBC_DP      *Dp,
  IN CONST UINT8  *LinkStatus
  )
{
  UINT32  Lane;
  UINT8   Bits;

  if ((LinkStatus[DP_LANE_ALIGN_STATUS_UPDATED - DP_LANE0_1_STATUS] & DP_INTERLANE_ALIGN_DONE) == 0) {
    return FALSE;
  }

  Bits = DP_LANE_CR_DONE | DP_LANE_CHANNEL_EQ_DONE | DP_LANE_SYMBOL_LOCKED;
  for (Lane = 0; Lane < Dp->Lanes; Lane++) {
    if ((DpLaneStatus (LinkStatus, Lane) & Bits) != Bits) {
      return FALSE;
    }
  }

  return TRUE;
}

/**
  dw_dp_link_get_adjustments: take the sink's requested levels, clamped so
  that swing + pre-emphasis <= 3.

  @retval TRUE  The request differs from what was in use.
**/
STATIC
BOOLEAN
DpGetAdjustments (
  IN USBC_DP      *Dp,
  IN CONST UINT8  *LinkStatus
  )
{
  STATIC CONST UINT8  VoltageMax[4] = { 3, 2, 1, 0 };   // dw_dp_voltage_max by pre-emphasis
  BOOLEAN             Changed;
  UINT32              Lane;
  UINT8               Adjust;
  UINT8               V;
  UINT8               P;

  Changed = FALSE;
  for (Lane = 0; Lane < Dp->Lanes; Lane++) {
    Adjust = LinkStatus[DP_ADJUST_REQUEST_LANE0_1 - DP_LANE0_1_STATUS + (Lane >> 1)];
    Adjust = (UINT8)(Adjust >> ((Lane & 1) * 4));
    V      = Adjust & 0x3;
    P      = (Adjust >> 2) & 0x3;

    if ((V != Dp->Swing[Lane]) || (P != Dp->PreEmph[Lane])) {
      Changed = TRUE;
    }

    Dp->PreEmph[Lane]    = P;
    Dp->PreEmphMax[Lane] = (P == 3);
    V                    = MIN (V, VoltageMax[P]);
    Dp->Swing[Lane]      = V;
    Dp->SwingMax[Lane]   = (V == 3);
  }

  return Changed;
}

STATIC
VOID
DpTrainingDelay (
  IN USBC_DP  *Dp,
  IN BOOLEAN  ClockRecovery
  )
{
  UINT32  Interval;

  // drm_dp_read_clock_recovery_delay / drm_dp_read_channel_eq_delay (8b/10b).
  Interval = Dp->Dpcd[DP_TRAINING_AUX_RD_INTERVAL] & DP_TRAINING_AUX_RD_MASK;
  if (Interval > 4) {
    Interval = 4;
  }

  if (ClockRecovery) {
    MicroSecondDelay (((Interval == 0) || (Dp->Revision >= 0x14)) ? 100 : Interval * 4000);
  } else {
    MicroSecondDelay ((Interval == 0) ? 400 : Interval * 4000);
  }
}

STATIC
EFI_STATUS
DpClockRecovery (
  IN USBC_DP  *Dp
  )
{
  EFI_STATUS  Status;
  UINT8       LinkStatus[DP_LINK_STATUS_SIZE];
  UINTN       Tries;
  UINTN       Iteration;

  Status = DpSetPattern (Dp, DP_TRAINING_PATTERN_1);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Tries = 0;
  for (Iteration = 0; Iteration < CR_MAX_ITERATIONS; Iteration++) {
    Status = DpUpdateDrive (Dp);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    DpTrainingDelay (Dp, TRUE);

    Status = DpcdRead (Dp, DP_LANE0_1_STATUS, LinkStatus, sizeof (LinkStatus));
    if (EFI_ERROR (Status)) {
      return Status;
    }

    if (DpClockRecoveryOk (Dp, LinkStatus)) {
      Dp->ClockRecovered = TRUE;
      break;
    }

    // DP 1.4: the same request five times running ends it.
    Tries = DpGetAdjustments (Dp, LinkStatus) ? 0 : Tries + 1;
    if (Tries == 5) {
      break;
    }
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
DpChannelEqualization (
  IN USBC_DP  *Dp
  )
{
  EFI_STATUS  Status;
  UINT8       LinkStatus[DP_LINK_STATUS_SIZE];
  UINTN       Tries;

  Status = DpSetPattern (
             Dp,
             Dp->Tps4 ? DP_TRAINING_PATTERN_4 : (Dp->Tps3 ? DP_TRAINING_PATTERN_3 : DP_TRAINING_PATTERN_2)
             );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (Tries = 1; Tries < 5; Tries++) {
    Status = DpUpdateDrive (Dp);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    DpTrainingDelay (Dp, FALSE);

    Status = DpcdRead (Dp, DP_LANE0_1_STATUS, LinkStatus, sizeof (LinkStatus));
    if (EFI_ERROR (Status)) {
      return Status;
    }

    if (!DpClockRecoveryOk (Dp, LinkStatus)) {
      DEBUG ((DEBUG_ERROR, "UsbcDp: clock recovery lost while equalizing\n"));
      Dp->ClockRecovered = FALSE;
      break;
    }

    if (DpChannelEqOk (Dp, LinkStatus)) {
      Dp->ChannelEqualized = TRUE;
      break;
    }

    DpGetAdjustments (Dp, LinkStatus);
  }

  return EFI_SUCCESS;
}

/**
  dw_dp_link_train_full: train at the rate in Dp->Rate; when clock recovery
  or equalisation fails, one rate lower, while the mode still fits.
**/
STATIC
EFI_STATUS
DpLinkTrain (
  IN USBC_DP                 *Dp,
  IN CONST DRM_DISPLAY_MODE  *Mode
  )
{
  EFI_STATUS  Status;

  for ( ; ; ) {
    ZeroMem (Dp->Swing, sizeof (Dp->Swing));
    ZeroMem (Dp->PreEmph, sizeof (Dp->PreEmph));
    ZeroMem (Dp->SwingMax, sizeof (Dp->SwingMax));
    ZeroMem (Dp->PreEmphMax, sizeof (Dp->PreEmphMax));
    Dp->ClockRecovered   = FALSE;
    Dp->ChannelEqualized = FALSE;

    DEBUG ((DEBUG_INFO, "UsbcDp: training %u lane(s) at %u Mb/s\n", Dp->Lanes, Dp->Rate / 100));

    Status = DpLinkConfigure (Dp);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "UsbcDp: link configure failed (%r)\n", Status));
      break;
    }

    Status = DpClockRecovery (Dp);
    if (!EFI_ERROR (Status) && Dp->ClockRecovered) {
      Status = DpChannelEqualization (Dp);
    }

    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "UsbcDp: training failed on AUX (%r)\n", Status));
      break;
    }

    if (Dp->ClockRecovered && Dp->ChannelEqualized) {
      break;
    }

    DEBUG ((
      DEBUG_ERROR,
      "UsbcDp: %a failed at %u Mb/s, swing %u/%u pre-emphasis %u/%u\n",
      Dp->ClockRecovered ? "channel equalization" : "clock recovery",
      Dp->Rate / 100,
      Dp->Swing[0],
      Dp->Swing[1],
      Dp->PreEmph[0],
      Dp->PreEmph[1]
      ));

    // dw_dp_link_downgrade
    if (Dp->Rate == 162000) {
      Status = EFI_DEVICE_ERROR;
      break;
    }

    Dp->Rate = (Dp->Rate == 810000) ? 540000 : (Dp->Rate == 540000) ? 270000 : 162000;
    if (!DpBandwidthOk (Mode, Dp->Lanes, Dp->Rate)) {
      DEBUG ((DEBUG_ERROR, "UsbcDp: %u kHz does not fit %u lane(s) at %u Mb/s\n", Mode->Clock, Dp->Lanes, Dp->Rate / 100));
      Status = EFI_DEVICE_ERROR;
      break;
    }
  }

  DpSetPattern (Dp, DP_TRAINING_PATTERN_DISABLE);
  return Status;
}

/**
  dw_dp_video_enable for RGB 8 bpc, dual pixel mode.
**/
STATIC
VOID
DpVideoEnable (
  IN USBC_DP                 *Dp,
  IN CONST DRM_DISPLAY_MODE  *Mode
  )
{
  UINT32  HStart;
  UINT32  VStart;
  UINT32  HBlank;
  UINT32  Misc;
  UINT32  Value;
  UINT64  Peak;
  UINT64  LinkBw;
  UINT64  Ts;
  UINT32  Avg;
  UINT32  Frac;
  UINT64  T1;
  UINT64  T2;
  UINT64  T3;
  UINT32  InitThreshold;
  UINT32  HBlankInterval;

  VStart = Mode->VTotal - Mode->VSyncStart;
  HStart = Mode->HTotal - Mode->HSyncStart;
  HBlank = Mode->HTotal - Mode->HDisplay;

  DpUpdate (Dp, DW_DP_VSAMPLE_CTRL, VSAMPLE_PIXEL_MODE_MASK, DW_DP_MP_DUAL_PIXEL << VSAMPLE_PIXEL_MODE_SHIFT);

  // MSA: RGB (colorimetry 0), 8 bpc.
  Misc = DP_MSA_MISC_8_BPC;
  DpWrite (Dp, DW_DP_VIDEO_MSA1, (VStart << 16) | (HStart & 0xFFFF));
  DpWrite (Dp, DW_DP_VIDEO_MSA2, (Misc & 0xFF) << 24);
  DpWrite (Dp, DW_DP_VIDEO_MSA3, ((Misc >> 8) & 0xFF) << 24);

  DpUpdate (Dp, DW_DP_VSAMPLE_CTRL, VSAMPLE_VIDEO_MAPPING_MASK, DW_DP_VM_RGB_8BIT << VSAMPLE_VIDEO_MAPPING_SHIFT);

  Value = 0;
  if ((Mode->Flags & DRM_MODE_FLAG_PHSYNC) != 0) {
    Value |= VINPUT_HSYNC_IN_POLARITY;
  }

  if ((Mode->Flags & DRM_MODE_FLAG_PVSYNC) != 0) {
    Value |= VINPUT_VSYNC_IN_POLARITY;
  }

  DpWrite (Dp, DW_DP_VINPUT_POLARITY_CTRL, Value);

  DpWrite (Dp, DW_DP_VIDEO_CONFIG1, (Mode->HDisplay << 16) | ((HBlank << 2) & 0xFFFC));
  DpWrite (Dp, DW_DP_VIDEO_CONFIG2, ((Mode->VTotal - Mode->VDisplay) << 16) | (Mode->VDisplay & 0xFFFF));
  DpWrite (
    Dp,
    DW_DP_VIDEO_CONFIG3,
    ((Mode->HSyncEnd - Mode->HSyncStart) << 16) | ((Mode->HSyncStart - Mode->HDisplay) & 0xFFFF)
    );
  DpWrite (
    Dp,
    DW_DP_VIDEO_CONFIG4,
    ((Mode->VSyncEnd - Mode->VSyncStart) << 16) | ((Mode->VSyncStart - Mode->VDisplay) & 0xFFFF)
    );

  // Transfer unit: average bytes per TU and the FIFO threshold, dual pixel, 8 bpc RGB.
  Peak   = (UINT64)Mode->Clock * 24 / 8;
  LinkBw = (UINT64)(Dp->Rate / 1000) * Dp->Lanes;
  Ts     = Peak * 64 / LinkBw;
  Avg    = (UINT32)(Ts / 1000);
  Frac   = (UINT32)(Ts / 100) - Avg * 10;

  T1            = (1000 / 3) * (UINT64)Dp->Lanes;
  T2            = (UINT64)(Dp->Rate / 4) * 1000 / Mode->Clock;
  T3            = (Frac != 0) ? Avg + 1 : Avg;
  InitThreshold = (UINT32)(T1 * T2 * T3 / (1000 * 1000));
  if ((InitThreshold <= 16) || (Avg < 10)) {
    InitThreshold = 40;
  }

  DpWrite (
    Dp,
    DW_DP_VIDEO_CONFIG5,
    (((InitThreshold >> 6) & 0x3) << 21) | ((Frac & 0xF) << 16) |
    ((InitThreshold & 0x7F) << 7) | (Avg & 0x7F)
    );

  HBlankInterval = (UINT32)((UINT64)HBlank * (Dp->Rate / 4) / Mode->Clock);
  DpWrite (Dp, DW_DP_VIDEO_HBLANK_INTERVAL, BIT16 | (HBlankInterval & 0xFFFF));

  DpUpdate (Dp, DW_DP_VSAMPLE_CTRL, VSAMPLE_VIDEO_STREAM_ENABLE, VSAMPLE_VIDEO_STREAM_ENABLE);

  DEBUG ((
    DEBUG_INFO,
    "UsbcDp: stream %ux%u, %u kHz, %u lane(s) at %u Mb/s, TU %u.%u, threshold %u, hblank interval %u\n",
    Mode->HDisplay,
    Mode->VDisplay,
    Mode->Clock,
    Dp->Lanes,
    Dp->Rate / 100,
    Avg,
    Frac,
    InitThreshold,
    HBlankInterval
    ));
}

/**
  dw_dp_bridge_atomic_enable: sink to D0, train, stream.
**/
EFI_STATUS
DwDpEnable (
  IN USBC_DP                 *Dp,
  IN CONST DRM_DISPLAY_MODE  *Mode
  )
{
  EFI_STATUS  Status;
  UINT8       Power;

  if (!Dp->Present || (Mode->Clock == 0)) {
    return EFI_NOT_READY;
  }

  if (Dp->Streaming) {
    if ((Dp->StreamMode.Clock == Mode->Clock) &&
        (Dp->StreamMode.HDisplay == Mode->HDisplay) && (Dp->StreamMode.HTotal == Mode->HTotal) &&
        (Dp->StreamMode.VDisplay == Mode->VDisplay) && (Dp->StreamMode.VTotal == Mode->VTotal))
    {
      return EFI_SUCCESS;
    }

    DwDpDisable (Dp);
  }

  Dp->Rate  = Dp->MaxRate;
  Dp->Lanes = Dp->MaxLanes;
  if (!DpBandwidthOk (Mode, Dp->Lanes, Dp->Rate)) {
    DEBUG ((DEBUG_ERROR, "UsbcDp: %u kHz does not fit %u lane(s) at %u Mb/s\n", Mode->Clock, Dp->Lanes, Dp->Rate / 100));
    return EFI_UNSUPPORTED;
  }

  // drm_dp_link_power_up
  if (Dp->Revision >= 0x11) {
    if (!EFI_ERROR (DpcdRead (Dp, DP_SET_POWER, &Power, 1))) {
      Power = (UINT8)((Power & ~DP_SET_POWER_MASK) | DP_SET_POWER_D0);
      DpcdWriteByte (Dp, DP_SET_POWER, Power);
      MicroSecondDelay (2000);
    }
  }

  Status = DpLinkTrain (Dp, Mode);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "UsbcDp: link training failed (%r)\n", Status));
    return Status;
  }

  DEBUG ((
    DEBUG_INFO,
    "UsbcDp: link trained, %u lane(s) at %u Mb/s, swing %u/%u pre-emphasis %u/%u\n",
    Dp->Lanes,
    Dp->Rate / 100,
    Dp->Swing[0],
    Dp->Swing[1],
    Dp->PreEmph[0],
    Dp->PreEmph[1]
    ));

  DpVideoEnable (Dp, Mode);
  CopyMem (&Dp->StreamMode, Mode, sizeof (Dp->StreamMode));
  Dp->Streaming = TRUE;
  return EFI_SUCCESS;
}

/**
  The stream and the transmitters off (dw_dp_video_disable, the
  transmitter half of dw_dp_link_disable).  The PHY stays as it is.
**/
VOID
DwDpDisable (
  IN USBC_DP  *Dp
  )
{
  DpUpdate (Dp, DW_DP_VSAMPLE_CTRL, VSAMPLE_VIDEO_STREAM_ENABLE, 0);
  DpPhyXmitEnable (Dp, 0);
  Dp->Streaming = FALSE;
}
