/** @file
 *
 *  Copyright (c) 2024-2025, Mario Bălănică <mariobalanica02@gmail.com>
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Library/DxeServicesTableLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/LoadedImage.h>

#include "ExitBootServicesHook.h"
#include "PeIdentify.h"

STATIC CHAR8  *mOsTypeStrings[] = {
  [ExitBootServicesOsUnknown] = "Unknown",
  [ExitBootServicesOsWindows] = "Windows",
  [ExitBootServicesOsLinux]   = "Linux",
};
STATIC_ASSERT (ARRAY_SIZE (mOsTypeStrings) == ExitBootServicesOsMax);

STATIC
EXIT_BOOT_SERVICES_OS_TYPE
ToOsType (
  IN PE_ID_TYPE  Type
  )
{
  switch (Type) {
    case PeIdWindows:
      return ExitBootServicesOsWindows;
    case PeIdLinux:
      return ExitBootServicesOsLinux;
    default:
      return ExitBootServicesOsUnknown;
  }
}

/**
  The system memory around Address that may be read: the GCD system memory
  descriptors that contain it and those adjacent below it, up to
  PE_ID_MAX_SCAN down.  FALSE when Address is not in system memory.

  Holes such as the TF-A region at 0x40000000, which is not mapped, are not
  system memory, so a scan never reaches them.
**/
STATIC
BOOLEAN
GetScanRange (
  IN  EFI_PHYSICAL_ADDRESS  Address,
  OUT UINT64                *Lower,
  OUT UINT64                *Upper
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  Desc;
  UINT64                           Floor;

  if (EFI_ERROR (gDS->GetMemorySpaceDescriptor (Address, &Desc)) ||
      (Desc.GcdMemoryType != EfiGcdMemoryTypeSystemMemory))
  {
    return FALSE;
  }

  Floor  = (Address > PE_ID_MAX_SCAN) ? Address - PE_ID_MAX_SCAN : 0;
  *Upper = Desc.BaseAddress + Desc.Length;
  *Lower = Desc.BaseAddress;

  while ((*Lower > Floor) && (*Lower != 0)) {
    if (EFI_ERROR (gDS->GetMemorySpaceDescriptor (*Lower - 1, &Desc)) ||
        (Desc.GcdMemoryType != EfiGcdMemoryTypeSystemMemory))
    {
      break;
    }

    *Lower = Desc.BaseAddress;
  }

  if (*Lower < Floor) {
    *Lower = Floor;
  }

  return TRUE;
}

/**
  Find the OS loader that called ExitBootServices and say what it is.

  1. The image ImageHandle names, if the return address is inside it: a
     loader started with LoadImage (Windows boot manager and winload, GRUB,
     a plain vmlinuz from GRUB or the boot menu).  No scan.
  2. Otherwise the nearest PE header below the return address, inside the
     system memory around it and at most PE_ID_MAX_SCAN down.
  3. If that is not a known OS, the image ImageHandle names itself: under
     stubble or an older systemd-stub the kernel runs from a copy of its
     sections with no header, on the handle of the stub, which carries the
     kernel in a .linux section.

  Every read stays inside a loaded image or the system memory around the
  return address, so a failed identification is Unknown, never a fault.
  Nothing here allocates memory: the caller's MapKey has to stay valid.
**/
VOID
IdentifyOsLoader (
  IN  EFI_HANDLE                  ImageHandle,
  IN  EFI_PHYSICAL_ADDRESS        ReturnAddress,
  OUT EFI_PHYSICAL_ADDRESS        *OsLoaderAddress,
  OUT EXIT_BOOT_SERVICES_OS_TYPE  *OsType
  )
{
  EFI_STATUS                 Status;
  EFI_LOADED_IMAGE_PROTOCOL  *LoadedImage;
  UINT64                     ImageBase;
  UINT64                     ImageEnd;
  UINT64                     Lower;
  UINT64                     Upper;
  UINT64                     Base;
  PE_ID_TYPE                 Type;

  *OsLoaderAddress = 0;
  *OsType          = ExitBootServicesOsUnknown;

  ImageBase = 0;
  ImageEnd  = 0;
  if (ImageHandle != NULL) {
    Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedImage);
    if (!EFI_ERROR (Status) && (LoadedImage != NULL) && (LoadedImage->ImageBase != NULL) &&
        (LoadedImage->ImageSize != 0))
    {
      ImageBase = (UINT64)(UINTN)LoadedImage->ImageBase;
      ImageEnd  = ImageBase + LoadedImage->ImageSize;
      if (ImageEnd < ImageBase) {
        ImageBase = 0;
        ImageEnd  = 0;
      }
    }
  }

  Type = PeIdUnknown;
  if ((ImageBase != 0) && (ReturnAddress >= ImageBase) && (ReturnAddress < ImageEnd)) {
    Base = ImageBase;
    Type = PeIdIdentify (Base, ImageEnd);
  } else if (GetScanRange (ReturnAddress, &Lower, &Upper)) {
    Base = PeIdFindImageBase (ReturnAddress, Lower, Upper);
    if (Base != 0) {
      Type = PeIdIdentify (Base, Upper);
    }
  } else {
    Base = 0;
  }

  if ((Type == PeIdUnknown) && (ImageBase != 0) && (Base != ImageBase)) {
    Type = PeIdIdentify (ImageBase, ImageEnd);
    if (Type != PeIdUnknown) {
      DEBUG ((
        DEBUG_INFO,
        "ExitBootServices: caller at 0x%lx has no PE header below it (0x%lx); its image handle is %a\n",
        ReturnAddress,
        Base,
        (Type == PeIdLinux) ? "a Linux kernel or UKI/stubble" : "winload"
        ));
      Base = ImageBase;
    }
  }

  *OsLoaderAddress = Base;
  *OsType          = ToOsType (Type);
}

CHAR8 *
OsTypeToString (
  IN EXIT_BOOT_SERVICES_OS_TYPE  OsType
  )
{
  if ((OsType < ExitBootServicesOsUnknown) || (OsType >= ExitBootServicesOsMax)) {
    ASSERT (FALSE);
    return mOsTypeStrings[ExitBootServicesOsUnknown];
  }

  return mOsTypeStrings[OsType];
}
