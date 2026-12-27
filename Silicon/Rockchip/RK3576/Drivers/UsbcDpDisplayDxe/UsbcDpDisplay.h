/** @file
 *
 *  The firmware's own picture on a USB-C DisplayPort monitor (RK3576 DP0,
 *  Synopsys DesignWare DP TX, through the USBDP PHY in DP+USB mode).
 *
 *  Register names, fields and sequences: mainline Linux
 *  drivers/gpu/drm/bridge/synopsys/dw-dp.c, drivers/gpu/drm/rockchip/
 *  dw_dp-rockchip.c (rk3576_dp_plat_data: max link rate HBR3, dual pixel
 *  mode) and drivers/gpu/drm/display/drm_dp_helper.c (DPCD access, I2C over
 *  AUX, training delays).
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef USBC_DP_DISPLAY_H_
#define USBC_DP_DISPLAY_H_

#include <Uefi.h>
#include <Library/RockchipDisplayLib.h>
#include <Protocol/RockchipConnectorProtocol.h>

//
// DP0, rk3576.dtsi dp@27e40000.
//
#define RK3576_DP0_BASE  0x27E40000UL

//
// DW DP TX registers (dw-dp.c).
//
#define DW_DP_CCTL                      0x0200
#define   CCTL_DEFAULT_FAST_LINK_TRAIN_EN  BIT2
#define   CCTL_ENHANCE_FRAMING_EN          BIT1
#define   CCTL_SCRAMBLE_DIS                BIT0
#define DW_DP_SOFT_RESET_CTRL           0x0204
#define   SOFT_RESET_CONTROLLER            BIT0
#define DW_DP_VSAMPLE_CTRL              0x0300
#define   VSAMPLE_PIXEL_MODE_SHIFT         21      // [22:21]
#define   VSAMPLE_PIXEL_MODE_MASK          (3U << 21)
#define   VSAMPLE_VIDEO_MAPPING_SHIFT      16      // [20:16]
#define   VSAMPLE_VIDEO_MAPPING_MASK       (0x1FU << 16)
#define   VSAMPLE_VIDEO_STREAM_ENABLE      BIT5
#define DW_DP_VINPUT_POLARITY_CTRL      0x030C
#define   VINPUT_HSYNC_IN_POLARITY         BIT1
#define   VINPUT_VSYNC_IN_POLARITY         BIT0
#define DW_DP_VIDEO_CONFIG1             0x0310   // HACTIVE [31:16], HBLANK [15:2], I_P bit 1
#define DW_DP_VIDEO_CONFIG2             0x0314   // VBLANK [31:16], VACTIVE [15:0]
#define DW_DP_VIDEO_CONFIG3             0x0318   // H_SYNC_WIDTH [31:16], H_FRONT_PORCH [15:0]
#define DW_DP_VIDEO_CONFIG4             0x031C   // V_SYNC_WIDTH [31:16], V_FRONT_PORCH [15:0]
#define DW_DP_VIDEO_CONFIG5             0x0320   // INIT_THRESHOLD_HI [22:21], AVG_BYTES_PER_TU_FRAC [19:16],
                                                 // INIT_THRESHOLD [13:7], AVG_BYTES_PER_TU [6:0]
#define DW_DP_VIDEO_MSA1                0x0324   // VSTART [31:16], HSTART [15:0]
#define DW_DP_VIDEO_MSA2                0x0328   // MISC0 [31:24]
#define DW_DP_VIDEO_MSA3                0x032C   // MISC1 [31:24]
#define DW_DP_VIDEO_HBLANK_INTERVAL     0x0330   // HBLANK_INTERVAL_EN bit 16, HBLANK_INTERVAL [15:0]
#define DW_DP_PHYIF_CTRL                0x0A00
#define   PHYIF_POWERDOWN_SHIFT            17      // [20:17]
#define   PHYIF_POWERDOWN_MASK             (0xFU << 17)
#define   PHYIF_XMIT_ENABLE_SHIFT          8       // [11:8]
#define   PHYIF_XMIT_ENABLE_MASK           (0xFU << 8)
#define   PHYIF_LANES_SHIFT                6       // [7:6]
#define   PHYIF_LANES_MASK                 (3U << 6)
#define   PHYIF_RATE_SHIFT                 4       // [5:4]
#define   PHYIF_RATE_MASK                  (3U << 4)
#define   PHYIF_TPS_SEL_MASK               0xFU    // [3:0]
#define DW_DP_AUX_CMD                   0x0B00   // CMD_TYPE [31:28], ADDR [27:8], I2C_ADDR_ONLY bit 4, LEN_REQ [3:0]
#define   AUX_CMD_I2C_ADDR_ONLY            BIT4
#define DW_DP_AUX_STATUS                0x0B04
#define   AUX_STATUS_TIMEOUT               BIT17
#define   AUX_STATUS_BYTES_READ(v)         (((v) >> 19) & 0x1F)
#define   AUX_STATUS_REPLY(v)              (((v) >> 4) & 0xF)
#define DW_DP_AUX_DATA0                 0x0B08
#define DW_DP_GENERAL_INTERRUPT         0x0D00
#define   GEN_INT_AUX_CMD_INVALID          BIT3
#define   GEN_INT_AUX_REPLY_EVENT          BIT1
#define   GEN_INT_HPD_EVENT                BIT0
#define DW_DP_GENERAL_INTERRUPT_ENABLE  0x0D04
#define DW_DP_HPD_STATUS                0x0D08
#define   HPD_STATUS_STATE(v)              (((v) >> 9) & 0x7)
#define   HPD_STATE_PLUG                   7
#define   HPD_STATUS_HOT_PLUG              BIT1
#define DW_DP_HPD_INTERRUPT_ENABLE      0x0D0C

// DW_DP_PHY_PATTERN_* (TPS_SEL)
#define DW_DP_PHY_PATTERN_NONE  0
#define DW_DP_PHY_PATTERN_TPS_1 1
#define DW_DP_PHY_PATTERN_TPS_2 2
#define DW_DP_PHY_PATTERN_TPS_3 3
#define DW_DP_PHY_PATTERN_TPS_4 4

#define DW_DP_MP_DUAL_PIXEL     1      // rk3576_dp_plat_data.pixel_mode
#define DW_DP_VM_RGB_8BIT       1      // video_mapping for MEDIA_BUS_FMT_RGB888_1X24

//
// AUX request types, reply codes, DPCD addresses and fields, training
// patterns and MSA MISC bits: drm_dp_helper.h (a copy of Linux drm_dp.h,
// included through RockchipDisplayLib.h).
//
#include <Library/drm_dp_helper.h>

#define USBC_DP_SIGNATURE  SIGNATURE_32 ('U', 'C', 'D', 'P')

typedef struct {
  UINT32                         Signature;
  ROCKCHIP_CONNECTOR_PROTOCOL    Connector;
  UINTN                          Base;

  BOOLEAN                        Flip;        // plug reversed: DP lanes on pads 0/1
  BOOLEAN                        PartnerHpd;
  volatile BOOLEAN               Busy;        // the GOP is using DP0 (the service timer keeps off)
  BOOLEAN                        Gone;        // unplugged: DP0 is not touched any more
  CHAR8                          Pin;

  //
  // The sink, from its DPCD (dw_dp_link_parse).
  //
  BOOLEAN                        Present;
  UINT8                          Dpcd[DP_RECEIVER_CAP_SIZE];
  UINT8                          Revision;
  UINT32                         MaxRate;     // DRM units: 162000 .. 810000
  UINT32                         MaxLanes;    // 1 or 2 (two DP lanes next to USB3)
  BOOLEAN                        EnhancedFraming;
  BOOLEAN                        Tps3;
  BOOLEAN                        Tps4;
  BOOLEAN                        ChannelCoding;
  BOOLEAN                        Ssc;

  //
  // The link as trained (dw_dp_link).
  //
  UINT32                         Rate;
  UINT32                         Lanes;
  UINT8                          Swing[2];
  UINT8                          PreEmph[2];
  BOOLEAN                        SwingMax[2];
  BOOLEAN                        PreEmphMax[2];
  BOOLEAN                        ClockRecovered;
  BOOLEAN                        ChannelEqualized;

  BOOLEAN                        Streaming;
  DRM_DISPLAY_MODE               StreamMode;

  UINT32                         AuxErrors;
} USBC_DP;

#define USBC_DP_FROM_CONNECTOR(a)  CR (a, USBC_DP, Connector, USBC_DP_SIGNATURE)

//
// DwDp.c
//
VOID
DwDpInitHw (
  IN USBC_DP  *Dp
  );

EFI_STATUS
DwDpReadCaps (
  IN USBC_DP  *Dp
  );

EFI_STATUS
DwDpReadEdid (
  IN  USBC_DP  *Dp,
  OUT UINT8    *Edid,
  IN  UINTN    Size
  );

EFI_STATUS
DwDpEnable (
  IN USBC_DP                 *Dp,
  IN CONST DRM_DISPLAY_MODE  *Mode
  );

VOID
DwDpDisable (
  IN USBC_DP  *Dp
  );

#endif // USBC_DP_DISPLAY_H_
