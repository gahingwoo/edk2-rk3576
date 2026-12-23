/** @file
  A boot option for each Windows installation, named after the Windows
  version and first in BootOrder when the firmware adds it.

  Windows' own entry ("Windows Boot Manager", written by bcdboot from the
  OS) is not enough here: on eMMC the variables an OS writes are lost at the
  next reset unless "Save OS Variable Changes to eMMC" is on, so a fresh
  variable store has no Windows entry at all and the board only boots
  Windows through the eMMC's generic "UEFI ... eMMC User Data" option, if
  nothing else comes first.

  Once per boot, after the disks are connected: every EFI System Partition
  holding \EFI\Microsoft\Boot\bootmgfw.efi gets a Boot#### for that file
  unless one exists already (a bcdboot entry HD(...)/\EFI\...\bootmgfw.efi
  counts).  Its name is the description of the default entry in that ESP's
  BCD store ("Windows 11"), "Windows" when the store cannot be read, with
  the disk kind added ("Windows 11 (NVMe)") when more than one ESP has
  Windows.  An existing option is renamed the same way when its name
  differs (Windows' own entry is named after {bootmgr}, "Windows Boot
  Manager" or an older "Windows 10"); with no readable BCD, only one called
  "Windows Boot Manager" is.  Several options for the same partition become one
  (WindowsBootPlan.h).

  An option is moved to the front of BootOrder only the first time the
  firmware sees Windows on that partition; the partitions are remembered in
  the variable WindowsBootPartitions.  After that an option that has to be
  added again goes to the end and a rename does not move it, so an order
  changed by hand stays.

  The options the firmware adds carry no optional data.  bcdboot's entries
  carry "WINDOWS" + BCDOBJECT={bootmgr}, and a Windows that finds that tag
  on an entry for another partition's boot manager deletes it: an entry
  for the eMMC's Windows 10 written with the tag was gone after every boot
  of the NVMe's Windows 11 (CM5-IO, 2026-11-28).  Without the tag the entry
  is a plain firmware application to Windows.

  The cost on a normal boot is one file open per ESP, one read of the
  Boot#### variables and one of WindowsBootPartitions, and a read of the BCD
  of each ESP that has an option.

  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Uefi.h>
#include <Guid/FileInfo.h>
#include <Guid/GlobalVariable.h>
#include <Library/UefiBootManagerLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/PartitionInfo.h>
#include <Protocol/SimpleFileSystem.h>

#include "PlatformBm.h"
#include "WindowsBcd.h"
#include "WindowsBootPlan.h"

#define WINDOWS_BOOTMGR_PATH  L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi"
#define WINDOWS_BCD_PATH      L"\\EFI\\Microsoft\\Boot\\BCD"
#define WINDOWS_BOOTMGR_NAME  L"Windows Boot Manager"
#define WINDOWS_FALLBACK_NAME L"Windows"
#define WINDOWS_MAX_ESPS      8
#define WINDOWS_MAX_MATCHES   16
#define WINDOWS_NAME_CHARS    64
#define WINDOWS_BCD_MAX_SIZE  SIZE_4MB

typedef struct {
  EFI_HANDLE               Handle;
  EFI_DEVICE_PATH_PROTOCOL *DevicePath;
  HARDDRIVE_DEVICE_PATH    *Hd;
  CONST CHAR16             *Kind;
} WINDOWS_ESP;

//
// WindowsBootPartitions: the partitions Windows was seen on (put first once),
// and DefaultBootTarget (DefaultBoot.c).
//
EFI_GUID  gPlatformWindowsBootVarGuid = {
  0x6b57d6bf, 0x5d25, 0x4798, { 0x86, 0x3a, 0x86, 0xb9, 0xd4, 0x64, 0xa5, 0xba }
};

#define WINDOWS_PARTITIONS_VAR  L"WindowsBootPartitions"

//
// What the last PlatformSyncWindowsBootOptions found, for DefaultBoot.c.
//
STATIC WINDOWS_ESP    mFoundEsps[WINDOWS_MAX_ESPS];
STATIC UINT32         mFoundSeen[WINDOWS_MAX_ESPS];
STATIC UINTN          mFoundEspCount;

//
// The name of each, as WindowsOptionName makes it, read the first time it
// is asked for (PlatformWindowsName).
//
STATIC CHAR16  mFoundNames[WINDOWS_MAX_ESPS][WINDOWS_NAME_CHARS + 16];

/**
  TRUE if Option carries bcdboot's optional data ("WINDOWS\0..."), that is,
  it is Windows' own entry.
**/
STATIC
BOOLEAN
WindowsOptionIsBcdboot (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  return (Option->OptionalData != NULL)
         && (Option->OptionalDataSize >= 8)
         && (CompareMem (Option->OptionalData, "WINDOWS", 8) == 0);
}

/**
  The kind of disk a device path is on, for telling two Windows apart.
**/
STATIC
CONST CHAR16 *
WindowsDiskKind (
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;

  for (Node = DevicePath; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if (DevicePathType (Node) != MESSAGING_DEVICE_PATH) {
      continue;
    }

    switch (DevicePathSubType (Node)) {
      case MSG_USB_DP:
      case MSG_USB_CLASS_DP:
      case MSG_USB_WWID_DP:
        return L"USB";
      case MSG_NVME_NAMESPACE_DP:
        return L"NVMe";
      case MSG_EMMC_DP:
        return L"eMMC";
      case MSG_SD_DP:
        return L"SD";
      case MSG_SATA_DP:
        return L"SATA";
      default:
        break;
    }
  }

  return L"disk";
}

CONST CHAR16 *
PlatformDiskKind (
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  return WindowsDiskKind (DevicePath);
}

/**
  The partition node of a device path: the first one (a short-form option
  starts with it), or NULL.
**/
STATIC
HARDDRIVE_DEVICE_PATH *
WindowsHdNode (
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;

  for (Node = DevicePath; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if (  (DevicePathType (Node) == MEDIA_DEVICE_PATH)
       && (DevicePathSubType (Node) == MEDIA_HARDDRIVE_DP)
       && (DevicePathNodeLength (Node) >= sizeof (HARDDRIVE_DEVICE_PATH)))
    {
      return (HARDDRIVE_DEVICE_PATH *)Node;
    }
  }

  return NULL;
}

STATIC
BOOLEAN
WindowsSamePartition (
  IN CONST HARDDRIVE_DEVICE_PATH  *A,
  IN CONST HARDDRIVE_DEVICE_PATH  *B
  )
{
  return (A->PartitionNumber == B->PartitionNumber)
         && (A->MBRType == B->MBRType)
         && (A->SignatureType == B->SignatureType)
         && (CompareMem (A->Signature, B->Signature, sizeof (A->Signature)) == 0);
}

/**
  ASCII-case-insensitive comparison of a file path node's text, which is not
  necessarily NUL-terminated inside the node, with Want.
**/
STATIC
BOOLEAN
WindowsFileNodeIs (
  IN EFI_DEVICE_PATH_PROTOCOL  *Node,
  IN CONST CHAR16              *Want
  )
{
  CONST CHAR16  *Path;
  UINTN         Chars;
  UINTN         Index;
  CHAR16        A;
  CHAR16        B;

  if (  (DevicePathType (Node) != MEDIA_DEVICE_PATH)
     || (DevicePathSubType (Node) != MEDIA_FILEPATH_DP)
     || (DevicePathNodeLength (Node) < sizeof (EFI_DEVICE_PATH_PROTOCOL)))
  {
    return FALSE;
  }

  Path  = ((FILEPATH_DEVICE_PATH *)Node)->PathName;
  Chars = (DevicePathNodeLength (Node) - sizeof (EFI_DEVICE_PATH_PROTOCOL)) / sizeof (CHAR16);
  for (Index = 0; Index < Chars; Index++) {
    A = ReadUnaligned16 ((CONST UINT16 *)&Path[Index]);
    B = Want[Index];
    if (A == L'\0') {
      break;
    }

    if ((A >= L'A') && (A <= L'Z')) {
      A += L'a' - L'A';
    }

    if ((B >= L'A') && (B <= L'Z')) {
      B += L'a' - L'A';
    }

    if (A != B) {
      return FALSE;
    }
  }

  return Want[Index] == L'\0';
}

/**
  TRUE if Option boots bootmgfw.efi from the partition of Esp, through a
  short-form HD(...)/File path (bcdboot's) or a full one (ours).
**/
STATIC
BOOLEAN
WindowsOptionBootsEsp (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option,
  IN CONST WINDOWS_ESP                   *Esp
  )
{
  HARDDRIVE_DEVICE_PATH  *Hd;

  Hd = WindowsHdNode (Option->FilePath);
  if ((Hd == NULL) || !WindowsSamePartition (Hd, Esp->Hd)) {
    return FALSE;
  }

  return WindowsFileNodeIs (NextDevicePathNode (&Hd->Header), WINDOWS_BOOTMGR_PATH);
}

/**
  The file's EFI_FILE_INFO, to be freed by the caller, or NULL.
**/
STATIC
EFI_FILE_INFO *
WindowsFileInfo (
  IN EFI_FILE_PROTOCOL  *File
  )
{
  EFI_STATUS     Status;
  EFI_FILE_INFO  *Info;
  UINTN          Size;

  Size   = 0;
  Status = File->GetInfo (File, &gEfiFileInfoGuid, &Size, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    return NULL;
  }

  Info = AllocatePool (Size);
  if (Info == NULL) {
    return NULL;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &Size, Info);
  if (EFI_ERROR (Status)) {
    FreePool (Info);
    return NULL;
  }

  return Info;
}

/**
  Read the default entry's description from the ESP's BCD store into Name
  (WINDOWS_NAME_CHARS), or WINDOWS_FALLBACK_NAME.  TRUE when it was read
  from the BCD.
**/
STATIC
BOOLEAN
WindowsReadName (
  IN  CONST WINDOWS_ESP  *Esp,
  OUT CHAR16             *Name
  )
{
  EFI_STATUS                       Status;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  EFI_FILE_INFO                    *Info;
  UINT8                            *Buffer;
  UINTN                            Size;
  INTN                             Result;

  Buffer = NULL;
  Size   = 0;
  Result = -1;

  Status = gBS->HandleProtocol (Esp->Handle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (!EFI_ERROR (Status)) {
    Status = Fs->OpenVolume (Fs, &Root);
  }

  if (!EFI_ERROR (Status)) {
    Status = Root->Open (Root, &File, WINDOWS_BCD_PATH, EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR (Status)) {
      Info = WindowsFileInfo (File);
      if ((Info != NULL) && (Info->FileSize > 0) && (Info->FileSize <= WINDOWS_BCD_MAX_SIZE)) {
        Size   = (UINTN)Info->FileSize;
        Buffer = AllocatePool (Size);
        if (Buffer != NULL) {
          Status = File->Read (File, &Size, Buffer);
          if (!EFI_ERROR (Status)) {
            Result = WbcdDefaultDescription (Buffer, (wbcd_u32)Size, (wbcd_u16 *)Name, WINDOWS_NAME_CHARS);
          }

          FreePool (Buffer);
        }
      } else {
        Status = EFI_BAD_BUFFER_SIZE;
      }

      if (Info != NULL) {
        FreePool (Info);
      }

      File->Close (File);
    }

    Root->Close (Root);
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: BCD on %s: %r, %u bytes, result %d\n",
    __func__,
    Esp->Kind,
    Status,
    (UINT32)Size,
    (INT32)Result
    ));

  if (Result != WBCD_OK) {
    StrCpyS (Name, WINDOWS_NAME_CHARS, WINDOWS_FALLBACK_NAME);
    return FALSE;
  }

  return TRUE;
}

/**
  Move Boot#### OptionNumber to the front of BootOrder, adding it there if
  BootOrder does not list it.
**/
VOID
PlatformMoveBootOptionToFront (
  IN UINTN  OptionNumber
  )
{
  UINT16  *BootOrder;
  UINT16  *NewOrder;
  UINTN   Size;
  UINTN   Count;
  UINTN   Index;
  UINTN   Next;

  GetEfiGlobalVariable2 (EFI_BOOT_ORDER_VARIABLE_NAME, (VOID **)&BootOrder, &Size);
  Count = (BootOrder != NULL) ? Size / sizeof (UINT16) : 0;
  if ((Count > 0) && (BootOrder[0] == OptionNumber)) {
    FreePool (BootOrder);
    return;
  }

  NewOrder = AllocatePool ((Count + 1) * sizeof (UINT16));
  if (NewOrder != NULL) {
    NewOrder[0] = (UINT16)OptionNumber;
    Next        = 1;
    for (Index = 0; Index < Count; Index++) {
      if (BootOrder[Index] != OptionNumber) {
        NewOrder[Next++] = BootOrder[Index];
      }
    }

    gRT->SetVariable (
           EFI_BOOT_ORDER_VARIABLE_NAME,
           &gEfiGlobalVariableGuid,
           EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
           Next * sizeof (UINT16),
           NewOrder
           );
    FreePool (NewOrder);
  }

  if (BootOrder != NULL) {
    FreePool (BootOrder);
  }
}

/**
  Find the ESPs that hold bootmgfw.efi.  Only partitions marked as ESP
  (GPT type, or MBR type 0xEF) are looked at: a Windows installer or WinPE
  stick is a plain FAT partition and must not get a permanent option at the
  front of the boot order.
**/
STATIC
UINTN
WindowsFindEsps (
  OUT WINDOWS_ESP  *Esps
  )
{
  EFI_STATUS                       Status;
  EFI_HANDLE                       *Handles;
  UINTN                            HandleCount;
  UINTN                            Index;
  UINTN                            Count;
  EFI_PARTITION_INFO_PROTOCOL      *PartInfo;
  EFI_DEVICE_PATH_PROTOCOL         *DevicePath;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  HARDDRIVE_DEVICE_PATH            *Hd;

  Count  = 0;
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status)) {
    return 0;
  }

  for (Index = 0; (Index < HandleCount) && (Count < WINDOWS_MAX_ESPS); Index++) {
    Status = gBS->HandleProtocol (Handles[Index], &gEfiPartitionInfoProtocolGuid, (VOID **)&PartInfo);
    if (EFI_ERROR (Status) || (PartInfo->System != 1)) {
      continue;
    }

    Status = gBS->HandleProtocol (Handles[Index], &gEfiDevicePathProtocolGuid, (VOID **)&DevicePath);
    if (EFI_ERROR (Status)) {
      continue;
    }

    Hd = WindowsHdNode (DevicePath);
    if (Hd == NULL) {
      continue;
    }

    Status = gBS->HandleProtocol (Handles[Index], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
    if (EFI_ERROR (Status) || EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
      continue;
    }

    Status = Root->Open (Root, &File, WINDOWS_BOOTMGR_PATH, EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR (Status)) {
      File->Close (File);
      Esps[Count].Handle     = Handles[Index];
      Esps[Count].DevicePath = DevicePath;
      Esps[Count].Hd         = Hd;
      Esps[Count].Kind       = WindowsDiskKind (DevicePath);
      Count++;
    }

    Root->Close (Root);
  }

  FreePool (Handles);
  return Count;
}

/**
  The option's name for Esp: the BCD description, with the disk kind when
  there is more than one Windows.
**/
STATIC
BOOLEAN
WindowsOptionName (
  IN  CONST WINDOWS_ESP  *Esp,
  IN  UINTN              EspCount,
  OUT CHAR16             *Name,
  IN  UINTN              NameChars
  )
{
  CHAR16   Description[WINDOWS_NAME_CHARS];
  BOOLEAN  FromBcd;

  FromBcd = WindowsReadName (Esp, Description);
  if (EspCount > 1) {
    UnicodeSPrint (Name, NameChars * sizeof (CHAR16), L"%s (%s)", Description, Esp->Kind);
  } else {
    StrCpyS (Name, NameChars, Description);
  }

  return FromBcd;
}

/**
  HD(...)/\EFI\Microsoft\Boot\bootmgfw.efi for Esp, allocated, or NULL.
**/
STATIC
EFI_DEVICE_PATH_PROTOCOL *
WindowsShortForm (
  IN CONST WINDOWS_ESP  *Esp
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *HdOnly;
  EFI_DEVICE_PATH_PROTOCOL  *FileNode;
  EFI_DEVICE_PATH_PROTOCOL  *ShortForm;

  HdOnly    = AppendDevicePathNode (NULL, &Esp->Hd->Header);
  FileNode  = FileDevicePath (NULL, WINDOWS_BOOTMGR_PATH);
  ShortForm = ((HdOnly != NULL) && (FileNode != NULL)) ? AppendDevicePath (HdOnly, FileNode) : NULL;
  if (HdOnly != NULL) {
    FreePool (HdOnly);
  }

  if (FileNode != NULL) {
    FreePool (FileNode);
  }

  return ShortForm;
}

/**
  The partition of Esp as WindowsBootPartitions remembers it.
**/
STATIC
VOID
WindowsPartitionKey (
  IN  CONST WINDOWS_ESP  *Esp,
  OUT WBP_PARTITION      *Key
  )
{
  ZeroMem (Key, sizeof (*Key));
  CopyMem (Key->Signature, Esp->Hd->Signature, sizeof (Key->Signature));
  Key->PartitionNumber = Esp->Hd->PartitionNumber;
  Key->SignatureType   = Esp->Hd->SignatureType;
}

/**
  Make the options in Match (indices into BootOptions, in BootOrder order)
  one: see WbpMerge.  Returns the index of the one kept.
**/
STATIC
UINTN
WindowsMergeOptions (
  IN EFI_BOOT_MANAGER_LOAD_OPTION  *BootOptions,
  IN CONST UINTN                   *Match,
  IN UINTN                         MatchCount,
  IN CONST WINDOWS_ESP             *Esp
  )
{
  EFI_STATUS  Status;
  UINT16      Numbers[WINDOWS_MAX_MATCHES];
  UINT8       Tagged[WINDOWS_MAX_MATCHES];
  UINT16      Delete[WINDOWS_MAX_MATCHES];
  UINT16      Keep;
  UINT16      *BootOrder;
  UINTN       Size;
  wbp_u32     Count;
  wbp_u32     Deleted;
  UINTN       Index;
  UINTN       Kept;

  for (Index = 0; Index < MatchCount; Index++) {
    Numbers[Index] = (UINT16)BootOptions[Match[Index]].OptionNumber;
    Tagged[Index]  = WindowsOptionIsBcdboot (&BootOptions[Match[Index]]) ? 1 : 0;
  }

  GetEfiGlobalVariable2 (EFI_BOOT_ORDER_VARIABLE_NAME, (VOID **)&BootOrder, &Size);
  if (BootOrder == NULL) {
    return Match[0];
  }

  Count   = (wbp_u32)(Size / sizeof (UINT16));
  Deleted = WbpMerge (BootOrder, &Count, Numbers, Tagged, (wbp_u32)MatchCount, &Keep, Delete);
  Status  = gRT->SetVariable (
                   EFI_BOOT_ORDER_VARIABLE_NAME,
                   &gEfiGlobalVariableGuid,
                   EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                   Count * sizeof (UINT16),
                   BootOrder
                   );
  FreePool (BootOrder);

  if (!EFI_ERROR (Status)) {
    for (Index = 0; Index < Deleted; Index++) {
      EfiBootManagerDeleteLoadOptionVariable (Delete[Index], LoadOptionTypeBoot);
      DEBUG ((
        DEBUG_INFO,
        "%a: Boot%04x deleted, it boots the same Windows on %s as Boot%04x\n",
        __func__,
        (UINT32)Delete[Index],
        Esp->Kind,
        (UINT32)Keep
        ));
    }
  }

  Kept = Match[0];
  for (Index = 0; Index < MatchCount; Index++) {
    if (Numbers[Index] == Keep) {
      Kept = Match[Index];
    }
  }

  return Kept;
}

/**
  Add, name, merge and order the Windows boot options (see the file
  header).  Called once per boot, after the disks are connected.
**/
VOID
PlatformSyncWindowsBootOptions (
  VOID
  )
{
  EFI_STATUS                    Status;
  WINDOWS_ESP                   Esps[WINDOWS_MAX_ESPS];
  UINTN                         EspCount;
  UINTN                         EspIndex;
  EFI_BOOT_MANAGER_LOAD_OPTION  *BootOptions;
  UINTN                         BootOptionCount;
  UINTN                         Index;
  UINTN                         Match[WINDOWS_MAX_MATCHES];
  UINTN                         MatchCount;
  UINTN                         Kept;
  CHAR16                        Name[WINDOWS_NAME_CHARS + 16];
  CHAR16                        *NewDescription;
  EFI_DEVICE_PATH_PROTOCOL      *ShortForm;
  EFI_BOOT_MANAGER_LOAD_OPTION  NewOption;
  WBP_PARTITION                 Seen[WBP_MAX_PARTITIONS];
  WBP_PARTITION                 *Stored;
  WBP_PARTITION                 Key;
  wbp_u32                       SeenCount;
  BOOLEAN                       SeenChanged;
  UINTN                         Size;
  BOOLEAN                       WasSeen;
  BOOLEAN                       FromBcd;

  mFoundEspCount = 0;
  ZeroMem (mFoundNames, sizeof (mFoundNames));
  EspCount       = WindowsFindEsps (Esps);
  if (EspCount == 0) {
    DEBUG ((DEBUG_INFO, "%a: no EFI System Partition with Windows\n", __func__));
    return;
  }

  SeenCount = 0;
  Status    = GetVariable2 (WINDOWS_PARTITIONS_VAR, &gPlatformWindowsBootVarGuid, (VOID **)&Stored, &Size);
  if (!EFI_ERROR (Status) && (Stored != NULL)) {
    if ((Size % sizeof (WBP_PARTITION)) == 0) {
      SeenCount = (wbp_u32)MIN (Size / sizeof (WBP_PARTITION), WBP_MAX_PARTITIONS);
      CopyMem (Seen, Stored, SeenCount * sizeof (WBP_PARTITION));
    }

    FreePool (Stored);
  }

  SeenChanged = FALSE;

  BootOptions = EfiBootManagerGetLoadOptions (&BootOptionCount, LoadOptionTypeBoot);

  for (EspIndex = 0; EspIndex < EspCount; EspIndex++) {
    WindowsPartitionKey (&Esps[EspIndex], &Key);
    WasSeen   = WbpSeen (Seen, SeenCount, &Key) != 0;
    if (!WasSeen) {
      SeenCount   = WbpRemember (Seen, SeenCount, &Key);
      SeenChanged = TRUE;
    }

    MatchCount = 0;
    for (Index = 0; (Index < BootOptionCount) && (MatchCount < WINDOWS_MAX_MATCHES); Index++) {
      if (WindowsOptionBootsEsp (&BootOptions[Index], &Esps[EspIndex])) {
        Match[MatchCount++] = Index;
      }
    }

    if (MatchCount > 0) {
      Kept = (MatchCount > 1) ? WindowsMergeOptions (BootOptions, Match, MatchCount, &Esps[EspIndex]) : Match[0];

      //
      // The kept option takes the name the firmware would give it, so that
      // Change Boot Order, the Boot Manager, Boot Settings and the picker
      // all say "Windows 11".  Windows writes its own entry with the
      // description of {bootmgr} in its BCD ("Windows Boot Manager", or
      // an older "Windows 10"), and writes it again when it runs; that
      // costs one variable write at the next boot.  Windows finds its
      // entry by the {bootmgr} tag in the optional data, not by the name,
      // so a renamed entry is still its own.  An unreadable BCD renames
      // only "Windows Boot Manager", to "Windows".
      //
      FromBcd = WindowsOptionName (&Esps[EspIndex], EspCount, Name, ARRAY_SIZE (Name));
      StrCpyS (mFoundNames[EspIndex], ARRAY_SIZE (mFoundNames[EspIndex]), Name);
      if (  (StrCmp (BootOptions[Kept].Description, Name) == 0)
         || (!FromBcd && (StrCmp (BootOptions[Kept].Description, WINDOWS_BOOTMGR_NAME) != 0)))
      {
        DEBUG ((
          DEBUG_INFO,
          "%a: Boot%04x \"%s\" boots Windows on %s\n",
          __func__,
          (UINT32)BootOptions[Kept].OptionNumber,
          BootOptions[Kept].Description,
          Esps[EspIndex].Kind
          ));
        continue;
      }

      DEBUG ((
        DEBUG_INFO,
        "%a: Boot%04x \"%s\" is renamed\n",
        __func__,
        (UINT32)BootOptions[Kept].OptionNumber,
        BootOptions[Kept].Description
        ));
      NewDescription = AllocateCopyPool (StrSize (Name), Name);
      if (NewDescription == NULL) {
        continue;
      }

      FreePool (BootOptions[Kept].Description);
      BootOptions[Kept].Description = NewDescription;
      Status                        = EfiBootManagerLoadOptionToVariable (&BootOptions[Kept]);
      if (!EFI_ERROR (Status) && !WasSeen) {
        PlatformMoveBootOptionToFront (BootOptions[Kept].OptionNumber);
      }

      DEBUG ((
        DEBUG_INFO,
        "%a: Boot%04x renamed \"%s\"%a: %r\n",
        __func__,
        (UINT32)BootOptions[Kept].OptionNumber,
        Name,
        WasSeen ? ", BootOrder kept" : " and moved to the front of BootOrder",
        Status
        ));
      continue;
    }

    //
    // HD(...)/\EFI\Microsoft\Boot\bootmgfw.efi, the short form bcdboot
    // writes: the boot manager finds the partition wherever the disk is
    // plugged in.  No optional data (file header).
    //
    ShortForm = WindowsShortForm (&Esps[EspIndex]);
    if (ShortForm != NULL) {
      WindowsOptionName (&Esps[EspIndex], EspCount, Name, ARRAY_SIZE (Name));
      Status = EfiBootManagerInitializeLoadOption (
                 &NewOption,
                 LoadOptionNumberUnassigned,
                 LoadOptionTypeBoot,
                 LOAD_OPTION_ACTIVE,
                 Name,
                 ShortForm,
                 NULL,
                 0
                 );
      if (!EFI_ERROR (Status)) {
        Status = EfiBootManagerAddLoadOptionVariable (&NewOption, WasSeen ? MAX_UINTN : 0);
        DEBUG ((
          DEBUG_INFO,
          "%a: Boot%04x \"%s\" added at the %a of BootOrder for Windows on %s: %r\n",
          __func__,
          (UINT32)NewOption.OptionNumber,
          Name,
          WasSeen ? "end" : "front",
          Esps[EspIndex].Kind,
          Status
          ));
        EfiBootManagerFreeLoadOption (&NewOption);
      }
    }

    if (ShortForm != NULL) {
      FreePool (ShortForm);
    }
  }

  EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);

  for (EspIndex = 0; EspIndex < EspCount; EspIndex++) {
    WindowsPartitionKey (&Esps[EspIndex], &Key);
    mFoundEsps[EspIndex] = Esps[EspIndex];
    mFoundSeen[EspIndex] = WbpSeenIndex (Seen, SeenCount, &Key);
  }

  mFoundEspCount = EspCount;

  if (SeenChanged) {
    Status = gRT->SetVariable (
                    WINDOWS_PARTITIONS_VAR,
                    &gPlatformWindowsBootVarGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                    SeenCount * sizeof (WBP_PARTITION),
                    Seen
                    );
    DEBUG ((DEBUG_INFO, "%a: %u partition(s) remembered: %r\n", __func__, SeenCount, Status));
  }
}

/**
  The name of the Windows on ESP Index of the last
  PlatformSyncWindowsBootOptions: what an option the firmware adds or
  renames for it is called ("Windows 11", "Windows 11 (NVMe)"), from that
  ESP's BCD, whatever an existing option's description says.  NULL for an
  Index out of range.
**/
CONST CHAR16 *
PlatformWindowsName (
  IN UINTN  Index
  )
{
  if (Index >= mFoundEspCount) {
    return NULL;
  }

  if (mFoundNames[Index][0] == L'\0') {
    WindowsOptionName (&mFoundEsps[Index], mFoundEspCount, mFoundNames[Index], ARRAY_SIZE (mFoundNames[Index]));
  }

  return mFoundNames[Index];
}

/**
  How many Windows ESPs the last PlatformSyncWindowsBootOptions found, and
  for each its disk kind (WBP_DEFAULT_EMMC..USB, 0 for another) and its
  place in the first-sighting list (WBP_NOT_SEEN when not there).
**/
UINTN
PlatformWindowsFound (
  OUT UINT8   *Kind,
  OUT UINT32  *SeenIndex,
  IN  UINTN   Max
  )
{
  UINTN  Index;

  for (Index = 0; (Index < mFoundEspCount) && (Index < Max); Index++) {
    Kind[Index] = (StrCmp (mFoundEsps[Index].Kind, L"eMMC") == 0) ? WBP_DEFAULT_EMMC
                  : (StrCmp (mFoundEsps[Index].Kind, L"NVMe") == 0) ? WBP_DEFAULT_NVME
                  : (StrCmp (mFoundEsps[Index].Kind, L"SD") == 0) ? WBP_DEFAULT_SD
                  : (StrCmp (mFoundEsps[Index].Kind, L"USB") == 0) ? WBP_DEFAULT_USB
                  : 0;
    SeenIndex[Index] = mFoundSeen[Index];
  }

  return MIN (mFoundEspCount, Max);
}

/**
  The boot target of found ESP Index (short form, allocated), or NULL.
**/
EFI_DEVICE_PATH_PROTOCOL *
PlatformWindowsTarget (
  IN UINTN  Index
  )
{
  return (Index < mFoundEspCount) ? WindowsShortForm (&mFoundEsps[Index]) : NULL;
}
