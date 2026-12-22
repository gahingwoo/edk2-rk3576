/** @file
 *
 *  BL31's CPU frequency scaling diagnostics as thermal zones without trip
 *  points, so that they can be read in Windows with no driver and no serial
 *  console (docs/dev/cpu-scaling.md).  Installed only with "CPU Frequency
 *  Scaling" set to "Enabled, with diagnostics".
 *
 *    (Get-CimInstance -Namespace root/wmi MSAcpi_ThermalZoneTemperature)
 *    CurrentTemperature - 2732 is the number.
 *
 *    TZC0  A53 clock set, MHz        TZC1  A72 clock set, MHz
 *    TZC2  A53 clock measured, MHz   TZC3  A72 clock measured, MHz
 *    TZC4  A53 rail set, mV          TZC5  A72 rail set, mV
 *    TZC6  commands answered, modulo 10000
 *    TZC7  poll timer ticks, modulo 10000
 *    TZC8  regulator or clock errors, plus 5000 when the timer has stopped
 *
 *  Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include "RK3576Cppc.h"

#define DIAG_ZONE(Zone, Value)                    \
    ThermalZone (Zone) {                          \
      Name (_TZP, 20)                             \
      Method (_TMP, 0, Serialized) {              \
        If (DMAG != 0x47445043) { Return (2732) } \
        Return (2732 + (Value))                   \
      }                                           \
    }

DefinitionBlock ("CppcDiag.aml", "SSDT", 2, "RKCP  ", "RKCPPCDG", 1)
{
  Scope (\_SB)
  {
    OperationRegion (CPDG, SystemMemory, RK3576_CPPC_DIAG_BASE, 0x44)
    Field (CPDG, DWordAcc, NoLock, Preserve) {
      DMAG, 32,     // 0x00 "CPDG" once BL31 has set the page up
      DVER, 32,
      DTCK, 32,     // 0x08 poll timer ticks
      DRDS, 32,     // 0x0C Read commands
      DWRS, 32,     // 0x10 Write commands
      DOTH, 32,
      DERR, 32,     // 0x18 regulator or clock errors
      DLAT, 32,
      DSTP, 32,     // 0x20 why the poll timer stopped
      DSM0, 32,     // 0x24 MHz set
      DSM1, 32,
      DRM0, 32,     // 0x2C MHz measured
      DRM1, 32,
      DUV0, 32,     // 0x34 uV set
      DUV1, 32,
      DDS0, 32,
      DDS1, 32,
    }

    DIAG_ZONE (TZC0, DSM0)
    DIAG_ZONE (TZC1, DSM1)
    DIAG_ZONE (TZC2, DRM0)
    DIAG_ZONE (TZC3, DRM1)
    DIAG_ZONE (TZC4, DUV0 / 1000)
    DIAG_ZONE (TZC5, DUV1 / 1000)
    DIAG_ZONE (TZC6, (DRDS + DWRS) % 10000)
    DIAG_ZONE (TZC7, DTCK % 10000)
    DIAG_ZONE (TZC8, (DERR % 5000) + ((DSTP != 0) & 1) * 5000)
  }
}
