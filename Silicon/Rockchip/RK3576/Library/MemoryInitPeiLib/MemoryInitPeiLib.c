/** @file
 *
 *  Copyright (c) 2021, Andrei Warkentin <andrey.warkentin@gmail.com>
 *  Copyright (c) 2011-2015, ARM Limited. All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <PiPei.h>

#include <Library/ArmMmuLib.h>
#include <Library/ArmPlatformLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/Rk3576Mem.h>
#include <Library/SerialPortLib.h>

//
// In-line UART checkpoint, mirroring the PeilessSec instrumentation.  See
// Rk3588Mem.c for why this is off by default.
//
#define RK_MEM_CHECKPOINTS  0

#if RK_MEM_CHECKPOINTS
#define CHKPT(c)  do { UINT8 _ck[3] = { '[', (c), ']' }; SerialPortWrite (_ck, 3); } while (0)
#else
#define CHKPT(c)  do { } while (0)
#endif

VOID
BuildMemoryTypeInformationHob (
  VOID
  );

STATIC
VOID
InitMmu (
  IN ARM_MEMORY_REGION_DESCRIPTOR  *MemoryTable
  )
{
  RETURN_STATUS  Status;

  // Note: Because we called PeiServicesInstallPeiMemory() before to call InitMmu() the MMU Page Table
  //      resides in DRAM (even at the top of DRAM as it is the first permanent memory allocation)
  Status = ArmConfigureMmu (MemoryTable, NULL, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Error: Failed to enable MMU\n"));
  }
}

STATIC
VOID
AddBasicMemoryRegion (
  IN ARM_MEMORY_REGION_DESCRIPTOR  *Desc
  )
{
  BuildResourceDescriptorHob (
    EFI_RESOURCE_SYSTEM_MEMORY,
    EFI_RESOURCE_ATTRIBUTE_PRESENT |
    EFI_RESOURCE_ATTRIBUTE_INITIALIZED |
    EFI_RESOURCE_ATTRIBUTE_WRITE_COMBINEABLE |
    EFI_RESOURCE_ATTRIBUTE_WRITE_THROUGH_CACHEABLE |
    EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE |
    EFI_RESOURCE_ATTRIBUTE_TESTED,
    Desc->PhysicalBase,
    Desc->Length
    );
}

STATIC
VOID
AddRuntimeServicesRegion (
  IN ARM_MEMORY_REGION_DESCRIPTOR  *Desc
  )
{
  AddBasicMemoryRegion (Desc);

  BuildMemoryAllocationHob (
    Desc->PhysicalBase,
    Desc->Length,
    EfiRuntimeServicesData
    );
}

STATIC
VOID
AddUnmappedMemoryRegion (
  IN ARM_MEMORY_REGION_DESCRIPTOR  *Desc
  )
{
  // Do nothing
}

STATIC
VOID
AddReservedMemoryRegion (
  IN ARM_MEMORY_REGION_DESCRIPTOR  *Desc
  )
{
  AddBasicMemoryRegion (Desc);

  BuildMemoryAllocationHob (
    Desc->PhysicalBase,
    Desc->Length,
    EfiReservedMemoryType
    );
}

STATIC
VOID
AddBootServicesRegion (
  IN ARM_MEMORY_REGION_DESCRIPTOR  *Desc
  )
{
  AddBasicMemoryRegion (Desc);

  BuildMemoryAllocationHob (
    Desc->PhysicalBase,
    Desc->Length,
    EfiBootServicesData
    );
}

void  (*AddRegion[]) (
  IN ARM_MEMORY_REGION_DESCRIPTOR  *Desc
  ) = {
  AddUnmappedMemoryRegion,
  AddBasicMemoryRegion,
  AddRuntimeServicesRegion,
  AddReservedMemoryRegion,
  AddBootServicesRegion,
};

/*++

Routine Description:



Arguments:

  FileHandle  - Handle of the file being invoked.
  PeiServices - Describes the list of possible PEI Services.

Returns:

  Status -  EFI_SUCCESS if the boot mode could be set

--*/
EFI_STATUS
EFIAPI
MemoryPeim (
  IN EFI_PHYSICAL_ADDRESS  UefiMemoryBase,
  IN UINT64                UefiMemorySize
  )
{
  ARM_MEMORY_REGION_DESCRIPTOR  *MemoryTable;
  RK3576_MEMORY_REGION_INFO     *MemoryInfo;
  UINTN                         Index;

  DEBUG ((DEBUG_INFO, "%s\n", __FUNCTION__));
  CHKPT ('c');

  // Get Virtual Memory Map from the Platform Library
  ArmPlatformGetVirtualMemoryMap (&MemoryTable);
  CHKPT ('d');

  // Get additional info not provided by MemoryTable
  Rk3576PlatformGetVirtualMemoryInfo (&MemoryInfo);
  CHKPT ('e');

  // Register each memory region
  for (Index = 0; MemoryTable[Index].Length != 0; Index++) {
    ASSERT (MemoryInfo[Index].Type < ARRAY_SIZE (AddRegion));
    AddRegion[MemoryInfo[Index].Type](&MemoryTable[Index]);
  }
  CHKPT ('f');

  // Build Memory Allocation Hob
  InitMmu (MemoryTable);
  CHKPT ('g');

  if (FeaturePcdGet (PcdPrePiProduceMemoryTypeInformationHob)) {
    // Optional feature that helps prevent EFI memory map fragmentation.
    BuildMemoryTypeInformationHob ();
  }

  return EFI_SUCCESS;
}
