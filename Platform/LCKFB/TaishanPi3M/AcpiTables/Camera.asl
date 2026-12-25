/** @file
 *
 *  Secondary System Description Table (SSDT): the TaishanPi 3M's CSI3
 *  camera connector with a Sony IMX415 module, for bring-up.
 *
 *  Not installed: RK3576AcpiPlatformDxe skips any SSDT with OEM table ID
 *  "RKCAM415" until the setup option for it exists (default off).  The
 *  driver is woa-rockchip rkimx415 (RKCP0415), which only powers the module
 *  and reads the sensor id.
 *
 *  From the vendor device tree (rk3576-lckfb-tspi-3m-csi3.dtsi and
 *  -core.dtsi, Rockchip and LCKFB, GPL-2.0+ OR MIT):
 *    I2C6 (pins i2c6m1, GPIO1_C2 and GPIO1_C3), the module answers on 0x1A
 *      or on 0x37
 *    reset   GPIO3_D5
 *    pwdn    GPIO3_C7
 *    supply  GPIO0_C4, high = on (vcc_1v2/1v8/2v8_mipi_csi share it)
 *    clock   CLK_MIPI_CAMERAOUT_M2 on GPIO4_A1 (cam_clk2_out_m0), 37.125 MHz
 *    4 data lanes to csi2_dphy3
 *
 *  The firmware has to set the I2C6 pins and the clock before the OS
 *  starts; that part is not written yet.
 *
 *  _CRS order is the driver's: I2C addresses, then reset, pwdn, supply.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

DefinitionBlock ("Camera.aml", "SSDT", 2, "RKCP  ", "RKCAM415", 1)
{
  External (\_SB.GPI0, DeviceObj)
  External (\_SB.GPI3, DeviceObj)
  External (\_SB.I2C6, DeviceObj)

  Scope (\_SB.I2C6) {
    Device (CAM0) {
      Name (_HID, "RKCP0415")
      Name (_UID, 0)
      Name (_CRS, ResourceTemplate () {
        I2cSerialBusV2 (0x001a, ControllerInitiated, 400000,
                        AddressingMode7Bit, "\\_SB.I2C6",
                        0x00, ResourceConsumer, , Exclusive,)
        I2cSerialBusV2 (0x0037, ControllerInitiated, 400000,
                        AddressingMode7Bit, "\\_SB.I2C6",
                        0x00, ResourceConsumer, , Exclusive,)
        // reset: GPIO3_D5
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionOutputOnly,
                "\\_SB.GPI3", 0, ResourceConsumer, ,) { 29 }
        // pwdn: GPIO3_C7
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionOutputOnly,
                "\\_SB.GPI3", 0, ResourceConsumer, ,) { 23 }
        // supply enable: GPIO0_C4
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionOutputOnly,
                "\\_SB.GPI0", 0, ResourceConsumer, ,) { 20 }
      })
      Method (_STA) { Return (0xf) }
    }
  }
}
