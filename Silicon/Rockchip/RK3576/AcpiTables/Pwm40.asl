/** @file
 *
 *  [SSDT body] One RK3576 PWM channel (PWM v4) for Windows applications:
 *  woa-rockchip rkpwm (ACPI\RKCP3007), Windows.Devices.Pwm.
 *
 *  Included by a board's 40-pin PWM SSDT (OEM table ID "RKPWM40"), inside
 *  Scope (\_SB), before RK_PWM40 (Name, Uid, Base) is used once per pin:
 *
 *    Name  the device name
 *    Uid   16 * controller + channel, so PWM1 channel 2 is 18
 *    Base  the channel's registers:
 *          PWM1 0x2add0000, PWM2 0x2ade0000, plus 0x1000 per channel
 *
 *  RK3576AcpiPlatformDxe installs that SSDT only when "40-pin PWM" is on in
 *  setup, and RK3576Dxe then sets the pins and clk_pwmN = xin24m (Pin40.c),
 *  which is the "clock-frequency" below.  Never declare a channel the board
 *  uses for its fan or a backlight.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#define RK_PWM40(DevName, Uid, Base) \
  Device (DevName) { \
    Name (_HID, "RKCP3007") \
    Name (_UID, Uid) \
    Name (_CRS, ResourceTemplate () { \
      Memory32Fixed (ReadWrite, Base, 0x1000) \
    }) \
    Name (_DSD, Package () { \
      ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"), \
      Package () { \
        Package () { "clock-frequency", 24000000 }, \
      } \
    }) \
    Method (_STA) { \
      Return (0xF) \
    } \
  }
