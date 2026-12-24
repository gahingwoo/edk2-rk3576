/** @file
 *
 *  [SSDT] PWM on the TaishanPi 3M's 40-pin header for Windows.  Installed
 *  together with Pin40RhProxy.asl, only when "40-pin GPIO/I2C/SPI for apps"
 *  is on in setup (PcdPin40RhProxy); RK3576Dxe muxes the two pins and opens
 *  the PWM2 clocks under the same option (Tspi3mPin40.c, Pin40.c).
 *
 *  One device per PWM channel, _UID = channel number:
 *
 *    PWM2 ch6  0x2ADE6000  header pin 22  GPIO2_D6  pwm2m2_ch6, mux 13
 *    PWM2 ch7  0x2ADE7000  header pin 36  GPIO2_D7  pwm2m2_ch7, mux 13
 *
 *  PWM2 channel n is at 0x2ADE0000 + n * 0x1000; its clock is CLK_PWM2 from
 *  xin24m, 24 MHz (Rk3576PwmLib.c).  Pin 33 (GPIO4_A7) is PWM2 ch6 as well
 *  (pwm2m0_ch6) and is not offered: one channel is one output.
 *
 *  OPEN, not described here: the header pins on PWM0 and PWM1.  Their
 *  register bases are known (pwm0 0x27330000 + n * 0x1000, pwm1
 *  0x2ADD0000 + n * 0x1000), but their clocks (CLK_PMU1PWM/PCLK_PMU1PWM,
 *  CLK_PWM1/PCLK_PWM1) have not been checked against a clock driver:
 *
 *    pin 12  GPIO0_B5  PWM1 ch1 (pwm1m0_ch1, mux 12)
 *    pin 35  GPIO0_D2  PWM1 ch5 (pwm1m0_ch5, mux 12)
 *    pin 29  GPIO2_C0  PWM1 ch0 (pwm1m2_ch0, mux 13)
 *    pin 13  GPIO2_C6  PWM1 ch5 (pwm1m2_ch5, mux 13; same channel as pin 35)
 *    pin 32  GPIO2_C7  PWM0 ch1 (pwm0m2_ch1, mux 13)
 *    pin 33  GPIO4_A7  PWM2 ch6 (pwm2m0_ch6, mux 13; same channel as pin 22)
 *
 *  NOT RUN ON HARDWARE.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include "AcpiTables.h"

DefinitionBlock ("Pin40Pwm.aml", "SSDT", 2, "RKCP  ", "RKPWM40 ", 1)
{
  Scope (\_SB_)
  {
    Device (PWM6)
    {
      Name (_HID, "RKCP3007")
      Name (_UID, 6)
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0x2ADE6000, 0x1000)
      })
      Name (_DSD, Package () {
        ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "clock-frequency", 24000000 },
          Package (2) { "rockchip,pwm-name", "PWM2_CH6" },
        }
      })
      Method (_STA) { Return (0xF) }
    }

    Device (PWM7)
    {
      Name (_HID, "RKCP3007")
      Name (_UID, 7)
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0x2ADE7000, 0x1000)
      })
      Name (_DSD, Package () {
        ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "clock-frequency", 24000000 },
          Package (2) { "rockchip,pwm-name", "PWM2_CH7" },
        }
      })
      Method (_STA) { Return (0xF) }
    }
  }
}
