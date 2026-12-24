/** @file
 *
 *  SSDT: the TaishanPi 3M's USB-C port controller, a FUSB302 at 0x22 on
 *  I2C2, for woa-rockchip's rkusbcpd (RKCP7302): it switches the port's 5 V
 *  under Windows.
 *
 *  From rk3576-lckfb-tspi-3m.dts: usb-typec@22 on &i2c2, vcc_5v0_typec on
 *  GPIO0_B6, active high. The switch is "NoneAndPreserve" so that the level
 *  survives a driver update: a disk on the port keeps its power.
 *
 *  Installed only with "USB-C port driver" on in setup (PcdAcpiUsbcPort, off
 *  by default).  The RTC is on the same bus and the firmware's runtime
 *  services would read it without asking Windows: with the option on they use
 *  the virtual clock (PcdRtcBusUsedByOs).
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

DefinitionBlock ("UsbC.aml", "SSDT", 2, "RKCP  ", "RKUSBC  ", 1)
{
  External (\_SB.I2C2, DeviceObj)
  External (\_SB.GPI0, DeviceObj)

  Scope (\_SB.I2C2) {
    Device (PDC0) {
      Name (_HID, "RKCP7302")
      Name (_UID, 0)
      Name (_DEP, Package () { \_SB.GPI0 })
      Name (_CRS, ResourceTemplate () {
        I2cSerialBusV2 (0x0022, ControllerInitiated, 100000,
                        AddressingMode7Bit, "\\_SB.I2C2",
                        0x00, ResourceConsumer, , Exclusive,)
        // GPIO0_B6
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionNoneAndPreserve,
                "\\_SB.GPI0", 0, ResourceConsumer, ,) { 14 }
      })
      Method (_STA) { Return (0xF) }
    }
  }
}
