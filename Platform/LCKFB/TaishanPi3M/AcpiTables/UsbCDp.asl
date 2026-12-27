/** @file
 *
 *  SSDT: the TaishanPi 3M's USB-C port with DisplayPort, for woa-rockchip's
 *  rkusbcpd (RKCP7302): PD, DisplayPort Alt Mode and the port's 5 V under
 *  Windows, for a monitor plugged in after boot (docs/usbc-dp.md).
 *
 *  From rk3576-lckfb-tspi-3m.dts: usb-typec@22 on &i2c2, its interrupt on
 *  GPIO0_B4, vcc_5v0_typec on GPIO0_B6, active high; the SBU bias pins from
 *  the schematic (v1.4), the same as the CM5-IO's sbu1/sbu2-dc-gpios.  Three
 *  GpioIo are what tells rkusbcpd that the port carries DisplayPort: UsbC.asl
 *  has one, and an older rkusbcpd uses the first one only.
 *
 *  Installed with "USB-C DisplayPort" on in setup (PcdUsbcDp), instead of
 *  UsbC.asl.  The RTC is on the same bus: the firmware's runtime services
 *  then use the virtual clock (PcdRtcBusUsedByOs).
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

DefinitionBlock ("UsbCDp.aml", "SSDT", 2, "RKCP  ", "RKUSBCDP", 1)
{
  External (\_SB.I2C2, DeviceObj)
  External (\_SB.GPI0, DeviceObj)
  External (\_SB.GPI4, DeviceObj)

  Scope (\_SB.I2C2) {
    Device (PDC0) {
      Name (_HID, "RKCP7302")
      Name (_UID, 0)
      Name (_DEP, Package () { \_SB.GPI0, \_SB.GPI4 })
      Name (_CRS, ResourceTemplate () {
        I2cSerialBusV2 (0x0022, ControllerInitiated, 400000,
                        AddressingMode7Bit, "\\_SB.I2C2",
                        0x00, ResourceConsumer, , Exclusive,)
        // INT_N, GPIO0_B4
        GpioInt (Edge, ActiveLow, Exclusive, PullUp, 0, "\\_SB.GPI0") { 12 }
        // VBUS switch, GPIO0_B6
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionNoneAndPreserve,
                "\\_SB.GPI0", 0, ResourceConsumer, ,) { 14 }
        // SBU1 and SBU2 bias, GPIO4_C4 and GPIO4_C5
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionNoneAndPreserve,
                "\\_SB.GPI4", 0, ResourceConsumer, ,) { 20 }
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionNoneAndPreserve,
                "\\_SB.GPI4", 0, ResourceConsumer, ,) { 21 }
      })
      Method (_STA) { Return (0xF) }
    }
  }
}
