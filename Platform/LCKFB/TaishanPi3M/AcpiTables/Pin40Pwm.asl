/** @file
 *
 *  [SSDT] The TaishanPi 3M's 40-pin header PWM pins, for Windows applications
 *  (woa-rockchip rkpwm).  Installed only when "40-pin PWM" is on in setup
 *  (PcdPin40Pwm, off by default); RK3576Dxe sets the pins and clock under
 *  the same option (Tspi3mPin40.c, Pin40.c).  Off, the pins are GPIOs and the
 *  RhProxy SSDT lists them as such.
 *
 *    PWM1 channel 1  header pin 12 (GPIO0_B5)  0x2add1000
 *    PWM1 channel 0  header pin 29 (GPIO2_C0)  0x2add0000
 *    PWM1 channel 5  header pin 35 (GPIO0_D2)  0x2add5000
 *
 *  Not run on this board yet.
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
    include ("Pwm40.asl")

    RK_PWM40 (P1C1, 17, 0x2add1000)
    RK_PWM40 (P1C0, 16, 0x2add0000)
    RK_PWM40 (P1C5, 21, 0x2add5000)
  }
}
