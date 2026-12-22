/** @file
 *
 *  [SSDT] The CM5-IO's 40-pin header PWM pins, for Windows applications
 *  (woa-rockchip rkpwm).  Installed only when "40-pin PWM" is on in setup
 *  (PcdPin40Pwm, off by default); RK3576Dxe sets the pins and clock under
 *  the same option (Cm5ioPin40.c, Pin40.c).  Off, the pins are GPIOs and the
 *  RhProxy SSDT lists them as such.
 *
 *    PWM2 channel 1  header pin 16 (GPIO2_D1)  0x2ade1000
 *    PWM2 channel 0  header pin 18 (GPIO2_D0)  0x2ade0000
 *
 *  The board's fan is another PWM2 channel, which rkpwm refuses.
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

    RK_PWM40 (P2C1, 33, 0x2ade1000)
    RK_PWM40 (P2C0, 32, 0x2ade0000)
  }
}
