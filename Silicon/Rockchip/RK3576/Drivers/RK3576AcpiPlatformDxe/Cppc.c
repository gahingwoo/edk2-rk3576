/** @file
 *
 *  CPU frequency scaling for an ACPI OS (setup option "CPU Frequency
 *  Scaling", PcdAcpiCpuDvfs, off by default).
 *
 *  BL31 does the work (tfa/files, rk3576_cppc.c): it answers the CPPC
 *  registers of one PCC subspace and moves the clock and the voltage of each
 *  cluster.  This file decides whether the OS hears of it.
 *
 *    EndOfDxe          The option is on, this is a plain RK3576, its TSADC
 *                      is running and BL31 has the service: hold back
 *                      CpuIdleWfi.asl and PwrKey.asl.  Touches no hardware,
 *                      so setup stays reachable whatever happens later.
 *    ReadyToBoot       RK_SIP_CPPC_ENABLE, then one PCC command, sent the way
 *                      the OS sends it.  Answered: install Pcct.aslc and
 *                      Cppc1608.asl or CppcMax.asl.  Not answered: install
 *                      the two tables held back, and the board is as it is
 *                      with the option off.
 *    ExitBootServices  For Windows, start BL31's service and hide I2C1.  Any
 *                      other OS keeps the clocks the firmware set; Linux
 *                      drives the PMIC itself.
 *
 *  The power button of PwrKey.asl is a device on the PMIC, on the bus BL31
 *  takes, so the two options exclude each other and this one wins.  Core
 *  power-down ("CPU Idle States") would switch off the core that answers, so
 *  there that option wins; Windows does not boot with it anyway.
 *
 *  What came of it is in the volatile variable CpuDvfsDiag
 *  ({5c8a0e2d-3f6b-4e71-9a2c-7d14b6e0c3a9}, as on RK3588), an array of UINT32
 *  that exists only with the option on: see mDiag.
 *
 *  Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <IndustryStandard/Acpi65.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/OtpLib.h>
#include <Library/PcdLib.h>
#include <Library/Rk3576TsadcLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <RK3576Cppc.h>
#include <VarStoreData.h>

#include "Cppc.h"

#define OEM_ID_CPPC_1608  SIGNATURE_64 ('R', 'K', 'C', 'P', 'P', 'C', '1', '6')
#define OEM_ID_CPPC_MAX   SIGNATURE_64 ('R', 'K', 'C', 'P', 'P', 'C', 'M', 'X')
#define OEM_ID_CPPC_DIAG  SIGNATURE_64 ('R', 'K', 'C', 'P', 'P', 'C', 'D', 'G')
#define OEM_ID_WFI        SIGNATURE_64 ('R', 'K', 'W', 'F', 'I', ' ', ' ', ' ')
#define OEM_ID_PWRKEY     SIGNATURE_64 ('R', 'K', 'P', 'W', 'R', 'K', 'E', 'Y')

//
// PCC shared memory (ACPI 6.5, 14.1.1): command and status.
//
#define PCC_COMMAND          0x4
#define PCC_STATUS           0x6
#define PCC_COMMAND_READ     0x00
#define PCC_COMMAND_NONE     0xFF     // set by BL31 with its answer
#define PCC_STATUS_COMPLETE  BIT0

//
// OTP (CpuMaxFreq.c has the sources)
//
#define RK3576_OTP_CPU_CODE_OFFSET       0x02
#define RK3576_OTP_SPECIFICATION_OFFSET  0x08

typedef enum {
  CppcUndecided,
  CppcOff,
  CppcPending,    // possible, BL31 not asked yet
  CppcOn
} CPPC_STATE;

//
// How far it got, mDiag[1].
//
#define STAGE_IDLE_STATES   1     // "CPU Idle States" is on
#define STAGE_NO_TSADC      2     // no temperature to protect the chip with
#define STAGE_VARIANT       3     // not a plain RK3576
#define STAGE_NO_SERVICE    4     // this BL31 does not have it
#define STAGE_ENABLE        5     // refused, mDiag[2] is BL31's error
#define STAGE_MISMATCH      6     // addresses or clocks the tables do not have
#define STAGE_MEMORY        7     // the PCC page could not be mapped
#define STAGE_NO_ANSWER     8     // the test command was not answered
#define STAGE_INSTALLED     9

STATIC CPPC_STATE  mState = CppcUndecided;
STATIC BOOLEAN     mTopIsMax;

//
// [0] version (1)   [1] STAGE_*   [2] RK_SIP_CPPC_ENABLE's result
// [3] A53 and [4] A72 highest performance, MHz
// [5] A53 and [6] A72 rail voltage the firmware leaves, uV
// [7] poll timer ticks during the test   [8] test command answered after, us
//
STATIC UINT32  mDiag[9];

STATIC EFI_GUID  mDiagGuid = {
  0x5c8a0e2d, 0x3f6b, 0x4e71, { 0x9a, 0x2c, 0x7d, 0x14, 0xb6, 0xe0, 0xc3, 0xa9 }
};

STATIC
INT32
CppcSmc (
  IN  UINTN         Function,
  IN  UINTN         Argument,
  OUT ARM_SMC_ARGS  *Args
  )
{
  ZeroMem (Args, sizeof (*Args));
  Args->Arg0 = Function;
  Args->Arg1 = Argument;
  ArmCallSmc (Args);
  return (INT32)Args->Arg0;
}

STATIC
VOID
CppcFinish (
  IN CPPC_STATE  State,
  IN UINT32      Stage
  )
{
  mState   = State;
  mDiag[0] = 1;
  mDiag[1] = Stage;
  gRT->SetVariable (
         L"CpuDvfsDiag",
         &mDiagGuid,
         EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
         sizeof (mDiag),
         mDiag
         );
  DEBUG ((
    DEBUG_ERROR,
    "Cppc: %a (stage %u, BL31 %d, A53 %u MHz, A72 %u MHz)\n",
    (State == CppcOn) ? "on" : "not possible, clocks stay fixed",
    Stage,
    (INT32)mDiag[2],
    mDiag[3],
    mDiag[4]
    ));
}

/**
  TRUE for a plain RK3576: mainline has no operating points for the others
  (J, M, S), and Rockchip's give them other voltages.
**/
STATIC
BOOLEAN
IsPlainRk3576 (
  VOID
  )
{
  UINT8  CpuCode[2];
  UINT8  Specification;

  ZeroMem (CpuCode, sizeof (CpuCode));
  Specification = 0xFF;
  OtpRead (RK3576_OTP_CPU_CODE_OFFSET, sizeof (CpuCode), CpuCode);
  OtpRead (RK3576_OTP_SPECIFICATION_OFFSET, sizeof (Specification), &Specification);

  return (CpuCode[0] == 0x35) && (CpuCode[1] == 0x76) && ((Specification & 0x1F) <= 1);
}

STATIC
VOID
CppcDecide (
  VOID
  )
{
  ARM_SMC_ARGS  Args;

  mState = CppcOff;
  if (!FixedPcdGetBool (PcdAcpiCpuDvfsSupported) || (PcdGet8 (PcdAcpiCpuDvfs) == ACPI_CPU_DVFS_OFF)) {
    return;
  }

  if (PcdGet8 (PcdAcpiCpuIdleStates) != 0) {
    CppcFinish (CppcOff, STAGE_IDLE_STATES);
  } else if (!FixedPcdGetBool (PcdTsadcEnable) || !Rk3576TsadcIsRunning ()) {
    CppcFinish (CppcOff, STAGE_NO_TSADC);
  } else if (!IsPlainRk3576 ()) {
    CppcFinish (CppcOff, STAGE_VARIANT);
  } else if (CppcSmc (RK_SIP_CPPC_STATUS, 0, &Args) == -1) {
    CppcFinish (CppcOff, STAGE_NO_SERVICE);     // -1: SMC_UNK
  } else {
    mState = CppcPending;
  }
}

STATIC
BOOLEAN
IsSsdt (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Table,
  IN UINT64                             OemTableId
  )
{
  return (Table->Signature == EFI_ACPI_6_5_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
         (Table->OemTableId == OemTableId);
}

STATIC
BOOLEAN
IsPcct (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Table
  )
{
  return Table->Signature == EFI_ACPI_6_5_PLATFORM_COMMUNICATIONS_CHANNEL_TABLE_SIGNATURE;
}

BOOLEAN
CppcIsLateTable (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Table
  )
{
  return IsPcct (Table) ||
         IsSsdt (Table, OEM_ID_CPPC_1608) ||
         IsSsdt (Table, OEM_ID_CPPC_MAX) ||
         IsSsdt (Table, OEM_ID_CPPC_DIAG) ||
         IsSsdt (Table, OEM_ID_WFI) ||
         IsSsdt (Table, OEM_ID_PWRKEY);
}

BOOLEAN
CppcHoldsBack (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Table
  )
{
  if (mState == CppcUndecided) {
    CppcDecide ();
  }

  if (IsSsdt (Table, OEM_ID_WFI) || IsSsdt (Table, OEM_ID_PWRKEY)) {
    return mState != CppcOff;
  }

  if (IsPcct (Table)) {
    return mState != CppcOn;
  }

  if (IsSsdt (Table, OEM_ID_CPPC_1608)) {
    return (mState != CppcOn) || mTopIsMax;
  }

  if (IsSsdt (Table, OEM_ID_CPPC_MAX)) {
    return (mState != CppcOn) || !mTopIsMax;
  }

  if (IsSsdt (Table, OEM_ID_CPPC_DIAG)) {
    return (mState != CppcOn) || (PcdGet8 (PcdAcpiCpuDvfs) != ACPI_CPU_DVFS_ON_DIAG);
  }

  return FALSE;
}

/**
  Put the PCC page in the memory map as reserved write-back memory.

  Windows' ACPI driver maps PCC shared memory cached, and the HAL lets it do
  so only for a range the UEFI memory map describes as such.  BL31 maps the
  page cacheable as well.
**/
STATIC
EFI_STATUS
CppcMapPage (
  VOID
  )
{
  EFI_STATUS  Status;

  Status = gDS->AddMemorySpace (EfiGcdMemoryTypeReserved, RK3576_CPPC_PCC_BASE, EFI_PAGE_SIZE, EFI_MEMORY_WB);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return gDS->SetMemorySpaceAttributes (RK3576_CPPC_PCC_BASE, EFI_PAGE_SIZE, EFI_MEMORY_WB);
}

/**
  One PCC Read command, in the OS's order: command, status, doorbell.
**/
STATIC
BOOLEAN
CppcTest (
  VOID
  )
{
  ARM_SMC_ARGS  Args;
  UINT32        Waited;
  BOOLEAN       Answered;

  if (CppcSmc (RK_SIP_CPPC_POLL, 1, &Args) != 0) {
    return FALSE;
  }

  MmioWrite16 (RK3576_CPPC_PCC_BASE + PCC_COMMAND, PCC_COMMAND_READ);
  MmioWrite16 (RK3576_CPPC_PCC_BASE + PCC_STATUS, 0);
  MmioWrite32 (RK3576_CPPC_DOORBELL, 1);

  Answered = FALSE;
  for (Waited = 0; Waited < 20000; Waited += 50) {
    gBS->Stall (50);
    if ((MmioRead16 (RK3576_CPPC_PCC_BASE + PCC_STATUS) & PCC_STATUS_COMPLETE) != 0) {
      Answered = (MmioRead16 (RK3576_CPPC_PCC_BASE + PCC_COMMAND) == PCC_COMMAND_NONE);
      break;
    }
  }

  CppcSmc (RK_SIP_CPPC_STATUS, 0, &Args);
  mDiag[5] = (UINT32)Args.Arg3;
  mDiag[6] = (UINT32)RShiftU64 (Args.Arg3, 32);
  mDiag[7] = (UINT32)Args.Arg1;
  mDiag[8] = Waited;

  CppcSmc (RK_SIP_CPPC_POLL, 0, &Args);
  return Answered;
}

BOOLEAN
CppcReadyToBoot (
  VOID
  )
{
  ARM_SMC_ARGS  Args;
  INT32         Result;

  if (mState != CppcPending) {
    return FALSE;
  }

  Result = CppcSmc (
             RK_SIP_CPPC_ENABLE,
             ((UINTN)FixedPcdGet8 (PcdRk806I2cBus) << 8) | FixedPcdGet8 (PcdRk806I2cAddress),
             &Args
             );
  mDiag[2] = (UINT32)Result;
  if (Result != 0) {
    CppcFinish (CppcOff, STAGE_ENABLE);
    return TRUE;
  }

  mDiag[3]  = (UINT32)Args.Arg3 & 0xFFFF;
  mDiag[4]  = (UINT32)Args.Arg3 >> 16;
  mTopIsMax = (mDiag[3] == CPPC_LIT_MAX_MHZ) && (mDiag[4] == CPPC_BIG_MAX_MHZ);
  if ((Args.Arg1 != RK3576_CPPC_PCC_BASE) || (Args.Arg2 != RK3576_CPPC_DOORBELL) ||
      (!mTopIsMax && ((mDiag[3] != CPPC_DEFAULT_MHZ) || (mDiag[4] != CPPC_DEFAULT_MHZ))))
  {
    CppcFinish (CppcOff, STAGE_MISMATCH);
  } else if (EFI_ERROR (CppcMapPage ())) {
    CppcFinish (CppcOff, STAGE_MEMORY);
  } else if (!CppcTest ()) {
    CppcFinish (CppcOff, STAGE_NO_ANSWER);
  } else {
    CppcFinish (CppcOn, STAGE_INSTALLED);
  }

  return TRUE;
}

BOOLEAN
CppcStart (
  VOID
  )
{
  ARM_SMC_ARGS  Args;

  return (mState == CppcOn) && (CppcSmc (RK_SIP_CPPC_POLL, 1, &Args) == 0);
}
