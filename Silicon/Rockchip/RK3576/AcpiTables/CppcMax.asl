/** @file
 *
 *  CPU frequency scaling for an ACPI OS, A53 up to 2016 MHz, A72 up to 2208 MHz.
 *  See CppcBody.asl.
 *
 *  Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include "RK3576Cppc.h"

#define LIT_TOP  CPPC_LIT_MAX_MHZ
#define BIG_TOP  CPPC_BIG_MAX_MHZ

DefinitionBlock ("CppcMax.aml", "SSDT", 2, "RKCP  ", "RKCPPCMX", 1)
{
  include ("CppcBody.asl")
}
