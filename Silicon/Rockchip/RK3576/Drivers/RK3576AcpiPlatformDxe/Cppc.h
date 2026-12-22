/** @file
 *
 *  CPU frequency scaling for an ACPI OS (setup option "CPU Frequency
 *  Scaling", PcdAcpiCpuDvfs).  See Cppc.c.
 *
 *  Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef RK3576_ACPI_CPPC_H_
#define RK3576_ACPI_CPPC_H_

#include <Uefi.h>
#include <IndustryStandard/Acpi.h>

/**
  Whether a table is one of those installed at ReadyToBoot, when it is known
  whether BL31 serves the CPPC registers: the CPPC tables, and the two that
  stay out when it does.
**/
BOOLEAN
CppcIsLateTable (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Table
  );

/**
  Whether CPU frequency scaling, on, off or not decided yet, keeps a table
  from being installed now.  Always FALSE for the tables the firmware had
  before this option as long as the option is off.
**/
BOOLEAN
CppcHoldsBack (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Table
  );

/**
  At ReadyToBoot: ask BL31 to serve the registers and test that it does.

  @retval TRUE   The late tables have to be installed now.
  @retval FALSE  The option is off or not possible here: nothing to do.
**/
BOOLEAN
CppcReadyToBoot (
  VOID
  );

/**
  At ExitBootServices, for Windows: start BL31's service.

  @retval TRUE   BL31 owns the PMIC's I2C bus from here on; the caller hides
                 it from the OS.
**/
BOOLEAN
CppcStart (
  VOID
  );

#endif // RK3576_ACPI_CPPC_H_
