/** @file
 *
 *  Flattened Device Tree platform driver
 *
 *  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/RockchipDsiPanel.h>
#include <Protocol/SimpleFileSystem.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DxeServicesLib.h>
#include <Library/FdtLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/RockchipPlatformLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Guid/Fdt.h>
#include <Guid/FileInfo.h>

#include <VarStoreData.h>

#define MAX_PATH_LENGTH  512

STATIC  VOID  *mPlatformFdt;
STATIC  VOID  *mLoadedImageEventRegistration;
STATIC  BOOLEAN  mReadyToBootSeen;

STATIC
INTN
EFIAPI
StriCmp (
  IN CONST  CHAR16  *String1,
  IN CONST  CHAR16  *String2
  )
{
  while ((*String1 != L'\0') &&
         (CharToUpper (*String1) == CharToUpper (*String2)))
  {
    String1++;
    String2++;
  }

  return CharToUpper (*String1) - CharToUpper (*String2);
}

STATIC
BOOLEAN
EFIAPI
StrEndsWith (
  IN CONST  CHAR16  *String,
  IN CONST  CHAR16  *Extension
  )
{
  UINTN  StringLength    = StrLen (String);
  UINTN  ExtensionLength = StrLen (Extension);

  if (StringLength < ExtensionLength) {
    return FALSE;
  }

  return StriCmp (String + StringLength - ExtensionLength, Extension) == 0;
}

STATIC
EFI_STATUS
EFIAPI
FdtOpenIntoAlloc (
  IN OUT  VOID   **Fdt,
  IN OUT  VOID   **DestinationFdt  OPTIONAL,
  IN      UINTN  Size
  )
{
  VOID  *NewFdt;
  INTN  Ret;

  NewFdt = AllocatePool (Size);
  if (NewFdt == NULL) {
    DEBUG ((
      DEBUG_ERROR,
      "FdtPlatform: Not enough resources to reallocate FDT (%d bytes).\n",
      Size
      ));
    return EFI_OUT_OF_RESOURCES;
  }

  Ret = FdtOpenInto (*Fdt, NewFdt, Size);
  if (Ret) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: Failed to copy FDT. Ret=%a\n", FdtStrerror (Ret)));
    FreePool (NewFdt);
    return EFI_LOAD_ERROR;
  }

  if (DestinationFdt != NULL) {
    *DestinationFdt = NewFdt;
  } else {
    FreePool (*Fdt);
    *Fdt = NewFdt;
  }

  return EFI_SUCCESS;
}

#include "FdtPlatformFixups.h"

//
// EFI_DT_FIXUP_PROTOCOL (EBBR; U-Boot lib/efi_loader/efi_dt_fixup.c).
//
#define EFI_DT_FIXUP_PROTOCOL_GUID \
  { 0xe617d64c, 0xfe08, 0x46da, { 0xf4, 0xdc, 0xbb, 0xd5, 0x87, 0x0c, 0x73, 0x00 } }
#define EFI_DT_FIXUP_PROTOCOL_REVISION  0x00010000

typedef struct _EFI_DT_FIXUP_PROTOCOL EFI_DT_FIXUP_PROTOCOL;

typedef
EFI_STATUS
(EFIAPI *EFI_DT_FIXUP)(
  IN     EFI_DT_FIXUP_PROTOCOL  *This,
  IN     VOID                   *Fdt,
  IN OUT UINTN                  *BufferSize,
  IN     UINT32                 Flags
  );

struct _EFI_DT_FIXUP_PROTOCOL {
  UINT64          Revision;
  EFI_DT_FIXUP    Fixup;
};

STATIC EFI_GUID  mEfiDtFixupProtocolGuid = EFI_DT_FIXUP_PROTOCOL_GUID;

//
// The DSI panel's state, read once at ReadyToBoot: Detect talks to the
// panel, and an OS loader calling the fix-up protocol should not.
//
STATIC BOOLEAN  mDsiPanelKnown;
STATIC BOOLEAN  mDsiPanelPresent;
STATIC BOOLEAN  mDsiPanelAttached;
STATIC UINT32   mDsiPanelBacklightPercent;

STATIC
VOID
FdtPlatformReadDsiPanel (
  VOID
  )
{
  ROCKCHIP_DSI_PANEL_PROTOCOL  *Panel;

  if (mDsiPanelKnown) {
    return;
  }

  mDsiPanelKnown = TRUE;
  if (EFI_ERROR (gBS->LocateProtocol (&gRockchipDsiPanelProtocolGuid, NULL, (VOID **)&Panel))) {
    return;
  }

  mDsiPanelPresent          = TRUE;
  mDsiPanelAttached         = (Panel->Detect == NULL) || !EFI_ERROR (Panel->Detect (Panel));
  mDsiPanelBacklightPercent = Panel->BacklightPercent;
}

/**
  The settings and, once the consoles are connected (WithConsoles), the
  screen's mode and the DSI panel's state.

  A rotated GOP reports the two dimensions swapped and offers only Blt,
  while the framebuffer stays in the panel's native scan, which is what an
  OS gets; describe that.
**/
STATIC
VOID
FdtPlatformGetFixupConfig (
  OUT FDT_PLATFORM_FIXUP_CONFIG  *Config,
  IN  BOOLEAN                    WithConsoles
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL          *Gop;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;

  ZeroMem (Config, sizeof (*Config));
  Config->ForceGop          = PcdGet8 (PcdFdtForceGop) != 0;
  Config->UsbAVbusAlwaysOn  = FixedPcdGetBool (PcdFdtUsbAVbusAlwaysOn);
  Config->DefaultBrightness = PcdGet8 (PcdDisplayBrightness);

  if (!WithConsoles) {
    return;
  }

  FdtPlatformReadDsiPanel ();
  Config->HaveDsiPanel        = mDsiPanelPresent;
  Config->DsiAttached         = mDsiPanelAttached;
  Config->DsiBacklightPercent = mDsiPanelBacklightPercent;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)) ||
      (Gop->Mode == NULL) || (Gop->Mode->Info == NULL) || (Gop->Mode->FrameBufferBase == 0))
  {
    return;
  }

  Info = Gop->Mode->Info;
  switch (Info->PixelFormat) {
    case PixelBlueGreenRedReserved8BitPerColor:
      Config->FramebufferWidth  = Info->HorizontalResolution;
      Config->FramebufferHeight = Info->VerticalResolution;
      Config->FramebufferStride = Info->PixelsPerScanLine * 4;
      break;
    case PixelBltOnly:
      // Rotated menus: the framebuffer is the native scan, the other way up.
      Config->FramebufferWidth  = Info->VerticalResolution;
      Config->FramebufferHeight = Info->HorizontalResolution;
      Config->FramebufferStride = Config->FramebufferWidth * 4;
      break;
    default:
      return;
  }

  Config->HaveFramebuffer = TRUE;
  Config->FramebufferBase = Gop->Mode->FrameBufferBase;
}

STATIC
EFI_STATUS
EFIAPI
ApplyPlatformFdtFixups (
  IN OUT VOID  **Fdt
  )
{
  EFI_STATUS                 Status;
  FDT_PLATFORM_FIXUP_CONFIG  Config;

  // Expand the FDT enough for the ForceGop clock keep-alive nodes + bootargs.
  Status = FdtOpenIntoAlloc (Fdt, NULL, FdtTotalSize (*Fdt) + SIZE_8KB);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // At driver entry there is no screen yet: the simple-framebuffer node is
  // added at ReadyToBoot.  For an override loaded from the boot partition
  // there is.
  //
  FdtPlatformGetFixupConfig (&Config, mReadyToBootSeen);
  FdtPlatformApplyStaticFixups (*Fdt, &Config);

  return EFI_SUCCESS;
}

STATIC
VOID
FdtPlatformReserveRegion (
  IN VOID     *Context,
  IN UINT64   Base,
  IN UINT64   Size,
  IN BOOLEAN  NoMap
  )
{
  EFI_STATUS            Status;
  EFI_PHYSICAL_ADDRESS  Start;
  UINT64                End;

  Start = Base & ~(UINT64)EFI_PAGE_MASK;
  End   = Base + Size;
  if (End < Base) {
    return;
  }

  End = ALIGN_VALUE (End, EFI_PAGE_SIZE);

  //
  // Fails when any of it is not free memory: already reserved by the
  // firmware (TF-A, OP-TEE), in use, or not DRAM at all.  Either way
  // nothing a loader could put there.
  //
  Status = gBS->AllocatePages (
                  AllocateAddress,
                  NoMap ? EfiReservedMemoryType : EfiBootServicesData,
                  EFI_SIZE_TO_PAGES (End - Start),
                  &Start
                  );
  DEBUG ((
    DEBUG_INFO,
    "FdtPlatform: DT fix-up: reserve 0x%lx-0x%lx%a: %r\n",
    Base,
    Base + Size - 1,
    NoMap ? " no-map" : "",
    Status
    ));
}

/**
  EFI_DT_FIXUP_PROTOCOL.Fixup.

  Stubble (Ubuntu 25.10+) and systemd-stub replace the firmware's tree with
  the distribution's DTB for the board and call this with
  APPLY_FIXUPS | RESERVE_MEMORY before they install it.  Without it Linux
  got a mainline tree with the VOP enabled under the firmware's picture,
  no simple-framebuffer node, and none of the clock and power-domain holds
  force GOP depends on.

  @retval EFI_SUCCESS            Done.
  @retval EFI_BUFFER_TOO_SMALL   *BufferSize is now the size needed; Fdt
                                 is unchanged.
  @retval EFI_INVALID_PARAMETER  Bad arguments or not a usable tree.
  @retval EFI_OUT_OF_RESOURCES   No scratch memory.
**/
STATIC
EFI_STATUS
EFIAPI
FdtPlatformDtFixup (
  IN     EFI_DT_FIXUP_PROTOCOL  *This,
  IN     VOID                   *Fdt,
  IN OUT UINTN                  *BufferSize,
  IN     UINT32                 Flags
  )
{
  EFI_STATUS                 Status;
  FDT_PLATFORM_FIXUP_CONFIG  Config;
  VOID                       *Work;
  UINTN                      WorkSize;
  UINTN                      Needed;
  INT32                      Ret;

  if ((This == NULL) || (Fdt == NULL) || (BufferSize == NULL) ||
      (Flags == 0) || ((Flags & ~FDT_FIXUP_ALL) != 0))
  {
    return EFI_INVALID_PARAMETER;
  }

  Ret = FdtCheckHeader (Fdt);
  if ((Ret != 0) || (FdtTotalSize (Fdt) > *BufferSize)) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: DT fix-up: not a usable tree (%a)\n", (Ret != 0) ? FdtStrerror (Ret) : "larger than its buffer"));
    return EFI_INVALID_PARAMETER;
  }

  if ((Flags & FDT_FIXUP_APPLY_FIXUPS) != 0) {
    WorkSize = FdtTotalSize (Fdt) + FDT_FIXUP_HEADROOM;
    Work     = AllocatePool (WorkSize);
    if (Work == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    FdtPlatformGetFixupConfig (&Config, TRUE);
    Ret = FdtPlatformFixupInto (Fdt, *BufferSize, &Config, Work, WorkSize, &Needed);
    FreePool (Work);

    if (Ret == -FDT_ERR_NOSPACE) {
      DEBUG ((DEBUG_INFO, "FdtPlatform: DT fix-up: needs %lu bytes, has %lu\n", (UINT64)Needed, (UINT64)*BufferSize));
      *BufferSize = Needed;
      return EFI_BUFFER_TOO_SMALL;
    }

    if (Ret != 0) {
      DEBUG ((DEBUG_ERROR, "FdtPlatform: DT fix-up: %a\n", FdtStrerror (Ret)));
      return EFI_INVALID_PARAMETER;
    }

    DEBUG ((DEBUG_INFO, "FdtPlatform: DT fix-up: applied to a loader's tree (force GOP %u)\n", Config.ForceGop));
  }

  if ((Flags & FDT_FIXUP_RESERVE_MEMORY) != 0) {
    FdtPlatformForEachReservedRegion (Fdt, FdtPlatformReserveRegion, NULL);
  }

  if ((Flags & FDT_FIXUP_INSTALL_TABLE) != 0) {
    Status = gBS->InstallConfigurationTable (&gFdtTableGuid, Fdt);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  return EFI_SUCCESS;
}

STATIC EFI_DT_FIXUP_PROTOCOL  mDtFixupProtocol = {
  EFI_DT_FIXUP_PROTOCOL_REVISION,
  FdtPlatformDtFixup
};

STATIC
EFI_STATUS
EFIAPI
ReadFdtFromFilePath (
  IN      EFI_FILE_PROTOCOL  *Root,
  IN      CHAR16             *Path,
  IN OUT  UINTN              *FileSize  OPTIONAL,
  IN OUT  VOID               **Fdt
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *File;
  UINTN              FileBufferSize;
  UINTN              FileInfoSize;
  EFI_FILE_INFO      *FileInfo = NULL;
  INT32              Ret;

  Status = Root->Open (Root, &File, Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      Status == EFI_NOT_FOUND ? DEBUG_VERBOSE : DEBUG_ERROR,
      "FdtPlatform: Couldn't open '%s'. Status=%r\n",
      Path,
      Status
      ));
    return Status;
  }

  if (FileSize == NULL) {
    FileInfoSize = 0;
    Status       = File->GetInfo (File, &gEfiFileInfoGuid, &FileInfoSize, NULL);
    if (EFI_ERROR (Status) && (FileInfoSize == 0)) {
      DEBUG ((
        DEBUG_ERROR,
        "FdtPlatform: Failed to get '%s' file info size. Status=%r\n",
        Path,
        Status
        ));
      goto Exit;
    }

    FileInfo = AllocatePool (FileInfoSize);
    if (FileInfo == NULL) {
      DEBUG ((
        DEBUG_ERROR,
        "FdtPlatform: Not enough resources for '%s' file info (%d bytes).\n",
        Path,
        FileInfoSize
        ));
      Status = EFI_OUT_OF_RESOURCES;
      goto Exit;
    }

    Status = File->GetInfo (File, &gEfiFileInfoGuid, &FileInfoSize, FileInfo);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "FdtPlatform: Failed to get '%s' file info. Status=%r\n",
        Path,
        Status
        ));
      goto Exit;
    }

    FileBufferSize = FileInfo->FileSize;
  } else {
    FileBufferSize = *FileSize;
  }

  *Fdt = AllocatePool (FileBufferSize);
  if (*Fdt == NULL) {
    DEBUG ((
      DEBUG_ERROR,
      "FdtPlatform: Not enough resources for '%s' file buffer (%d bytes).\n",
      Path,
      FileBufferSize
      ));
    Status = EFI_OUT_OF_RESOURCES;
    goto Exit;
  }

  Status = File->Read (File, &FileBufferSize, *Fdt);
  if (EFI_ERROR (Status)) {
    if (FileSize != NULL) {
      *FileSize = FileBufferSize;
    }

    DEBUG ((
      DEBUG_ERROR,
      "FdtPlatform: Failed to read '%s' (%d bytes). Status=%r\n",
      Path,
      FileBufferSize,
      Status
      ));
    goto Exit;
  }

  Ret = FdtCheckHeader (*Fdt);
  if (Ret) {
    DEBUG ((
      DEBUG_ERROR,
      "FdtPlatform: '%s' has an invalid header! Ret=%a\n",
      Path,
      FdtStrerror (Ret)
      ));
    Status = EFI_LOAD_ERROR;
    goto Exit;
  }

Exit:
  Root->Close (File);
  if (FileInfo != NULL) {
    FreePool (FileInfo);
  }

  if (EFI_ERROR (Status) && (*Fdt != NULL)) {
    FreePool (*Fdt);
    *Fdt = NULL;
  }

  return Status;
}

//
// Assume the FDT ends with a strings block.
// See https://devicetree-specification.readthedocs.io/en/stable/flattened-format.html
//
#define FdtUsedSize(Fdt)  (FdtOffsetDtStrings (Fdt) + FdtSizeDtStrings (Fdt))

STATIC
EFI_STATUS
EFIAPI
InstallOverlaysFromDirectoryPath (
  IN      EFI_FILE_PROTOCOL  *Root,
  IN      CHAR16             *Path,
  IN OUT  VOID               **Fdt,
  IN OUT  UINTN              *OverlaysCount
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *Dir;
  UINTN              DirEntryInfoSize;
  UINTN              CurrentInfoSize;
  EFI_FILE_INFO      *DirEntryInfo;
  VOID               *FdtOverlay;
  INT32              Ret;

  Status = Root->Open (Root, &Dir, Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      Status == EFI_NOT_FOUND ? DEBUG_VERBOSE : DEBUG_ERROR,
      "FdtPlatform: Couldn't open directory '%s'. Status=%r\n",
      Path,
      Status
      ));
    return Status;
  }

  DirEntryInfoSize = sizeof (EFI_FILE_INFO) + MAX_PATH_LENGTH;
  DirEntryInfo     = AllocatePool (DirEntryInfoSize);
  if (DirEntryInfo == NULL) {
    DEBUG ((
      DEBUG_ERROR,
      "FdtPlatform: Not enough resources for '%s' directory entry info.\n",
      Path
      ));
    Root->Close (Dir);
    return EFI_OUT_OF_RESOURCES;
  }

  DEBUG ((DEBUG_INFO, "FdtPlatform: Processing overlays in sub-directory '%s'\n", Path));

  while (TRUE) {
    CurrentInfoSize = DirEntryInfoSize;
    Status          = Dir->Read (Dir, &CurrentInfoSize, (VOID *)DirEntryInfo);
    if (EFI_ERROR (Status) || (CurrentInfoSize == 0)) {
      // Reached end of directory?
      ASSERT (CurrentInfoSize <= DirEntryInfoSize);
      ASSERT_EFI_ERROR (Status);
      break;
    }

    if (DirEntryInfo->Attribute & EFI_FILE_DIRECTORY) {
      continue;
    }

    if (!StrEndsWith (DirEntryInfo->FileName, L".dtbo")) {
      continue;
    }

    DEBUG ((
      DEBUG_INFO,
      "FdtPlatform: Installing overlay '%s'\n",
      DirEntryInfo->FileName
      ));

    Status = ReadFdtFromFilePath (
               Dir,
               DirEntryInfo->FileName,
               &DirEntryInfo->FileSize,
               &FdtOverlay
               );
    if (EFI_ERROR (Status)) {
      if (Status == EFI_OUT_OF_RESOURCES) {
        break;
      }

      continue;
    }

    if (FdtUsedSize (*Fdt) + DirEntryInfo->FileSize >= FdtTotalSize (*Fdt)) {
      //
      // Expand the buffer by at least 8 KB, so we don't end up
      // reallocating for every small overlay.
      //
      Status = FdtOpenIntoAlloc (
                 Fdt,
                 NULL,
                 FdtTotalSize (*Fdt) + MAX (DirEntryInfo->FileSize, SIZE_8KB)
                 );
      if (EFI_ERROR (Status)) {
        FreePool (FdtOverlay);
        break;
      }
    }

    Ret = FdtOverlayApply (*Fdt, FdtOverlay);
    FreePool (FdtOverlay);
    if (Ret) {
      DEBUG ((
        DEBUG_ERROR,
        "FdtPlatform: Failed to apply overlay '%s' (%d bytes). Ret=%a\n",
        DirEntryInfo->FileName,
        DirEntryInfo->FileSize,
        FdtStrerror (Ret)
        ));

      if (Ret == -FDT_ERR_NOSPACE) {
        DEBUG ((
          DEBUG_ERROR,
          "FdtPlatform:   FDT bytes used: %d, total: %d\n",
          FdtUsedSize (*Fdt),
          FdtTotalSize (*Fdt)
          ));
      }

      //
      // The FDT is damaged at this point, we can't continue.
      //
      Status = EFI_LOAD_ERROR;
      break;
    }

    *OverlaysCount += 1;
  }

  FreePool (DirEntryInfo);
  Root->Close (Dir);

  return Status;
}

STATIC CHAR16  *mDtbOverrideBasePaths[] = {
  NULL,
  L"\\dtb",
  L"\\dtb\\base",
  L"\\dtb\\rockchip",
};

STATIC CHAR16  *mDtbOverrideOverlayPaths[] = {
  NULL,
  L"\\dtb\\overlays",
  L"\\dtb\\overlays\\!",
};

STATIC
EFI_STATUS
FdtPlatformBuildOverridePaths (
  VOID
  )
{
  UINTN        Index;
  CONST CHAR8  *FdtName;
  UINTN        FdtNameLen;
  CHAR16       *OriginalPath;
  CHAR16       *Path;
  UINTN        PathSize;
  UINTN        BasePathLen;

  FdtName    = (CONST CHAR8 *)PcdGetPtr (PcdDeviceTreeName);
  FdtNameLen = AsciiStrLen (FdtName);

  //
  // Build base FDT override file paths.
  // If a directory is provided, the platform FDT file name
  // will be appended to it.
  //
  mDtbOverrideBasePaths[0] = (CHAR16 *)PcdGetPtr (PcdFdtOverrideBasePath);

  for (Index = 0; Index < ARRAY_SIZE (mDtbOverrideBasePaths); Index++) {
    OriginalPath = mDtbOverrideBasePaths[Index];
    if (OriginalPath == NULL) {
      continue;
    } else if (OriginalPath[0] == CHAR_NULL) {
      mDtbOverrideBasePaths[Index] = NULL;
      continue;
    }

    if (!StrEndsWith (OriginalPath, L".dtb")) {
      BasePathLen = StrLen (OriginalPath);
      PathSize    = sizeof (CHAR16) *
                    (BasePathLen +
                     StrLen (L"\\") +
                     FdtNameLen +
                     StrLen (L".dtb") + 1);

      Path = AllocatePool (PathSize);
      if (Path == NULL) {
        ASSERT (FALSE);
        return EFI_OUT_OF_RESOURCES;
      }

      UnicodeSPrint (Path, PathSize, L"%s\\%a.dtb", OriginalPath, FdtName);

      mDtbOverrideBasePaths[Index] = Path;
    }
  }

  //
  // Build FDT overlay directory paths.
  // If ending in "!", the platform FDT base name will be appended.
  //
  mDtbOverrideOverlayPaths[0] = (CHAR16 *)PcdGetPtr (PcdFdtOverrideOverlayPath);

  for (Index = 0; Index < ARRAY_SIZE (mDtbOverrideOverlayPaths); Index++) {
    OriginalPath = mDtbOverrideOverlayPaths[Index];
    if (OriginalPath == NULL) {
      continue;
    } else if (OriginalPath[0] == CHAR_NULL) {
      mDtbOverrideOverlayPaths[Index] = NULL;
      continue;
    }

    if (StrEndsWith (OriginalPath, L"!")) {
      BasePathLen = StrLen (OriginalPath) - StrLen (L"!");
      PathSize    = sizeof (CHAR16) *
                    (BasePathLen +
                     FdtNameLen + 1);

      Path = AllocatePool (PathSize);
      if (Path == NULL) {
        ASSERT (FALSE);
        return EFI_OUT_OF_RESOURCES;
      }

      UnicodeSPrint (Path, PathSize, L"%.*s%a", BasePathLen, OriginalPath, FdtName);

      mDtbOverrideOverlayPaths[Index] = Path;
    }
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FdtPlatformProcessFileSystem (
  IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *FileSystem
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *Root;
  UINTN              Index;
  CHAR16             *Path;
  VOID               *Fdt          = NULL;
  VOID               *NewFdt       = NULL;
  VOID               *FdtToInstall = NULL;
  UINTN              OverlaysCount = 0;
  INT32              Ret;

  Status = FileSystem->OpenVolume (FileSystem, &Root);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: Failed to open volume. Status=%r\n", Status));
    return Status;
  }

  //
  // Look for a base FDT override.
  //
  for (Index = 0; Index < ARRAY_SIZE (mDtbOverrideBasePaths); Index++) {
    Path = mDtbOverrideBasePaths[Index];
    if (Path == NULL) {
      continue;
    }

    Status = ReadFdtFromFilePath (Root, Path, NULL, &Fdt);
    if (!EFI_ERROR (Status)) {
      DEBUG ((DEBUG_INFO, "FdtPlatform: Loaded FDT override '%s'.\n", Path));
      break;
    }
  }

  if (Fdt == NULL) {
    if (mPlatformFdt == NULL) {
      return Status;
    }

    // Not found: use the platform FDT instead.
    Fdt = mPlatformFdt;
  }

  //
  // Clone the FDT so that we can restore the original one
  // in case it gets damaged.
  //
  Status = FdtOpenIntoAlloc (&Fdt, &NewFdt, FdtTotalSize (Fdt));
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // Apply platform fix-ups to the base FDT override.
  //
  if (PcdGet8 (PcdFdtOverrideFixup) && (Fdt != mPlatformFdt)) {
    ApplyPlatformFdtFixups (&NewFdt);
  }

  //
  // Process the overlays.
  //
  for (Index = 0; Index < ARRAY_SIZE (mDtbOverrideOverlayPaths); Index++) {
    Path = mDtbOverrideOverlayPaths[Index];
    if (Path == NULL) {
      continue;
    }

    Status = InstallOverlaysFromDirectoryPath (Root, Path, &NewFdt, &OverlaysCount);
    if ((Status == EFI_LOAD_ERROR) || (Status == EFI_OUT_OF_RESOURCES)) {
      break;
    } else {
      // Ignore non-fatal errors.
      Status = EFI_SUCCESS;
    }
  }

  //
  // Use the new FDT if it overrides the platform default and/or has
  // overlays installed.
  //
  if (!EFI_ERROR (Status)) {
    Ret = FdtCheckHeader (NewFdt);
    if (Ret == 0) {
      if ((Fdt != mPlatformFdt) || (OverlaysCount > 0)) {
        FdtToInstall = NewFdt;
        DEBUG ((DEBUG_INFO, "FdtPlatform: Using FDT with %d overlays merged.\n", OverlaysCount));
      }
    } else {
      DEBUG ((
        DEBUG_ERROR,
        "FdtPlatform: New FDT has an invalid header! Ret=%a\n",
        FdtStrerror (Ret)
        ));
    }
  }

  if (FdtToInstall != NewFdt) {
    FreePool (NewFdt);
  }

  //
  // In case the new FDT was unsuitable, fall back to the original if that
  // still overrides the platform default.
  //
  if (Fdt != mPlatformFdt) {
    if (FdtToInstall == NULL) {
      FdtToInstall = Fdt;
      DEBUG ((DEBUG_INFO, "FdtPlatform: Using original FDT without overlays.\n"));
    } else {
      FreePool (Fdt);
    }
  }

  if (FdtToInstall != NULL) {
    Status = gBS->InstallConfigurationTable (&gFdtTableGuid, FdtToInstall);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "FdtPlatform: Failed to install the new FDT as config table. Status=%r\n",
        Status
        ));

      if (FdtToInstall != mPlatformFdt) {
        FreePool (FdtToInstall);
      }
    }
  } else if (!EFI_ERROR (Status)) {
    Status = EFI_NOT_FOUND;
  }

  return Status;
}

STATIC
UINTN
GetParentDevicePathSize (
  IN CONST EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  CONST EFI_DEVICE_PATH_PROTOCOL  *Node;

  if ((DevicePath == NULL) || IsDevicePathEnd (DevicePath)) {
    return 0;
  }

  Node = DevicePath;

  while (!IsDevicePathEnd (NextDevicePathNode (Node))) {
    Node = NextDevicePathNode (Node);
  }

  return (UINTN)((UINT8 *)Node - (UINT8 *)DevicePath);
}

STATIC
EFI_STATUS
FdtPlatformProcessLoadedImage (
  IN EFI_LOADED_IMAGE_PROTOCOL  *LoadedImage
  )
{
  EFI_STATUS                       Status;
  EFI_DEVICE_PATH_PROTOCOL         *ImageDevicePath;
  UINTN                            DevicePathSize;
  EFI_DEVICE_PATH_PROTOCOL         *DevicePath;
  CHAR16                           *DevicePathText;
  EFI_HANDLE                       *Handles;
  UINTN                            HandleCount;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *FileSystem;

  if ((LoadedImage == NULL) || (LoadedImage->DeviceHandle == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  ImageDevicePath = DevicePathFromHandle (LoadedImage->DeviceHandle);
  if (ImageDevicePath == NULL) {
    return EFI_NOT_FOUND;
  }

  DevicePathSize = GetParentDevicePathSize (ImageDevicePath);
  if (DevicePathSize == 0) {
    DevicePathSize = GetDevicePathSize (ImageDevicePath);
  }

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiSimpleFileSystemProtocolGuid,
                  NULL,
                  &HandleCount,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EFI_NOT_FOUND;

  for (Index = 0; Index < HandleCount; Index++) {
    DevicePath = DevicePathFromHandle (Handles[Index]);
    if (DevicePath == NULL) {
      continue;
    }

    if (CompareMem (DevicePath, ImageDevicePath, DevicePathSize) != 0) {
      continue;
    }

    Status = gBS->HandleProtocol (
                    Handles[Index],
                    &gEfiSimpleFileSystemProtocolGuid,
                    (VOID **)&FileSystem
                    );
    if (EFI_ERROR (Status)) {
      ASSERT_EFI_ERROR (Status);
      continue;
    }

    DevicePathText = ConvertDevicePathToText (DevicePath, FALSE, FALSE);
    DEBUG ((DEBUG_INFO, "FdtPlatform: Processing '%s'\n", DevicePathText));
    if (DevicePathText != NULL) {
      FreePool (DevicePathText);
    }

    Status = FdtPlatformProcessFileSystem (FileSystem);
    if (EFI_ERROR (Status)) {
      if (Status != EFI_NOT_FOUND) {
        DEBUG ((DEBUG_ERROR, "FdtPlatform: Failed to process the file system. Status=%r\n", Status));
      }

      continue;
    }

    break;
  }

  FreePool (Handles);

  return Status;
}

STATIC
VOID
EFIAPI
NotifyLoadedImage (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS                 Status;
  EFI_HANDLE                 *Handles;
  UINTN                      HandleCount;
  EFI_LOADED_IMAGE_PROTOCOL  *LoadedImage;

  while (TRUE) {
    Status = gBS->LocateHandleBuffer (
                    ByRegisterNotify,
                    NULL,
                    mLoadedImageEventRegistration,
                    &HandleCount,
                    &Handles
                    );
    if (EFI_ERROR (Status)) {
      if (Status != EFI_NOT_FOUND) {
        DEBUG ((
          DEBUG_ERROR,
          "FdtPlatform: Failed to locate gEfiLoadedImageProtocolGuid. Status=%r\n",
          Status
          ));
      }

      break;
    }

    ASSERT (HandleCount == 1);

    Status = gBS->HandleProtocol (
                    Handles[0],
                    &gEfiLoadedImageProtocolGuid,
                    (VOID **)&LoadedImage
                    );
    FreePool (Handles);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "FdtPlatform: Failed to get gEfiLoadedImageProtocolGuid. Status=%r\n",
        Status
        ));
      break;
    }

    Status = FdtPlatformProcessLoadedImage (LoadedImage);
    if (EFI_ERROR (Status)) {
      continue;
    }
  }
}

STATIC
VOID
EFIAPI
NotifyReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS                 Status;
  VOID                       *Dtb;
  FDT_PLATFORM_FIXUP_CONFIG  Config;

  gBS->CloseEvent (Event);
  mReadyToBootSeen = TRUE;

  //
  // The screen has a mode by now, which it did not have when the tree was
  // installed.
  //
  if (!EFI_ERROR (EfiGetSystemConfigurationTable (&gFdtTableGuid, &Dtb)) && (Dtb != NULL)) {
    FdtPlatformGetFixupConfig (&Config, TRUE);
    FdtFixupSimpleFramebuffer (Dtb, &Config);

    //
    // Only the firmware's own tree: overrides are installed after this, from
    // NotifyLoadedImage, and are left as the user wrote them.
    //
    if (Dtb == mPlatformFdt) {
      FdtFixupDsiPanel (Dtb, &Config);
    }
  }

  if (!PcdGet8 (PcdFdtSupportOverrides)) {
    return;
  }

  Status = FdtPlatformBuildOverridePaths ();
  if (EFI_ERROR (Status)) {
    ASSERT_EFI_ERROR (Status);
    return;
  }

  EfiCreateProtocolNotifyEvent (
    &gEfiLoadedImageProtocolGuid,
    TPL_CALLBACK,
    NotifyLoadedImage,
    NULL,
    &mLoadedImageEventRegistration
    );
}

STATIC
VOID
EFIAPI
NotifyExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS  Status;
  VOID        *Dtb;

  Status = EfiGetSystemConfigurationTable (&gFdtTableGuid, &Dtb);
  if (EFI_ERROR (Status) || (Dtb == NULL)) {
    DEBUG ((DEBUG_WARN, "FdtPlatform: No FDT installed!\n"));
  } else if (FdtTotalSize (Dtb) <= SIZE_4KB) {
    // Some loaders may install a dummy table, warn in this case too.
    DEBUG ((DEBUG_WARN, "FdtPlatform: No usable FDT installed!\n"));
  }
}

STATIC
EFI_STATUS
EFIAPI
LoadPlatformFdt (
  OUT   VOID    **PlatformFdt,
  IN    UINT32  CompatMode
  )
{
  EFI_STATUS      Status;
  CONST EFI_GUID  *DtbFileGuid;
  VOID            *Fdt;
  UINTN           FdtSize;
  INT32           Ret;

  switch (CompatMode) {
    case FDT_COMPAT_MODE_VENDOR:
      DEBUG ((DEBUG_INFO, "FdtPlatform: Using vendor FDT.\n"));
      break;
    case FDT_COMPAT_MODE_MAINLINE:
      DEBUG ((DEBUG_INFO, "FdtPlatform: Using mainline FDT.\n"));
      break;
    case FDT_COMPAT_MODE_UNSUPPORTED:
      DEBUG ((DEBUG_WARN, "FdtPlatform: No firmware FDT found!\n"));
      return EFI_NOT_FOUND;
    default:
      DEBUG ((DEBUG_ERROR, "FdtPlatform: Invalid compat mode: %u\n", CompatMode));
      ASSERT (FALSE);
      return EFI_INVALID_PARAMETER;
  }

  DtbFileGuid = PlatformGetDtbFileGuid (CompatMode);
  if (DtbFileGuid == NULL) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: Compat mode unsupported by platform!\n"));
    ASSERT (FALSE);
    return EFI_UNSUPPORTED;
  }

  Status = GetSectionFromAnyFv (
             DtbFileGuid,
             EFI_SECTION_RAW,
             0,
             &Fdt,
             &FdtSize
             );
  if (EFI_ERROR (Status)) {
    return EFI_NOT_FOUND;
  }

  Ret = FdtCheckHeader (Fdt);
  if (Ret) {
    DEBUG ((
      DEBUG_ERROR,
      "FdtPlatform: Firmware FDT has an invalid header! Ret=%a\n",
      FdtStrerror (Ret)
      ));
    return EFI_NOT_FOUND;
  }

  *PlatformFdt = Fdt;

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
FdtPlatformDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;
  UINT32      CompatMode;

  if ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_FDT) == 0) {
    DEBUG ((DEBUG_WARN, "FdtPlatform: FDT support is disabled by the settings.\n"));
    return EFI_UNSUPPORTED;
  }

  //
  // Always: FdtFixupDsiPanel needs the connected consoles as well, and a
  // board without a DSI panel returns from it at once.
  //
  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,                  // Type
                  TPL_CALLBACK,                       // NotifyTpl
                  NotifyReadyToBoot,                  // NotifyFunction
                  NULL,                               // NotifyContext
                  &gEfiEventReadyToBootGuid,          // EventGroup
                  &Event                              // Event
                  );
  ASSERT_EFI_ERROR (Status);

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,                  // Type
                  TPL_CALLBACK,                       // NotifyTpl
                  NotifyExitBootServices,             // NotifyFunction
                  NULL,                               // NotifyContext
                  &gEfiEventExitBootServicesGuid,     // EventGroup
                  &Event                              // Event
                  );
  ASSERT_EFI_ERROR (Status);

  //
  // For loaders that bring their own tree (stubble, systemd-stub): the same
  // fix-ups on it.  Installed only when this driver stays resident,
  // and also when the firmware has no tree of its own.
  //
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &ImageHandle,
                  &mEfiDtFixupProtocolGuid,
                  &mDtFixupProtocol,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "FdtPlatform: Failed to install EFI_DT_FIXUP_PROTOCOL. Status=%r\n", Status));
  }

  CompatMode = PcdGet32 (PcdFdtCompatMode);

  Status = LoadPlatformFdt (&mPlatformFdt, CompatMode);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "FdtPlatform: Failed to load firmware FDT. Status=%r\n", Status));
    return EFI_SUCCESS;
  }

  ApplyPlatformFdtFixups (&mPlatformFdt);

  Status = gBS->InstallConfigurationTable (&gFdtTableGuid, mPlatformFdt);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_WARN,
      "FdtPlatform: Failed to install firmware DTB as config table. Status=%r\n",
      Status
      ));
  }

  return EFI_SUCCESS;
}
