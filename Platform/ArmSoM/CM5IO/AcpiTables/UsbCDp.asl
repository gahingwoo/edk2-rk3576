/** @file
 *
 *  SSDT: the CM5-IO's USB-C port with DisplayPort, for woa-rockchip's
 *  rkusbcpd (RKCP7302): PD, DisplayPort Alt Mode and the port's 5 V under
 *  Windows, for a monitor plugged in after boot (docs/usbc-dp.md).
 *
 *  From rk3576-armsom-cm5-io.dts: usb-typec@22 on &i2c0, its interrupt on
 *  GPIO0_B4, vcc_5v0_typec0 on GPIO2_B6, active high, sbu1-dc-gpios GPIO4_C4
 *  and sbu2-dc-gpios GPIO4_C5.  Three GpioIo are what tells rkusbcpd that the
 *  port carries DisplayPort.
 *
 *  Installed with "USB-C DisplayPort" on in setup (PcdUsbcDp).  The ES8388
 *  is on the same bus; Windows' I2C driver serves both.  The RTC is not.
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

DefinitionBlock ("UsbCDp.aml", "SSDT", 2, "RKCP  ", "RKUSBCDP", 1)
{
  External (\_SB.I2C0, DeviceObj)
  External (\_SB.GPI0, DeviceObj)
  External (\_SB.GPI2, DeviceObj)
  External (\_SB.GPI4, DeviceObj)

  Scope (\_SB.I2C0) {
    Device (PDC0) {
      Name (_HID, "RKCP7302")
      Name (_UID, 0)
      Name (_DEP, Package () { \_SB.GPI0, \_SB.GPI2, \_SB.GPI4 })
      Name (_CRS, ResourceTemplate () {
        I2cSerialBusV2 (0x0022, ControllerInitiated, 400000,
                        AddressingMode7Bit, "\\_SB.I2C0",
                        0x00, ResourceConsumer, , Exclusive,)
        // INT_N, GPIO0_B4
        GpioInt (Edge, ActiveLow, Exclusive, PullUp, 0, "\\_SB.GPI0") { 12 }
        // VBUS switch, GPIO2_B6
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionNoneAndPreserve,
                "\\_SB.GPI2", 0, ResourceConsumer, ,) { 14 }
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
