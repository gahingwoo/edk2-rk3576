/** @file
 *
 *  Board code for the @VENDORNAME@ @NAME@ (RK3576)
 *  Made by scripts/new-board.py.
 *
 *  Copyright (c) 2021, Rockchip Limited.
 *  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include <Base.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/GpioLib.h>
#include <Library/RockchipPlatformLib.h>
#include <Library/TimerLib.h>
#include <Soc.h>
#include <VarStoreData.h>

/*
 * The pins of this board.  NOT_SET is never driven.
 *
 * "gpio = <&gpio0 RK_PD3 GPIO_ACTIVE_HIGH>" in a device tree is
 * { 0, GPIO_PIN_PD3, ACTIVE_HIGH } here.  "scripts/new-board.py --check @ID@"
 * lists the pins of the board's device tree in this form.  A wrong pin can
 * short an output or switch a supply on: compare with the schematic.
 */
typedef struct {
  UINT8    Bank;    /* 0 to 4 */
  UINT8    Pin;
  UINT8    On;      /* the level that means on */
} BOARD_PIN;

#define ACTIVE_HIGH  1
#define ACTIVE_LOW   0
#define NOT_SET      { 0xFF, 0, 0 }

/* NEW-BOARD[storage]: pin that powers the SD slot (vmmc-supply of &sdmmc), if it has one */
STATIC CONST BOARD_PIN  mSdPower = NOT_SET;

/* NEW-BOARD[display]: pin that HDMI needs: its 5 V or level shifter (&hdmi, hdmi-con, or only in the schematic) */
STATIC CONST BOARD_PIN  mHdmiPower = NOT_SET;

/* NEW-BOARD[usb]: 5 V of the USB-A ports: phy-supply or vbus-supply of &u2phy1_otg and the hub */
STATIC CONST BOARD_PIN  mUsbHostPower = NOT_SET;

/* NEW-BOARD[usb]: 5 V of a second USB-A port, or the hub's reset or power pin */
/* Never the 5 V of a USB-C port: with a charger plugged in, two supplies meet. */
STATIC CONST BOARD_PIN  mUsbHostPower2 = NOT_SET;

/* NEW-BOARD[ethernet]: reset of the Ethernet chip: reset-gpios of the PHY under &mdio0 (or snps,reset-gpio) */
STATIC CONST BOARD_PIN  mPhyReset = NOT_SET;

/* NEW-BOARD[extras]: 3.3 V of the M.2 or PCIe slot: vpcie3v3-supply of &pcie0 */
STATIC CONST BOARD_PIN  mPciePower = NOT_SET;

/* NEW-BOARD[extras]: PCIe reset: reset-gpios of &pcie0. Always ACTIVE_LOW here, whatever the device tree says */
STATIC CONST BOARD_PIN  mPcieReset = NOT_SET;

/* NEW-BOARD[serial]: power LED (gpio-leds). A good first pin, because you can see it */
STATIC CONST BOARD_PIN  mPowerLed = NOT_SET;

/* NEW-BOARD[extras]: the fan's pin (pwm-fan), used as on or off */
STATIC CONST BOARD_PIN  mFan = NOT_SET;

STATIC
VOID
BoardPinSet (
  IN CONST BOARD_PIN  *Pin,
  IN BOOLEAN          On
  )
{
  if (Pin->Bank > 4) {
    return;
  }

  GpioPinWrite (Pin->Bank, Pin->Pin, (BOOLEAN)(On ? Pin->On : !Pin->On));
  GpioPinSetDirection (Pin->Bank, Pin->Pin, GPIO_PIN_OUTPUT);
  GpioPinSetFunction (Pin->Bank, Pin->Pin, 0);
}

/* Only called with RK3576_GMAC_ENABLE */
VOID
EFIAPI
GmacIomux (
  IN UINT32  Id
  )
{
  if (Id != 0) {
    return;
  }

  /* NEW-BOARD[ethernet]: these are the eth0m0 pins. For eth0m1 in pinctrl-0 of &gmac0 take them from rk3576-pinctrl.dtsi */
  GpioPinSetFunction (3, GPIO_PIN_PA5, 3);   /* mdio */
  GpioPinSetFunction (3, GPIO_PIN_PA6, 3);   /* mdc */
  GpioPinSetFunction (3, GPIO_PIN_PA7, 3);   /* rxctl */
  GpioPinSetFunction (3, GPIO_PIN_PB2, 3);   /* rxd0 */
  GpioPinSetFunction (3, GPIO_PIN_PB1, 3);   /* rxd1 */
  GpioPinSetFunction (3, GPIO_PIN_PD3, 3);   /* rxd2 */
  GpioPinSetFunction (3, GPIO_PIN_PD2, 3);   /* rxd3 */
  GpioPinSetFunction (3, GPIO_PIN_PD1, 3);   /* rxclk */
  GpioPinSetFunction (3, GPIO_PIN_PB3, 3);   /* txctl */
  GpioPinSetFunction (3, GPIO_PIN_PB5, 3);   /* txd0 */
  GpioPinSetFunction (3, GPIO_PIN_PB4, 3);   /* txd1 */
  GpioPinSetFunction (3, GPIO_PIN_PC3, 3);   /* txd2 */
  GpioPinSetFunction (3, GPIO_PIN_PC2, 3);   /* txd3 */
  GpioPinSetFunction (3, GPIO_PIN_PB6, 3);   /* txclk */

  /* NEW-BOARD[ethernet]: with ethm0_clk0_25m_out in pinctrl-0 the chip gives the PHY its clock: add the next line */
  /* GpioPinSetFunction (3, GPIO_PIN_PA4, 3); */
}

VOID
EFIAPI
GmacIoPhyReset (
  IN UINT32   Id,
  IN BOOLEAN  Enable
  )
{
  if (Id == 0) {
    BoardPinSet (&mPhyReset, Enable);
  }
}

/* Only called with RK_I2C_ENABLE, for the buses in PcdI2cSlaveBuses */
VOID
EFIAPI
I2cIomux (
  UINT32  id
  )
{
  if (id == 2) {
    /* i2c2m0: SCL GPIO0 PB7, SDA GPIO0 PC0; PCLK_I2C2 and CLK_I2C2 on */
    MmioWrite32 (CRU_CLKGATE_CON (12), (BIT1 | BIT13) << 16);
    GpioPinSetFunction (0, GPIO_PIN_PB7, 9);
    GpioPinSetFunction (0, GPIO_PIN_PC0, 9);
  }
}

VOID
EFIAPI
UsbPortPowerEnable (
  VOID
  )
{
  BoardPinSet (&mUsbHostPower, TRUE);
  BoardPinSet (&mUsbHostPower2, TRUE);
}

VOID
EFIAPI
PcieIoInit (
  UINT32  Segment
  )
{
}

VOID
EFIAPI
PciePowerEn (
  UINT32   Segment,
  BOOLEAN  Enable
  )
{
  if (Segment == 0) {
    BoardPinSet (&mPciePower, Enable);
  }
}

VOID
EFIAPI
PciePeReset (
  UINT32   Segment,
  BOOLEAN  Enable
  )
{
  if (Segment == 0) {
    BoardPinSet (&mPcieReset, Enable);
  }
}

VOID
EFIAPI
PwmFanIoSetup (
  VOID
  )
{
}

VOID
EFIAPI
PwmFanSetSpeed (
  IN UINT32  Percentage
  )
{
  BoardPinSet (&mFan, Percentage != 0);
}

VOID
EFIAPI
PlatformInitLeds (
  VOID
  )
{
  BoardPinSet (&mPowerLed, TRUE);
}

VOID
EFIAPI
PlatformSetStatusLed (
  IN BOOLEAN  Enable
  )
{
  BoardPinSet (&mPowerLed, Enable);
}

/* Runs early, before storage, USB and the display */
VOID
EFIAPI
PlatformEarlyInit (
  VOID
  )
{
  DEBUG ((DEBUG_ERROR, "Board: @VENDORNAME@ @NAME@\n"));
  BoardPinSet (&mPowerLed, TRUE);
}

CONST EFI_GUID *
EFIAPI
PlatformGetDtbFileGuid (
  IN UINT32  CompatMode
  )
{
  /* FILE_GUID in DeviceTree/Mainline.inf, the only device tree here */
  STATIC CONST EFI_GUID  MainlineDtb = @GUID_DTB_C@;

  return &MainlineDtb;
}

/*
 * What this board does not have, or not yet.  The other boards under
 * Platform/ show how each is done: USB-C with a FUSB302, SDIO Wi-Fi and the
 * 40-pin header in Platform/LCKFB/TaishanPi3M.
 */
USB_TYPEC_ORIENTATION
EFIAPI
UsbTypeCGetOrientation (
  IN UINT32  Port
  )
{
  return UsbTypeCOrientationUnknown;
}

EFI_STATUS
EFIAPI
UsbDevicePortPrepare (
  IN UINT32  Port
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
UsbDevicePortAttached (
  IN  UINT32                 Port,
  OUT BOOLEAN                *Attached,
  OUT USB_TYPEC_ORIENTATION  *Orientation
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
UsbTypeCDpAltModeEnter (
  IN  UINT32              Port,
  IN  UINT32              Flags,
  OUT USB_TYPEC_DP_STATE  *State
  )
{
  State->Active        = FALSE;
  State->Hpd           = FALSE;
  State->PinAssignment = '-';
  State->Orientation   = UsbTypeCOrientationUnknown;
  State->Source        = FALSE;
  State->NoDp          = TRUE;
  return EFI_UNSUPPORTED;
}

UINT32
EFIAPI
UsbTypeCDpService (
  IN  UINT32   Port,
  OUT BOOLEAN  *Hpd
  )
{
  *Hpd = FALSE;
  return 0;
}

EFI_STATUS
EFIAPI
PlatformSdioWifiInit (
  VOID
  )
{
  return EFI_UNSUPPORTED;
}

CONST PIN40_CONFIG *
EFIAPI
PlatformGetPin40Config (
  VOID
  )
{
  return NULL;
}

/* For RK3588 boards with the PMIC on SPI; nothing calls these on RK3576. */
VOID
EFIAPI
Rk806SpiIomux (
  VOID
  )
{
}

VOID
EFIAPI
Rk806Configure (
  VOID
  )
{
}

VOID
EFIAPI
SetCPULittleVoltage (
  IN UINT32  Microvolts
  )
{
}

/*
 * The rest belongs to the chip, not to the board, and is the same in every
 * board here (@SOC_FROM@).
 */
