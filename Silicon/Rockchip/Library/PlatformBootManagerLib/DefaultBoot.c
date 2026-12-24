/** @file
  The default boot entry: one choice kept first in BootOrder, whatever
  order an OS leaves.

  Each Windows puts its own entry first when it runs (and on the CM5-IO
  with Windows on eMMC and NVMe, deletes the other's), so the last one run
  became the default, and a crashing one a boot loop (2026-11-28).

  The variable DefaultBootOs (read through PcdDefaultBootOs) says which
  entry.  The Boot Settings page (BootSettings.c) sets 5 when Armbian
  (U-Boot) is chosen as "Default System" and 0 when a Windows is; 1 to 4
  and 255 are set only by tools:

    0    remembered: the boot target in the variable DefaultBootTarget.
         While there is none (a new variable store, or the first boot
         after an update from a firmware without it), the Windows entry
         that is first in BootOrder is taken as the target and stored, so
         the default a board had before stays; with no Windows entry in
         BootOrder, the Windows found first (the first entry of
         WindowsBootPartitions that is present)
    1-4  the Windows on eMMC, NVMe, SD, USB (the first of that kind)
    5    "Armbian (U-Boot)" while it is listed: PlatformBm.c makes that
         option active and puts it first, so the boot order starts it;
         the Windows behind it, and the default while it is not listed,
         are picked as for 0
    255  off: BootOrder is left alone

  A boot target is a device path; an entry matches it by partition and file
  path, not by Boot#### number, which Windows changes when it writes its
  entry again (WindowsBootPlan.h, WbpDpSameTarget).  DefaultBootTarget
  ({6b57d6bf-5d25-4798-863a-86b9d464a5ba}, NV+BS, so an OS cannot change
  it) holds the path from the HD() node on for a disk entry, the whole path
  for another.

  When the partition of the default is not connected (its drive is
  unplugged, or slow), the first Windows that is there comes second in
  BootOrder: the boot manager still tries the default first, which finds a
  drive that has appeared by then, and the picker (OsPicker.c) shows the
  second as what will start.  The default stays remembered for the day its
  drive is back.

  A remembered target that no boot option starts and whose partition is
  not connected is left over from a Windows that is gone
  (DefaultTargetIsGone): it is forgotten and the boot order's Windows
  taken, as on a first boot.  The options of partitions that are gone from
  the eMMC or an NVMe drive have been deleted by then (BootEntryLib).

  Every boot, after the Windows entries are synced, the entry for the
  default is moved to the front of BootOrder when it is not there.
  BootNext is not touched, so a one-shot boot (the boot menu, an OS's
  "restart to") still goes first.

  "Start Last System Again" (the variable StartLast, off by default): the
  system that ran last, Armbian (U-Boot) or a Windows, takes the place of the
  default in this boot's order while it is there.  A system that restarts
  itself comes back, whichever the default is.  Its boot target is kept in the
  variable LastStarted (as DefaultBootTarget), written when a system is
  started that is not the one in it.  The default itself does not change.
  Nothing tells a restart from a power on: no register or memory survives the
  resets of these boards.

  A choice made by hand: the first active entry of BootOrder is noted at the
  end of AfterConsole.  When a different entry is first at ReadyToBoot or
  at a reset before the OS has started, BootOrder was changed in setup
  (Boot Settings > Default System, Boot Maintenance Manager > Advanced Boot
  Options > Change Boot Order) or the UEFI Shell in this boot, never by an
  OS, whose changes come after ExitBootServices.  That entry becomes
  DefaultBootTarget, and any other setting (1-5) goes back to 0.

  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Uefi.h>
#include <Guid/BootSettingsFormSet.h>
#include <Guid/GlobalVariable.h>
#include <Library/BootEntryLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Protocol/PlatformSpecificResetFilter.h>
#include <Protocol/ResetNotification.h>

#include "PlatformBm.h"
#include "WindowsBootPlan.h"

#define DEFAULT_TARGET_VAR    L"DefaultBootTarget"
#define DEFAULT_TARGET_MAX    1024
#define LAST_STARTED_VAR      L"LastStarted"
#define DEFAULT_MAX_ESPS      8

STATIC EFI_DEVICE_PATH_PROTOCOL  *mFirstAtConsole;
STATIC BOOLEAN                   mWatching;
STATIC BOOLEAN                   mOsStarted;

STATIC
CONST CHAR8 *
DefaultModeName (
  IN UINT8    Mode,
  IN BOOLEAN  FromTarget
  )
{
  switch (Mode) {
    case WBP_DEFAULT_REMEMBERED:
      return FromTarget ? "remembered entry" : "first Windows found";
    case WBP_DEFAULT_EMMC:
      return "Windows on eMMC";
    case WBP_DEFAULT_NVME:
      return "Windows on NVMe";
    case WBP_DEFAULT_SD:
      return "Windows on SD card";
    case WBP_DEFAULT_USB:
      return "Windows on USB";
    case WBP_DEFAULT_ARMBIAN:
      return FromTarget ? "remembered entry (behind Armbian)" : "first Windows found (behind Armbian)";
    default:
      return "?";
  }
}

/**
  The setting, with an unknown value read as 0.
**/
STATIC
UINT8
DefaultMode (
  VOID
  )
{
  UINT8  Mode;

  Mode = PcdGet8 (PcdDefaultBootOs);
  if ((Mode > WBP_DEFAULT_ARMBIAN) && (Mode != WBP_DEFAULT_OFF)) {
    Mode = WBP_DEFAULT_REMEMBERED;
  }

  return Mode;
}

/**
  The variable Name (DefaultBootTarget or LastStarted) when it holds a
  well-formed device path, else NULL.
**/
STATIC
EFI_DEVICE_PATH_PROTOCOL *
DefaultReadTarget (
  IN CHAR16  *Name
  )
{
  EFI_STATUS  Status;
  VOID        *Data;
  UINTN       Size;

  Status = GetVariable2 (Name, &gPlatformWindowsBootVarGuid, &Data, &Size);
  if (EFI_ERROR (Status) || (Data == NULL)) {
    return NULL;
  }

  if ((Size > DEFAULT_TARGET_MAX) || (WbpDpSize (Data, (wbp_u32)Size) != Size)) {
    DEBUG ((DEBUG_WARN, "PlatformApplyDefaultBootEntry: %s is not a device path (%u bytes), ignored\n", Name, (UINT32)Size));
    FreePool (Data);
    return NULL;
  }

  return Data;
}

STATIC
BOOLEAN
DefaultSameTarget (
  IN EFI_DEVICE_PATH_PROTOCOL  *A,
  IN EFI_DEVICE_PATH_PROTOCOL  *B
  )
{
  return WbpDpSameTarget (
           (CONST wbp_u8 *)A,
           (wbp_u32)GetDevicePathSize (A),
           (CONST wbp_u8 *)B,
           (wbp_u32)GetDevicePathSize (B)
           ) != 0;
}

/**
  Store Path in the variable Name, DefaultBootTarget or LastStarted: from the HD() node on for a disk entry,
  so that it matches the entry whichever form (full or short) it is written
  in later.
**/
STATIC
EFI_STATUS
DefaultStoreTarget (
  IN CHAR16                    *Name,
  IN EFI_DEVICE_PATH_PROTOCOL  *Path
  )
{
  UINTN   Size;
  UINT32  Hd;

  Size = GetDevicePathSize (Path);
  Hd   = WbpDpFindHd ((CONST wbp_u8 *)Path, (wbp_u32)Size);
  if (Hd < Size) {
    Path  = (EFI_DEVICE_PATH_PROTOCOL *)((UINT8 *)Path + Hd);
    Size -= Hd;
  }

  return gRT->SetVariable (
                Name,
                &gPlatformWindowsBootVarGuid,
                EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                Size,
                Path
                );
}

/**
  With no DefaultBootTarget yet: the first shown Windows entry of BootOrder
  becomes it, so that the default does not change on the first boot of
  this firmware.  Returns a copy of that entry's path, or NULL when
  BootOrder holds no Windows entry.
**/
STATIC
EFI_DEVICE_PATH_PROTOCOL *
DefaultAdoptBootOrder (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         Index;
  EFI_DEVICE_PATH_PROTOCOL      *Path;

  Path    = NULL;
  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  for (Index = 0; Index < Count; Index++) {
    if (  ((Options[Index].Attributes & LOAD_OPTION_ACTIVE) != 0)
       && ((Options[Index].Attributes & LOAD_OPTION_HIDDEN) == 0)
       && PlatformIsWindowsOption (&Options[Index]))
    {
      break;
    }
  }

  if (Index < Count) {
    Path   = DuplicateDevicePath (Options[Index].FilePath);
    Status = DefaultStoreTarget (DEFAULT_TARGET_VAR, Options[Index].FilePath);
    DEBUG ((
      DEBUG_INFO,
      "PlatformApplyDefaultBootEntry: no %s yet, Boot%04x \"%s\" (the first Windows in BootOrder) is remembered: %r\n",
      DEFAULT_TARGET_VAR,
      (UINT32)Options[Index].OptionNumber,
      Options[Index].Description,
      Status
      ));
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
  return Path;
}

/**
  Is Target a disk entry whose partition is not here and that no boot
  option starts?  Then it is left over from a Windows that is gone (its
  partition deleted or reformatted, its option deleted), not one whose disk
  is unplugged: the firmware deletes a Windows option only when its disk is
  here and the partition is not (BootEntryLib), so an option stays while its
  disk is away, and PlatformSyncWindowsBootOptions adds one
  back for every ESP with Windows that is connected.  A path with no HD()
  node is never taken as gone.
**/
STATIC
BOOLEAN
DefaultTargetIsGone (
  IN EFI_DEVICE_PATH_PROTOCOL  *Target
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         Index;
  EFI_HANDLE                    *Handles;
  UINTN                         HandleCount;
  EFI_DEVICE_PATH_PROTOCOL      *Path;
  UINT32                        Size;
  UINT32                        Hd;
  UINT32                        TargetSize;
  UINT32                        TargetHd;
  BOOLEAN                       Found;

  TargetSize = (UINT32)GetDevicePathSize (Target);
  TargetHd   = WbpDpFindHd ((CONST wbp_u8 *)Target, TargetSize);
  if (TargetHd >= TargetSize) {
    return FALSE;
  }

  Found   = FALSE;
  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  for (Index = 0; (Index < Count) && !Found; Index++) {
    Found = DefaultSameTarget (Target, Options[Index].FilePath);
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
  if (Found) {
    return FALSE;
  }

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPartitionInfoProtocolGuid, NULL, &HandleCount, &Handles))) {
    return TRUE;
  }

  for (Index = 0; (Index < HandleCount) && !Found; Index++) {
    Path = DevicePathFromHandle (Handles[Index]);
    if (Path == NULL) {
      continue;
    }

    Size = (UINT32)GetDevicePathSize (Path);
    Hd   = WbpDpFindHd ((CONST wbp_u8 *)Path, Size);
    if (Hd < Size) {
      Found = WbpDpSameNode ((CONST wbp_u8 *)Target + TargetHd, (CONST wbp_u8 *)Path + Hd) != 0;
    }
  }

  FreePool (Handles);
  return !Found;
}

/**
  Index in Options (BootOrder order) of the first active, shown entry, or
  Count.
**/
STATIC
UINTN
DefaultFirstShown (
  IN EFI_BOOT_MANAGER_LOAD_OPTION  *Options,
  IN UINTN                         Count
  )
{
  UINTN  Index;

  for (Index = 0; Index < Count; Index++) {
    if (  ((Options[Index].Attributes & LOAD_OPTION_ACTIVE) != 0)
       && ((Options[Index].Attributes & LOAD_OPTION_HIDDEN) == 0))
    {
      break;
    }
  }

  return Index;
}

/**
  The default Options[Default] is not here: put the first active Windows of
  BootOrder that is right behind it.  Written only when it is not there yet.
**/
STATIC
VOID
DefaultPutPresentSecond (
  IN EFI_BOOT_MANAGER_LOAD_OPTION  *Options,
  IN UINTN                         Count,
  IN UINTN                         Default
  )
{
  UINTN    Index;
  BOOLEAN  Behind;

  //
  // Behind: another entry the boot order would start comes before it.  Not
  // the default itself, nor Armbian, which PlatformBm.c puts where it belongs.
  //
  Behind = FALSE;
  for (Index = 0; Index < Count; Index++) {
    if (  ((Options[Index].Attributes & LOAD_OPTION_ACTIVE) != 0)
       && ((Options[Index].Attributes & LOAD_OPTION_HIDDEN) == 0)
       && PlatformIsWindowsOption (&Options[Index]))
    {
      break;
    }

    if (  (Index != Default)
       && ((Options[Index].Attributes & LOAD_OPTION_ACTIVE) != 0)
       && !PlatformIsArmbianOnceOption (&Options[Index]))
    {
      Behind = TRUE;
    }
  }

  if (Index == Count) {
    DEBUG ((DEBUG_INFO, "%a: the default is not here, and no other Windows is\n", __func__));
    return;
  }

  if (Behind) {
    PlatformMoveBootOptionToFront (Options[Index].OptionNumber);
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: the default is not here, Boot%04x \"%s\" comes after it\n",
    __func__,
    (UINT32)Options[Index].OptionNumber,
    Options[Index].Description
    ));
}

BOOLEAN
PlatformStartLastIsOn (
  VOID
  )
{
  UINT8  Value;
  UINTN  Size;

  Size = sizeof (Value);
  return (BOOLEAN)(  !EFI_ERROR (gRT->GetVariable (START_LAST_VARIABLE, &gRK3576DxeFormSetGuid, NULL, &Size, &Value))
                  && (Size == sizeof (Value))
                  && (Value == START_LAST_ON)
                  && (DefaultMode () != WBP_DEFAULT_OFF));
}

/**
  LastStarted, while "Start Last System Again" is on, or NULL.  *Armbian: it is
  Armbian (U-Boot).
**/
STATIC
EFI_DEVICE_PATH_PROTOCOL *
DefaultLastStarted (
  OUT BOOLEAN  *Armbian
  )
{
  EFI_DEVICE_PATH_PROTOCOL      *Last;
  EFI_BOOT_MANAGER_LOAD_OPTION  Option;

  *Armbian = FALSE;
  Last     = PlatformStartLastIsOn () ? DefaultReadTarget (LAST_STARTED_VAR) : NULL;
  if (Last != NULL) {
    ZeroMem (&Option, sizeof (Option));
    Option.FilePath = Last;
    *Armbian        = PlatformIsArmbianOnceOption (&Option);
  }

  return Last;
}

BOOLEAN
PlatformStartsArmbian (
  VOID
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Last;
  BOOLEAN                   Armbian;

  Last = DefaultLastStarted (&Armbian);
  if (Last == NULL) {
    return PlatformDefaultIsArmbian ();
  }

  if (!Armbian && !BootEntryPartitionIsHere (Last)) {
    Armbian = PlatformDefaultIsArmbian ();
  }

  FreePool (Last);
  return Armbian;
}

VOID
PlatformForgetLast (
  VOID
  )
{
  gRT->SetVariable (LAST_STARTED_VAR, &gPlatformWindowsBootVarGuid, 0, 0, NULL);
}

EFI_STATUS
PlatformStoreDefault (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  return DefaultStoreTarget (DEFAULT_TARGET_VAR, Option->FilePath);
}

BOOLEAN
PlatformIsStoredDefault (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Stored;
  BOOLEAN                   Same;

  Stored = DefaultReadTarget (DEFAULT_TARGET_VAR);
  Same   = (BOOLEAN)((Stored != NULL) && DefaultSameTarget (Stored, Option->FilePath));
  if (Stored != NULL) {
    FreePool (Stored);
  }

  return Same;
}

/**
  At ReadyToBoot: remember the system that is about to start, when it is one
  the list shows and not the one remembered.
**/
STATIC
VOID
DefaultNoteStarted (
  VOID
  )
{
  EFI_STATUS                    Status;
  UINT16                        *Current;
  UINTN                         Size;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         Index;
  EFI_DEVICE_PATH_PROTOCOL      *Last;
  BOOLEAN                       Armbian;
  BOOLEAN                       IsArmbian;

  if (!PlatformStartLastIsOn ()) {
    return;
  }

  GetEfiGlobalVariable2 (L"BootCurrent", (VOID **)&Current, &Size);
  if (Current == NULL) {
    return;
  }

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  for (Index = 0; (Index < Count) && ((Size != sizeof (UINT16)) || (Options[Index].OptionNumber != *Current)); Index++) {
  }

  if (Index < Count) {
    IsArmbian = PlatformIsArmbianOnceOption (&Options[Index]);
    Last      = DefaultLastStarted (&Armbian);
    if (  (IsArmbian || PlatformIsWindowsOption (&Options[Index]))
       && ((Last == NULL) || (IsArmbian ? !Armbian : !DefaultSameTarget (Last, Options[Index].FilePath))))
    {
      Status = DefaultStoreTarget (LAST_STARTED_VAR, Options[Index].FilePath);
      DEBUG ((DEBUG_INFO, "%a: \"%s\" is the last system now: %r\n", __func__, Options[Index].Description, Status));
    }

    if (Last != NULL) {
      FreePool (Last);
    }
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
  FreePool (Current);
}

VOID
PlatformApplyDefaultBootEntry (
  VOID
  )
{
  EFI_STATUS                    Status;
  UINT8                         Mode;
  UINT8                         Kind[DEFAULT_MAX_ESPS];
  UINT32                        Seen[DEFAULT_MAX_ESPS];
  UINTN                         EspCount;
  UINT32                        Pick;
  EFI_DEVICE_PATH_PROTOCOL      *Stored;
  EFI_DEVICE_PATH_PROTOCOL      *Target;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         Index;
  UINT16                        *BootOrder;
  UINT16                        *BootNext;
  UINTN                         Size;
  CHAR16                        *Text;
  EFI_DEVICE_PATH_PROTOCOL      *Last;
  BOOLEAN                       Armbian;

  Mode = DefaultMode ();
  if (Mode == WBP_DEFAULT_OFF) {
    DEBUG ((DEBUG_INFO, "%a: off, BootOrder left as it is\n", __func__));
    return;
  }

  Stored = NULL;
  if ((Mode == WBP_DEFAULT_REMEMBERED) || (Mode == WBP_DEFAULT_ARMBIAN)) {
    Stored = DefaultReadTarget (DEFAULT_TARGET_VAR);
    if ((Stored != NULL) && DefaultTargetIsGone (Stored)) {
      //
      // Left over from a Windows that is gone: forget it, once, and take
      // the boot order's Windows as on the first boot.
      //
      Status = gRT->SetVariable (DEFAULT_TARGET_VAR, &gPlatformWindowsBootVarGuid, 0, 0, NULL);
      Text   = ConvertDevicePathToText (Stored, FALSE, FALSE);
      DEBUG ((
        DEBUG_INFO,
        "%a: remembered entry %s has no boot option and its partition is gone, forgotten: %r\n",
        __func__,
        (Text != NULL) ? Text : L"?",
        Status
        ));
      if (Text != NULL) {
        FreePool (Text);
      }

      FreePool (Stored);
      Stored = NULL;
    }

    if (Stored == NULL) {
      Stored = DefaultAdoptBootOrder ();
    }
  }

  EspCount = PlatformWindowsFound (Kind, Seen, DEFAULT_MAX_ESPS);
  Pick     = WbpPickDefault (Mode, Stored != NULL, Kind, Seen, (wbp_u32)EspCount);
  if (Pick == WBP_PICK_TARGET) {
    Target = Stored;
    Stored = NULL;
  } else {
    Target = (Pick != WBP_PICK_NONE) ? PlatformWindowsTarget (Pick) : NULL;
  }

  if (Stored != NULL) {
    FreePool (Stored);
  }

  //
  // The Windows that ran last instead, while it is there.  Armbian that ran
  // last is put in front by PlatformBm.c (PlatformStartsArmbian).
  //
  Last = DefaultLastStarted (&Armbian);
  if ((Last != NULL) && !Armbian && BootEntryPartitionIsHere (Last)) {
    DEBUG ((DEBUG_INFO, "%a: the system that ran last instead of the default\n", __func__));
    if (Target != NULL) {
      FreePool (Target);
    }

    Target = Last;
    Last   = NULL;
  }

  if (Last != NULL) {
    FreePool (Last);
  }

  if (Target == NULL) {
    DEBUG ((DEBUG_INFO, "%a: no %a on this boot, BootOrder left as it is\n", __func__, DefaultModeName (Mode, FALSE)));
    return;
  }

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  for (Index = 0; Index < Count; Index++) {
    if (DefaultSameTarget (Target, Options[Index].FilePath)) {
      break;
    }
  }

  if (Index == Count) {
    Text = ConvertDevicePathToText (Target, FALSE, FALSE);
    DEBUG ((
      DEBUG_INFO,
      "%a: %a %s has no boot option, BootOrder left as it is\n",
      __func__,
      DefaultModeName (Mode, Pick == WBP_PICK_TARGET),
      (Text != NULL) ? Text : L"?"
      ));
    if (Text != NULL) {
      FreePool (Text);
    }
  } else {
    if (!BootEntryPartitionIsHere (Target)) {
      DefaultPutPresentSecond (Options, Count, Index);
    }

    GetEfiGlobalVariable2 (EFI_BOOT_ORDER_VARIABLE_NAME, (VOID **)&BootOrder, &Size);
    if ((BootOrder != NULL) && (Size >= sizeof (UINT16)) && (BootOrder[0] == Options[Index].OptionNumber)) {
      DEBUG ((
        DEBUG_INFO,
        "%a: default Boot%04x \"%s\" (%a) is first\n",
        __func__,
        (UINT32)Options[Index].OptionNumber,
        Options[Index].Description,
        DefaultModeName (Mode, Pick == WBP_PICK_TARGET)
        ));
    } else {
      PlatformMoveBootOptionToFront (Options[Index].OptionNumber);
      DEBUG ((
        DEBUG_INFO,
        "%a: default Boot%04x \"%s\" (%a) moved to the front of BootOrder\n",
        __func__,
        (UINT32)Options[Index].OptionNumber,
        Options[Index].Description,
        DefaultModeName (Mode, Pick == WBP_PICK_TARGET)
        ));
    }

    if (BootOrder != NULL) {
      FreePool (BootOrder);
    }
  }

  GetEfiGlobalVariable2 (EFI_BOOT_NEXT_VARIABLE_NAME, (VOID **)&BootNext, &Size);
  if (BootNext != NULL) {
    if (Size == sizeof (UINT16)) {
      DEBUG ((DEBUG_INFO, "%a: BootNext Boot%04x boots once first\n", __func__, (UINT32)*BootNext));
    }

    FreePool (BootNext);
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
  FreePool (Target);
}

/**
  Called at ReadyToBoot and at a reset before the OS: see the file header.
**/
STATIC
VOID
DefaultCheckFirst (
  IN CONST CHAR8  *When
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         First;
  UINT8                         Mode;

  if (mOsStarted || (mFirstAtConsole == NULL)) {
    return;
  }

  Mode = DefaultMode ();
  if (Mode == WBP_DEFAULT_OFF) {
    return;
  }

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  First   = DefaultFirstShown (Options, Count);
  if ((First == Count) || DefaultSameTarget (mFirstAtConsole, Options[First].FilePath)) {
    EfiBootManagerFreeLoadOptions (Options, Count);
    return;
  }

  if (PlatformStartLastIsOn ()) {
    PlatformForgetLast ();
  }

  Status = DefaultStoreTarget (DEFAULT_TARGET_VAR, Options[First].FilePath);
  if (!EFI_ERROR (Status) && (Mode != WBP_DEFAULT_REMEMBERED)) {
    Status = PcdSet8S (PcdDefaultBootOs, WBP_DEFAULT_REMEMBERED);
  }

  DEBUG ((
    DEBUG_INFO,
    "PlatformWatchDefaultBootEntry: Boot%04x \"%s\" was put first before %a: it is the default now: %r\n",
    (UINT32)Options[First].OptionNumber,
    Options[First].Description,
    When,
    Status
    ));

  FreePool (mFirstAtConsole);
  mFirstAtConsole = DuplicateDevicePath (Options[First].FilePath);
  EfiBootManagerFreeLoadOptions (Options, Count);
}

STATIC
VOID
EFIAPI
DefaultOnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  DefaultCheckFirst ("booting");
  DefaultNoteStarted ();
}

STATIC
VOID
EFIAPI
DefaultOnExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mOsStarted = TRUE;
}

STATIC
VOID
EFIAPI
DefaultOnReset (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  //
  // Also called for an OS's reset, at runtime: mOsStarted is set then.
  //
  DefaultCheckFirst ("a reset");
}

VOID
PlatformWatchDefaultBootEntry (
  VOID
  )
{
  EFI_STATUS                       Status;
  EFI_BOOT_MANAGER_LOAD_OPTION     *Options;
  UINTN                            Count;
  UINTN                            First;
  EFI_EVENT                        Event;
  EFI_RESET_NOTIFICATION_PROTOCOL  *ResetNotify;

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  First   = DefaultFirstShown (Options, Count);
  if (mFirstAtConsole != NULL) {
    FreePool (mFirstAtConsole);
    mFirstAtConsole = NULL;
  }

  if (First < Count) {
    mFirstAtConsole = DuplicateDevicePath (Options[First].FilePath);
  }

  EfiBootManagerFreeLoadOptions (Options, Count);

  if (mWatching) {
    return;
  }

  mWatching = TRUE;
  EfiCreateEventReadyToBootEx (TPL_CALLBACK, DefaultOnReadyToBoot, NULL, &Event);
  gBS->CreateEventEx (
         EVT_NOTIFY_SIGNAL,
         TPL_CALLBACK,
         DefaultOnExitBootServices,
         NULL,
         &gEfiEventExitBootServicesGuid,
         &Event
         );

  //
  // The filter list is called before the reset notifications, among them
  // RkFvbDxe's, which writes the variable store to the eMMC.
  //
  Status = gBS->LocateProtocol (&gEdkiiPlatformSpecificResetFilterProtocolGuid, NULL, (VOID **)&ResetNotify);
  if (!EFI_ERROR (Status)) {
    ResetNotify->RegisterResetNotify (ResetNotify, DefaultOnReset);
  }
}

BOOLEAN
PlatformDefaultIsArmbian (
  VOID
  )
{
  return DefaultMode () == WBP_DEFAULT_ARMBIAN;
}

UINTN
PlatformWindowsOptionEsp (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  UINT8                     Kind[DEFAULT_MAX_ESPS];
  UINT32                    Seen[DEFAULT_MAX_ESPS];
  UINTN                     EspCount;
  UINTN                     Index;
  EFI_DEVICE_PATH_PROTOCOL  *Target;
  BOOLEAN                   Match;

  Match    = FALSE;
  EspCount = PlatformWindowsFound (Kind, Seen, DEFAULT_MAX_ESPS);
  for (Index = 0; Index < EspCount; Index++) {
    Target = PlatformWindowsTarget (Index);
    if (Target != NULL) {
      Match = DefaultSameTarget (Target, Option->FilePath);
      FreePool (Target);
      if (Match) {
        return Index;
      }
    }
  }

  return MAX_UINTN;
}

BOOLEAN
PlatformIsWindowsOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  return PlatformWindowsOptionEsp (Option) != MAX_UINTN;
}
