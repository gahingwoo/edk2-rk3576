/** @file
 *
 *  CPU frequency scaling for an ACPI OS, both clusters up to 1608 MHz.
 *  See CppcBody.asl.
 *
 *  Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include "RK3576Cppc.h"

#define LIT_TOP  CPPC_DEFAULT_MHZ
#define BIG_TOP  CPPC_DEFAULT_MHZ

DefinitionBlock ("Cppc1608.aml", "SSDT", 2, "RKCP  ", "RKCPPC16", 1)
{
  include ("CppcBody.asl")
}
