/** @file
 *
 *  [SSDT] The ROCK 4D's 40-pin header PWM pins, for Windows applications
 *  (woa-rockchip rkpwm).  Installed only when "40-pin PWM" is on in setup
 *  (PcdPin40Pwm, off by default); RK3576Dxe sets the pins and clock under
 *  the same option (Rock4dPin40.c, Pin40.c).  Off, the pins are GPIOs and the
 *  RhProxy SSDT lists them as such.
 *
 *    PWM1 channel 0  header pin 13 (GPIO2_C0)  0x2add0000
 *    PWM1 channel 2  header pin 33 (GPIO1_C2)  0x2add2000
 *    PWM1 channel 3  header pin 35 (GPIO1_D2)  0x2add3000
 *    PWM1 channel 4  header pin 38 (GPIO1_D3)  0x2add4000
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

    RK_PWM40 (P1C0, 16, 0x2add0000)
    RK_PWM40 (P1C2, 18, 0x2add2000)
    RK_PWM40 (P1C3, 19, 0x2add3000)
    RK_PWM40 (P1C4, 20, 0x2add4000)
  }
}
