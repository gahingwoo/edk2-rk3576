/** @file
 *
 *  The system picker: which system to start, asked on the screen when
 *  there is more than one.
 *
 *  The systems are the Windows boot options PlatformSyncWindowsBootOptions
 *  found this boot ("Windows 11 (NVMe)" ...) and one "Armbian (U-Boot)" for
 *  each drive that has one, in BootOrder order (PlatformListSystems).  With two or more,
 *  at the end of AfterConsole, the picker lists them for OsPickerTimeout
 *  seconds (Setup: Boot Settings, BootSettings.c; Boot Style "quick start",
 *  timeout read through PcdOsPickerTimeout, default 5), with the default
 *  highlighted: the first entry of BootOrder, which DefaultBoot.c and
 *  "Default System" put there.  Boot Style "normal boot", or a timeout of 0
 *  stored by an older firmware, turns it off.
 *
 *  After the systems and a gap come the other entries: the default Windows
 *  without its graphics driver (below), "Setup", which opens the front page,
 *  and in a firmware with USB disk mode "Connect this board's disks to a
 *  computer (USB)", also on F3 (UsbDiskAuto.c): it opens that mode's pages,
 *  and the list is back when they are left.  It is never the default, and
 *  the countdown never starts it.
 *
 *  An entry that opens a list or a menu instead of starting something has an
 *  arrow at the right: the graphics driver with two Windows, Setup, USB disk
 *  mode.
 *
 *  How it looks, and the keys, touches and clicks, are SystemListLib's
 *  (edk2-extras): on a screen glyphs of a size that suits it and the boot
 *  logo above the list, on a serial console plain text.
 *
 *    - Up/Down (a drag on the touch screen) move, Enter starts the
 *      highlighted entry, 1 to 9 start that one; a tap or a click on an
 *      entry starts it;
 *    - Esc (two fingers), F2, F1, F4 and F9 leave the picker: the boot
 *      manager then does what the key does there (Setup, Shell, MaskROM,
 *      Reset All Settings);
 *    - a key, a finger or the mouse stops the countdown; at its end the
 *      default starts.
 *
 *  When what the boot order starts is none of the systems (a Linux on a USB
 *  stick), it is one more entry, the default, under the name of its boot
 *  option.  It is left to the boot manager, as without the picker.
 *
 *  When a system is chosen the list goes and the logo is drawn where it is
 *  without a list, the place the BGRT names, so that the OS loader finds it
 *  on the screen.
 *
 *  It takes the place of the countdown: what it starts is started from
 *  here.  A choice does not change the default (BootOrder is not touched),
 *  so the next boot offers the default again.  A choice that does not start
 *  gives one sentence that says so, and the list again, without a countdown.
 *  When the default the countdown started comes back, or an application that
 *  returns without an error, the boot manager goes on as it would have
 *  without the picker.
 *
 *  When the partition the boot order starts with is not here (its drive is
 *  unplugged, or slow), the default is what the boot order starts then.  The
 *  first one is looked for once more at the end of the countdown.
 *
 *  Among the other entries, when one of the systems is a Windows and "Windows
 *  graphics driver" is on: that Windows (the default, else the first one) "no
 *  graphics driver, once".  It hides the GPU from Windows for this start
 *  only (PcdAcpiGpuHideOnce), for a graphics driver that hangs Windows.  With
 *  two Windows or more the entry is "Windows" and opens a second list of them,
 *  so that the first one stays short; the keys do the same there.
 *
 *  Not shown when BootNext is set (an OS's "restart to", or a tool that
 *  boots something once), when OsIndications asks for setup, or when a
 *  setup or boot hotkey was typed before it appeared.
 *
 *  Nor while an OS installation runs (WbpSetupRuns, WindowsBootPlan.h): a
 *  FAT volume holds \EFI\Rockchip\os-setup-pending (put on the new Windows
 *  ESP by an installer, Maskrom Studio, until SetupComplete.cmd takes it
 *  away), or the boot order starts a medium with \sources\boot.wim (a
 *  Windows installer or WinPE).  Then the boot order is followed unasked,
 *  and a line above the boot prompt says why there is no list
 *  (PlatformPickerNotice).
 *
 *  boot.wim on any other medium, an installer card left in the slot, is one
 *  more entry of the list, "Windows installer (SD)", never the default.  It
 *  still keeps Armbian from being started as the default (PlatformBm.c):
 *  the restarts of a Windows setup started from the user's own stick have
 *  to reach Windows.
 *
 *  Language: the picker's own texts (title, "default", the hints, the
 *  countdown) come from PlatformBmStrings.uni through HiiGetString (), in
 *  the language set in Setup ("Select Language", the PlatformLang
 *  variable), as the setup menus and the boot prompt under the logo:
 *  zh-Hans gives Simplified Chinese, anything else English.  The CJK
 *  glyphs are ZhHansFontDxe's (scripts/gen-zh-hans-font.py, GNU Unifont).
 *  The system names are the boot option descriptions, shown as they are.
 *
 *  Chinese needs a screen: with no graphics console among the text
 *  outputs (a serial console alone), the picker speaks English.  When
 *  there is a screen, the serial console gets the same text: TerminalDxe
 *  (TTYTERM) sends it as UTF-8 and drops the \wide / \narrow markers.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Guid/BootSettingsFormSet.h>
#include <Guid/GlobalVariable.h>
#include <Library/BaseLib.h>
#include <Library/BootEntryLib.h>
#include <Library/BootLogoLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/SystemListLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextOut.h>

#include <VarStoreData.h>

#include "PlatformBm.h"
#include "ProjectLink.h"
#include "WindowsBootPlan.h"

STATIC_ASSERT (SCAN_UP == WBP_SCAN_UP, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_DOWN == WBP_SCAN_DOWN, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_RIGHT == WBP_SCAN_RIGHT, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_LEFT == WBP_SCAN_LEFT, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_F1 == WBP_SCAN_F1, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_F2 == WBP_SCAN_F2, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_F4 == WBP_SCAN_F4, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_F9 == WBP_SCAN_F9, "WindowsBootPlan.h scan codes");
STATIC_ASSERT (SCAN_ESC == WBP_SCAN_ESC, "WindowsBootPlan.h scan codes");

#define PICKER_MAX_SYSTEMS  9
#define OS_SETUP_PENDING    L"\\EFI\\Rockchip\\os-setup-pending"
#define OS_SETUP_WIM        L"\\sources\\boot.wim"
#define PICKER_NO_DEFAULT   MAX_UINTN

typedef struct {
  EFI_BOOT_MANAGER_LOAD_OPTION    *Option;    // in the Options array
  CONST CHAR16                    *Name;      // PlatformListSystems
  CONST CHAR16                    *Detail;    // or NULL
  BOOLEAN                         NoGpu;      // hide the GPU from it
} PICKER_SYSTEM;

#define PICKER_LINE_SIZE    256 // CHAR16s, markers included

//
// The picker's texts, in the order of mTextIds.  The English here is used
// when the strings cannot be read from the HII database, and must match
// the en-US strings of PlatformBmStrings.uni.
//
typedef enum {
  PickerTitle,
  PickerDefault,
  PickerHint,
  PickerStarting,        // %s the system, %u the seconds
  PickerStartingDefault, // the same without a long name
  PickerGoingOn,         // %u the seconds
  PickerSetup,
  PickerUsbDisk,
  PickerUsbDiskShort,    // on a narrow screen
  PickerNoGpu,           // behind the name of a Windows
  PickerNoGpuShort,
  PickerNoGpuWhich,      // the title of the list of them
  PickerToList,          // its last entry
  PickerAway,            // %s the default Armbian
  PickerGone,            // %s the system
  PickerFailed,          // %s the system
  PickerBack,
  PickerTextCount
} PICKER_TEXT;

STATIC CONST EFI_STRING_ID  mTextIds[PickerTextCount] = {
  STRING_TOKEN (STR_PICKER_TITLE),
  STRING_TOKEN (STR_PICKER_DEFAULT),
  STRING_TOKEN (STR_PICKER_HINT),
  STRING_TOKEN (STR_PICKER_STARTING),
  STRING_TOKEN (STR_PICKER_STARTING_DEFAULT),
  STRING_TOKEN (STR_PICKER_GOING_ON),
  STRING_TOKEN (STR_PICKER_SETUP),
  STRING_TOKEN (STR_PICKER_USB_DISK),
  STRING_TOKEN (STR_PICKER_USB_DISK_SHORT),
  STRING_TOKEN (STR_PICKER_NO_GPU),
  STRING_TOKEN (STR_PICKER_NO_GPU_SHORT),
  STRING_TOKEN (STR_PICKER_NO_GPU_WHICH),
  STRING_TOKEN (STR_PICKER_TO_LIST),
  STRING_TOKEN (STR_PICKER_AWAY),
  STRING_TOKEN (STR_PICKER_GONE),
  STRING_TOKEN (STR_PICKER_FAILED),
  STRING_TOKEN (STR_PICKER_BACK),
};

STATIC CONST CHAR16  *mEnglish[PickerTextCount] = {
  L"Choose the system to start",
  L"default",
  L"\x2191\x2193 Choose    Enter Start    Esc Setup",
  L"%s starts in %u s",
  L"The default starts in %u s",
  L"Setup opens in %u s",
  L"Setup",
  L"Connect this board's disks to a computer (USB)",
  L"Connect disks to a computer",
  L"no graphics driver, once",
  L"no graphics driver",
  L"Start Windows once without the graphics driver",
  L"Back to the list",
  L"The default is not here: %s",
  L"%s cannot start: it is not on any connected drive.",
  L"%s did not start.",
  L"Press any key to go back to the list.",
};

STATIC CHAR16  *mText[PickerTextCount];

//
// A longer name is left out of the countdown, which a narrow screen would
// cut before the seconds.
//
#define PICKER_COUNTDOWN_NAME  34

//
// What an entry of the list does.
//
typedef enum {
  PickerDoStart,        // System
  PickerDoGoOn,         // leave the rest to the boot manager
  PickerDoSetup,
  PickerDoUsbDisk,
  PickerDoNoGpu,        // ask for which Windows
  PickerDoBack          // to the first list
} PICKER_ACTION;

#define PICKER_MAX_ENTRIES  (PICKER_MAX_SYSTEMS + 4)

STATIC_ASSERT (PICKER_MAX_ENTRIES <= SYSTEM_LIST_MAX, "SystemListLib.h entries");

typedef struct {
  SYSTEM_LIST_ITEM    Items[PICKER_MAX_ENTRIES];
  PICKER_ACTION       Action[PICKER_MAX_ENTRIES];
  UINTN               System[PICKER_MAX_ENTRIES];   // of Systems, for PickerDoStart
  UINTN               Count;
} PICKER_ENTRIES;

//
// UefiBootManagerLib's hotkey event (BmHotkey.c), in this same module
// (BdsDxe).  Enter is the boot manager's continue key: picking an action
// with it signals the event, and BdsWait would then skip the countdown.
//
extern EFI_EVENT  mBmHotkeyTriggered;

//
// What the FAT volumes hold, looked at once per boot, the first time it is
// asked (after the disks are connected).
//
#define SETUP_MAX_VOLUMES  32

typedef struct {
  EFI_HANDLE                  Handle;
  EFI_DEVICE_PATH_PROTOCOL    *Path;
  UINTN                       DiskSize;   // bytes of Path that name the disk
  BOOLEAN                     Marker;     // OS_SETUP_PENDING
  BOOLEAN                     Wim;        // OS_SETUP_WIM
  BOOLEAN                     Loader;     // the removable media loader
} SETUP_VOLUME;

STATIC SETUP_VOLUME  mVolumes[SETUP_MAX_VOLUMES];
STATIC UINTN         mVolumeCount;
STATIC UINTN         mWimCount;
STATIC BOOLEAN       mMarker;
STATIC UINT32        mSetup = WBP_SETUP_NONE;   // why the list was not shown
STATIC CONST CHAR16  *mSetupKind;               // the installer to take out: "SD", "USB", or NULL

STATIC
BOOLEAN
SetupHasFile (
  IN EFI_HANDLE    Volume,
  IN CONST CHAR16  *Path
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  BOOLEAN                          Found;

  if (  EFI_ERROR (gBS->HandleProtocol (Volume, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))
     || EFI_ERROR (Fs->OpenVolume (Fs, &Root)))
  {
    return FALSE;
  }

  Found = (BOOLEAN)!EFI_ERROR (Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0));
  if (Found) {
    File->Close (File);
  }

  Root->Close (Root);
  return Found;
}

STATIC
VOID
SetupScan (
  VOID
  )
{
  STATIC BOOLEAN            Known;
  EFI_HANDLE                *Handles;
  UINTN                     HandleCount;
  UINTN                     Index;
  UINT32                    Size;
  UINT32                    Hd;
  SETUP_VOLUME              *Volume;
  CHAR16                    *Text;

  if (Known) {
    return;
  }

  Known = TRUE;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &HandleCount, &Handles))) {
    return;
  }

  for (Index = 0; (Index < HandleCount) && (mVolumeCount < SETUP_MAX_VOLUMES); Index++) {
    Volume       = &mVolumes[mVolumeCount];
    Volume->Path = DevicePathFromHandle (Handles[Index]);
    if (Volume->Path == NULL) {
      continue;
    }

    Size             = (UINT32)GetDevicePathSize (Volume->Path);
    Hd               = WbpDpFindHd ((CONST wbp_u8 *)Volume->Path, Size);
    Volume->DiskSize = (Hd < Size) ? Hd : Size - END_DEVICE_PATH_LENGTH;
    Volume->Handle   = Handles[Index];
    Volume->Marker   = SetupHasFile (Handles[Index], OS_SETUP_PENDING);
    Volume->Wim      = SetupHasFile (Handles[Index], OS_SETUP_WIM);
    Volume->Loader   = SetupHasFile (Handles[Index], EFI_REMOVABLE_MEDIA_FILE_NAME);
    mVolumeCount++;

    if (Volume->Marker || Volume->Wim) {
      mMarker    = (BOOLEAN)(mMarker || Volume->Marker);
      mWimCount += Volume->Wim ? 1 : 0;
      Text       = ConvertDevicePathToText (Volume->Path, FALSE, FALSE);
      DEBUG ((DEBUG_INFO, "%a: %s on %s\n", __func__, Volume->Marker ? OS_SETUP_PENDING : OS_SETUP_WIM, (Text != NULL) ? Text : L"?"));
      if (Text != NULL) {
        FreePool (Text);
      }
    }
  }

  FreePool (Handles);
}

STATIC
BOOLEAN
SetupSameDisk (
  IN CONST SETUP_VOLUME  *A,
  IN CONST SETUP_VOLUME  *B
  )
{
  return (BOOLEAN)(  (A->DiskSize == B->DiskSize)
                  && (CompareMem (A->Path, B->Path, A->DiskSize) == 0));
}

/**
  Does Volume hold what the rest of an option's path, after the partition or
  the disk, asks for: a file, or nothing, which is the removable media
  loader?
**/
STATIC
BOOLEAN
SetupHasRest (
  IN CONST SETUP_VOLUME        *Volume,
  IN EFI_DEVICE_PATH_PROTOCOL  *Rest
  )
{
  CHAR16   *Path;
  UINTN    Size;
  BOOLEAN  Found;

  if (IsDevicePathEnd (Rest)) {
    return Volume->Loader;
  }

  if ((DevicePathType (Rest) != MEDIA_DEVICE_PATH) || (DevicePathSubType (Rest) != MEDIA_FILEPATH_DP)) {
    return FALSE;
  }

  //
  // A copy: the text may be unaligned, and need not end in the node.
  //
  Size = DevicePathNodeLength (Rest) - sizeof (EFI_DEVICE_PATH_PROTOCOL);
  Path = AllocateZeroPool (Size + sizeof (CHAR16));
  if (Path == NULL) {
    return FALSE;
  }

  CopyMem (Path, ((FILEPATH_DEVICE_PATH *)Rest)->PathName, Size);
  Found = SetupHasFile (Volume->Handle, Path);
  FreePool (Path);
  return Found;
}

/**
  The volume Option would start something from, or NULL.
**/
STATIC
CONST SETUP_VOLUME *
SetupOptionVolume (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Path;
  CONST SETUP_VOLUME        *Volume;
  UINTN                     Size;
  UINTN                     Index;
  UINTN                     VolumeSize;

  Path = Option->FilePath;
  if ((Path == NULL) || IsDevicePathEnd (Path)) {
    return NULL;
  }

  Size = GetDevicePathSize (Path) - END_DEVICE_PATH_LENGTH;
  for (Index = 0; Index < mVolumeCount; Index++) {
    Volume     = &mVolumes[Index];
    VolumeSize = GetDevicePathSize (Volume->Path) - END_DEVICE_PATH_LENGTH;

    if ((DevicePathType (Path) == MEDIA_DEVICE_PATH) && (DevicePathSubType (Path) == MEDIA_HARDDRIVE_DP)) {
      //
      // HD(...)/file, wherever the disk is
      //
      if (  (VolumeSize > Volume->DiskSize)
         && WbpDpSameNode ((CONST wbp_u8 *)Path, (CONST wbp_u8 *)Volume->Path + Volume->DiskSize)
         && SetupHasRest (Volume, NextDevicePathNode (Path)))
      {
        return Volume;
      }
    } else if ((Size <= VolumeSize) && (CompareMem (Path, Volume->Path, Size) == 0)) {
      //
      // The whole disk, or a partition: the boot manager looks for the
      // removable media loader on it
      //
      if (Volume->Loader) {
        return Volume;
      }
    } else if ((Size > VolumeSize) && (CompareMem (Path, Volume->Path, VolumeSize) == 0)) {
      if (SetupHasRest (Volume, (EFI_DEVICE_PATH_PROTOCOL *)((UINT8 *)Path + VolumeSize))) {
        return Volume;
      }
    }
  }

  return NULL;
}

/**
  WbpSetupRuns () for this boot order (WBP_SETUP_*).  *Kind is the kind of
  medium the installer is on when it is one to take out, else NULL: an
  installer Maskrom Studio put on the eMMC, or a Windows next to it.
**/
STATIC
UINT32
SetupRuns (
  IN  EFI_BOOT_MANAGER_LOAD_OPTION  *Options,
  IN  UINTN                         Count,
  OUT CONST CHAR16                  **Kind
  )
{
  UINT8               *Where;
  CONST SETUP_VOLUME  *Volume;
  UINTN               Index;
  UINTN               Each;
  UINT32              Answer;

  *Kind = NULL;
  SetupScan ();
  if (mMarker || (mWimCount == 0)) {
    return WbpSetupRuns (mMarker, (wbp_u32)mWimCount, NULL, 0);
  }

  Where = AllocateZeroPool (Count + 1);       // all WBP_WHERE_NOWHERE
  if (Where == NULL) {
    return WBP_SETUP_MEDIUM;
  }

  for (Index = 0; Index < Count; Index++) {
    if (  ((Options[Index].Attributes & LOAD_OPTION_ACTIVE) == 0)
       || ((Options[Index].Attributes & LOAD_OPTION_HIDDEN) != 0)
       || PlatformIsArmbianOnceOption (&Options[Index]))
    {
      continue;
    }

    Volume = SetupOptionVolume (&Options[Index]);
    if (Volume == NULL) {
      continue;
    }

    Where[Index] = WBP_WHERE_OTHER;
    for (Each = 0; Each < mVolumeCount; Each++) {
      if (mVolumes[Each].Wim && SetupSameDisk (&mVolumes[Each], Volume)) {
        Where[Index] = WBP_WHERE_MEDIUM;
        if (  Volume->Wim
           && (  (StrCmp (PlatformDiskKind (Volume->Path), L"SD") == 0)
              || (StrCmp (PlatformDiskKind (Volume->Path), L"USB") == 0)))
        {
          *Kind = PlatformDiskKind (Volume->Path);
        }

        break;
      }
    }

    break;                                    // the first one decides
  }

  Answer = WbpSetupRuns (mMarker, (wbp_u32)mWimCount, Where, (wbp_u32)Count);
  FreePool (Where);
  return Answer;
}

BOOLEAN
PlatformOsSetupPending (
  VOID
  )
{
  SetupScan ();
  return (BOOLEAN)(WbpHoldArmbian (mMarker, (wbp_u32)mWimCount) != 0);
}

/**
  Installer media that can be started, as entries after the systems: the
  boot option is made here, because the boot manager has none for a card or
  stick it has not seen before.  A disk a listed system is on is left out:
  what its loader starts is that system.

  @return  How many were added to Systems, which has Max places in all.
**/
STATIC
UINTN
PickerAddInstallers (
  IN OUT PICKER_SYSTEM                 *Systems,
  IN     UINTN                         SystemCount,
  IN     UINTN                         Max,
  OUT    EFI_BOOT_MANAGER_LOAD_OPTION  *Installers
  )
{
  CONST SETUP_VOLUME  *Volume;
  UINTN               Added;
  UINTN               Index;
  UINTN               Each;
  CHAR16              Name[48];

  SetupScan ();
  Added = 0;
  for (Index = 0; (Index < mVolumeCount) && (SystemCount + Added < Max); Index++) {
    if (!mVolumes[Index].Wim || !mVolumes[Index].Loader) {
      continue;
    }

    for (Each = 0; Each < SystemCount; Each++) {
      Volume = SetupOptionVolume (Systems[Each].Option);
      if ((Volume != NULL) && SetupSameDisk (Volume, &mVolumes[Index])) {
        break;
      }
    }

    if (Each < SystemCount) {
      continue;
    }

    UnicodeSPrint (Name, sizeof (Name), L"Windows installer (%s)", PlatformDiskKind (mVolumes[Index].Path));
    if (EFI_ERROR (EfiBootManagerInitializeLoadOption (
                     &Installers[Added],
                     LoadOptionNumberUnassigned,
                     LoadOptionTypeBoot,
                     LOAD_OPTION_ACTIVE,
                     Name,
                     mVolumes[Index].Path,
                     NULL,
                     0
                     )))
    {
      continue;
    }

    Systems[SystemCount + Added].Option = &Installers[Added];
    Systems[SystemCount + Added].Name   = Installers[Added].Description;
    Systems[SystemCount + Added].Detail = NULL;
    Systems[SystemCount + Added].NoGpu  = FALSE;
    Added++;
  }

  return Added;
}

/**
  The options PickerAddInstallers made, and the ones from the variables.
**/
STATIC
VOID
PickerFreeOptions (
  IN EFI_BOOT_MANAGER_LOAD_OPTION  *Options,
  IN UINTN                         Count,
  IN EFI_BOOT_MANAGER_LOAD_OPTION  *Installers,
  IN UINTN                         InstallerCount
  )
{
  EfiBootManagerFreeLoadOptions (Options, Count);
  while (InstallerCount != 0) {
    EfiBootManagerFreeLoadOption (&Installers[--InstallerCount]);
  }
}

CHAR16 *
PlatformPickerNotice (
  VOID
  )
{
  EFI_HII_HANDLE  HiiHandle;
  CHAR16          *Format;
  CHAR16          *Text;
  CONST CHAR16    *Away;

  HiiHandle = PlatformBmStrings ();
  if (HiiHandle == NULL) {
    return NULL;
  }

  if (mSetup == WBP_SETUP_NONE) {
    //
    // The default is an Armbian whose drive is not here: what starts now is
    // something else.
    //
    Away = PlatformArmbianAwayName (NULL);
    if (Away == NULL) {
      return NULL;
    }

    Format = HiiGetString (HiiHandle, STRING_TOKEN (STR_PICKER_GONE), NULL);
    if (Format == NULL) {
      return NULL;
    }

    Text = CatSPrint (NULL, Format, Away);
    FreePool (Format);
    return Text;
  }

  Format = HiiGetString (
             HiiHandle,
             (mSetupKind == NULL) ? STRING_TOKEN (STR_PICKER_SETUP_RUNS) : STRING_TOKEN (STR_PICKER_INSTALLER),
             NULL
             );
  if (Format == NULL) {
    return NULL;
  }

  Text = CatSPrint (NULL, Format, (mSetupKind != NULL) ? mSetupKind : L"");
  FreePool (Format);
  return Text;
}

/**
  The timeout setting, with a value out of range read as the default.
**/
STATIC
UINTN
PickerTimeout (
  VOID
  )
{
  UINT8  Timeout;

  Timeout = PcdGet8 (PcdOsPickerTimeout);
  if (Timeout > WBP_PICKER_TIMEOUT_MAX) {
    Timeout = FixedPcdGet8 (PcdOsPickerTimeoutDefault);
  }

  return Timeout;
}

STATIC
BOOLEAN
PickerHasBootNext (
  VOID
  )
{
  UINT16  *BootNext;
  UINTN   Size;

  GetEfiGlobalVariable2 (EFI_BOOT_NEXT_VARIABLE_NAME, (VOID **)&BootNext, &Size);
  if (BootNext == NULL) {
    return FALSE;
  }

  FreePool (BootNext);
  return (BOOLEAN)(Size == sizeof (UINT16));
}

STATIC
BOOLEAN
PickerToFirmwareUi (
  VOID
  )
{
  UINT64  *OsIndications;
  UINTN   Size;
  BOOLEAN ToUi;

  GetEfiGlobalVariable2 (EFI_OS_INDICATIONS_VARIABLE_NAME, (VOID **)&OsIndications, &Size);
  if (OsIndications == NULL) {
    return FALSE;
  }

  ToUi = (BOOLEAN)((Size == sizeof (UINT64)) && ((*OsIndications & EFI_OS_INDICATIONS_BOOT_TO_FW_UI) != 0));
  FreePool (OsIndications);
  return ToUi;
}

/**
  Read and drop the keys typed so far.  TRUE if one of them was a key that
  leaves the picker: the boot manager's hotkey service has seen it already
  and acts on it after the picker.
**/
STATIC
BOOLEAN
PickerFlushKeys (
  VOID
  )
{
  EFI_INPUT_KEY  Key;
  UINT32         Number;
  BOOLEAN        Hotkey;

  Hotkey = FALSE;
  while (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
    if (WbpPickerKey (Key.ScanCode, Key.UnicodeChar, 0, &Number) == WBP_KEY_LEAVE) {
      Hotkey = TRUE;
    }
  }

  return Hotkey;
}

/**
  The first active, shown option of Options, which the boot manager would
  start: its index, or Count.
**/
STATIC
UINTN
PickerFirstInOrder (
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
  Is one of the text outputs a graphics console, the one that can draw the
  CJK glyphs?  GraphicsConsoleDxe puts its text output on the handle of the
  GOP it draws on; the console splitter's own handle has both too and is
  left out.
**/
STATIC
BOOLEAN
PickerHasScreen (
  VOID
  )
{
  EFI_HANDLE  *Handles;
  UINTN       Count;
  UINTN       Index;
  VOID        *Interface;
  BOOLEAN     Found;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiGraphicsOutputProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }

  Found = FALSE;
  for (Index = 0; (Index < Count) && !Found; Index++) {
    if (  (Handles[Index] != gST->ConsoleOutHandle)
       && !EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiSimpleTextOutProtocolGuid, &Interface)))
    {
      Found = TRUE;
    }
  }

  FreePool (Handles);
  return Found;
}

/**
  Read the picker's texts into mText: in the platform language when there
  is a screen to draw them on, in English otherwise.  What cannot be read
  stays NULL and PickerText () gives the English literal.
**/
STATIC
VOID
PickerLoadTexts (
  VOID
  )
{
  EFI_HII_HANDLE  HiiHandle;
  CONST CHAR8     *Language;
  UINTN           Index;

  HiiHandle = PlatformBmStrings ();
  if (HiiHandle == NULL) {
    return;
  }

  Language = PickerHasScreen () ? NULL : "en-US";   // NULL: PlatformLang
  for (Index = 0; Index < PickerTextCount; Index++) {
    mText[Index] = HiiGetString (HiiHandle, mTextIds[Index], Language);
  }

  //
  // The touch gestures only where a touch screen drives the keys, as the
  // boot prompt under the logo does.
  //
  if (PlatformHasTouchKeys ()) {
    if (mText[PickerHint] != NULL) {
      FreePool (mText[PickerHint]);
    }

    mText[PickerHint] = HiiGetString (HiiHandle, STRING_TOKEN (STR_PICKER_HINT_TOUCH), Language);
  }

  DEBUG ((DEBUG_INFO, "%a: texts in %a\n", __func__, (Language != NULL) ? Language : "the platform language"));
}

STATIC
VOID
PickerFreeTexts (
  VOID
  )
{
  UINTN  Index;

  for (Index = 0; Index < PickerTextCount; Index++) {
    if (mText[Index] != NULL) {
      FreePool (mText[Index]);
      mText[Index] = NULL;
    }
  }
}

STATIC
CONST CHAR16 *
PickerText (
  IN PICKER_TEXT  Which
  )
{
  return (mText[Which] != NULL) ? mText[Which] : mEnglish[Which];
}

/**
  The line under the title, Seconds before the default starts.

  @param[in] Name  the default, or NULL: nothing is there to start
**/
STATIC
VOID
PickerCountdown (
  OUT CHAR16        *Line,
  IN  CONST CHAR16  *Name,
  IN  UINTN         Seconds
  )
{
  if (Name == NULL) {
    UnicodeSPrint (Line, PICKER_LINE_SIZE * sizeof (CHAR16), PickerText (PickerGoingOn), (UINT32)Seconds);
  } else if (StrLen (Name) > PICKER_COUNTDOWN_NAME) {
    UnicodeSPrint (Line, PICKER_LINE_SIZE * sizeof (CHAR16), PickerText (PickerStartingDefault), (UINT32)Seconds);
  } else {
    UnicodeSPrint (Line, PICKER_LINE_SIZE * sizeof (CHAR16), PickerText (PickerStarting), Name, (UINT32)Seconds);
  }
}

/**
  The firmware's version, without the board in front of it, which has a line
  of its own: "rk3576-TaishanPi3M-0.6.4-debug" is "0.6.4-debug".
**/
STATIC
CONST CHAR16 *
PickerVersion (
  VOID
  )
{
  CONST CHAR16  *Version;
  CONST CHAR16  *Dash;

  Version = (CONST CHAR16 *)PcdGetPtr (PcdFirmwareVersionString);
  if (StrnCmp (Version, L"rk35", 4) == 0) {
    Dash = StrStr (Version, L"-");
    Dash = (Dash != NULL) ? StrStr (Dash + 1, L"-") : NULL;
    if ((Dash != NULL) && (Dash[1] != 0)) {
      return Dash + 1;
    }
  }

  return Version;
}

/**
  Add an entry; its Name and Action are always given.
**/
STATIC
SYSTEM_LIST_ITEM *
PickerAddEntry (
  IN OUT PICKER_ENTRIES  *Entries,
  IN     CONST CHAR16    *Name,
  IN     PICKER_ACTION   Action
  )
{
  SYSTEM_LIST_ITEM  *Item;

  Item       = &Entries->Items[Entries->Count];
  Item->Name = Name;
  Entries->Action[Entries->Count] = Action;
  Entries->Count++;
  return Item;
}

STATIC
VOID
PickerClear (
  VOID
  )
{
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  gST->ConOut->ClearScreen (gST->ConOut);
}

UINTN
PlatformListSystems (
  IN  EFI_BOOT_MANAGER_LOAD_OPTION  *Options,
  IN  UINTN                         Count,
  OUT PLATFORM_SYSTEM               *Systems,
  IN  UINTN                         Max
  )
{
  UINTN         Each;
  UINTN         Found;
  UINTN         Esp;
  UINT64        EspsListed;
  CONST CHAR16  *Name;

  Found      = 0;
  EspsListed = 0;
  for (Each = 0; (Each < Count) && (Found < Max); Each++) {
    if ((Options[Each].Attributes & LOAD_OPTION_HIDDEN) != 0) {
      continue;
    }

    if (PlatformIsArmbianOnceOption (&Options[Each])) {
      Name                  = PlatformArmbianName (&Options[Each], PickerHasScreen () ? NULL : "en-US", &Systems[Found].Detail);
      Systems[Found].Option = Each;
      Systems[Found].Name   = (Name != NULL) ? Name : Options[Each].Description;
      Found++;
      continue;
    }

    if ((Options[Each].Attributes & LOAD_OPTION_ACTIVE) == 0) {
      continue;
    }

    //
    // One line per Windows: a second option for the same partition (one
    // Windows wrote while this boot ran) is the same system.
    //
    Esp = PlatformWindowsOptionEsp (&Options[Each]);
    if ((Esp >= 64) || ((EspsListed & LShiftU64 (1, Esp)) != 0)) {
      continue;
    }

    EspsListed           |= LShiftU64 (1, Esp);
    Name                  = PlatformWindowsName (Esp);
    Systems[Found].Option = Each;
    Systems[Found].Name   = (Name != NULL) ? Name : Options[Each].Description;
    Systems[Found].Detail = NULL;
    Found++;
  }

  return Found;
}

/**
  The Windows to offer once more, without the graphics driver: their places in
  Systems into Which (room for SystemCount).

  @return  How many: none when Windows does not get the GPU anyway.
**/
STATIC
UINTN
PickerNoGpuSystems (
  IN  PICKER_SYSTEM  *Systems,
  IN  UINTN          SystemCount,
  OUT UINTN          *Which
  )
{
  UINTN  Index;
  UINTN  Found;

  if (  ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_ACPI) == 0)
     || (PcdGet8 (PcdAcpiGpu) != ACPI_GPU_ON))
  {
    return 0;
  }

  Found = 0;
  for (Index = 0; Index < SystemCount; Index++) {
    if (PlatformIsWindowsOption (Systems[Index].Option)) {
      Which[Found++] = Index;
    }
  }

  return Found;
}

STATIC
VOID
PickerLogPlace (
  IN CONST SYSTEM_LIST_PLACE  *Place,
  IN UINTN                    Count
  )
{
  DEBUG ((
    DEBUG_INFO,
    "PickerDrawLogo: %ux%u at %u,%u on %ux%u, text x%u, %u of %u entries shown, the first at %u,%u, %u high\n",
    (UINT32)Place->LogoWidth,
    (UINT32)Place->LogoHeight,
    (UINT32)Place->LogoX,
    (UINT32)Place->LogoY,
    (UINT32)Place->ScreenWidth,
    (UINT32)Place->ScreenHeight,
    (UINT32)Place->Scale,
    (UINT32)Place->Visible,
    (UINT32)Count,
    (UINT32)Place->ListX,
    (UINT32)Place->ListY,
    (UINT32)Place->RowHeight
    ));
}

/**
  The second list: which Windows to start without the graphics driver.  First
  is the list it was opened from, whose view is open; that has to be refreshed
  when it is shown again.

  @param[out] Leave  a key was typed that leaves the picker

  @return  the place in Systems of the one chosen, or PICKER_NO_DEFAULT: back
**/
STATIC
UINTN
PickerAskNoGpu (
  IN  CONST SYSTEM_LIST  *First,
  IN  PICKER_SYSTEM      *Systems,
  IN  CONST UINTN        *Which,
  IN  UINTN              Count,
  IN  EFI_EVENT          Timer,
  OUT BOOLEAN            *Leave
  )
{
  PICKER_ENTRIES     Entries;
  SYSTEM_LIST        List;
  SYSTEM_LIST_VIEW   *View;
  SYSTEM_LIST_PLACE  Place;
  EFI_INPUT_KEY      Key;
  UINTN              Choice;
  UINTN              Start;
  UINTN              Index;
  UINT32             Number;

  *Leave = FALSE;
  ZeroMem (&Entries, sizeof (Entries));
  for (Index = 0; Index < Count; Index++) {
    Entries.System[Index] = Which[Index];
    PickerAddEntry (&Entries, Systems[Which[Index]].Name, PickerDoStart);
  }

  PickerAddEntry (&Entries, PickerText (PickerToList), PickerDoBack)->Mark = SystemListBack;
  Entries.Items[Count].NewGroup = TRUE;

  CopyMem (&List, First, sizeof (List));
  List.Title     = PickerText (PickerNoGpuWhich);
  List.Countdown = NULL;
  List.Items     = Entries.Items;
  List.Count     = Entries.Count;
  if (EFI_ERROR (SystemListOpen (&List, &View, &Place))) {
    return PICKER_NO_DEFAULT;
  }

  DEBUG ((DEBUG_INFO, "%a: %u Windows\n", __func__, (UINT32)Count));
  PickerLogPlace (&Place, Entries.Count);
  Choice = 0;
  Start  = PICKER_NO_DEFAULT;
  while (!*Leave && (Start == PICKER_NO_DEFAULT)) {
    SystemListDraw (View, Choice, NULL);
    switch (SystemListWait (View, Timer, &Key, &Index)) {
      case SystemListTick:
      case SystemListTouch:
        break;

      case SystemListPick:
        Start = Index;
        break;

      case SystemListKey:
        switch (WbpPickerKey (Key.ScanCode, Key.UnicodeChar, (wbp_u32)Entries.Count, &Number)) {
          case WBP_KEY_UP:
            Choice = (Choice == 0) ? Entries.Count - 1 : Choice - 1;
            break;
          case WBP_KEY_DOWN:
            Choice = (Choice + 1 == Entries.Count) ? 0 : Choice + 1;
            break;
          case WBP_KEY_START:
            Start = Choice;
            break;
          case WBP_KEY_PICK:
            Start = Number;
            break;
          case WBP_KEY_LEAVE:
            *Leave = TRUE;
            break;
          default:
            break;
        }

        break;

      default:
        *Leave = TRUE;
        break;
    }
  }

  SystemListClose (View, FALSE);
  if (*Leave || (Entries.Action[Start] == PickerDoBack)) {
    return PICKER_NO_DEFAULT;
  }

  return Entries.System[Start];
}

/**
  Drop the trigger of the boot manager's continue key: Enter in the picker is
  not a wish to skip its countdown.
**/
STATIC
VOID
PickerDropContinueKey (
  VOID
  )
{
  if ((mBmHotkeyTriggered != NULL) && (gBS->CheckEvent (mBmHotkeyTriggered) == EFI_SUCCESS)) {
    DEBUG ((DEBUG_INFO, "%a: the continue key's trigger is dropped\n", __func__));
  }
}

/**
  Say that System did not start, and wait for a key.  "Armbian (U-Boot)" that
  gave up has said why and waited itself, unless Gone: it was not asked.
**/
STATIC
VOID
PickerSayFailed (
  IN CONST PICKER_SYSTEM  *System,
  IN BOOLEAN              Gone
  )
{
  CHAR16       Text[PICKER_LINE_SIZE];
  PICKER_TEXT  Which;
  UINTN        Index;

  if (PlatformIsArmbianOnceOption (System->Option) && !Gone) {
    return;
  }

  Which = !Gone && BootEntryPartitionIsHere (System->Option->FilePath) ? PickerFailed : PickerGone;
  DEBUG ((DEBUG_INFO, "%a: %a\n", __func__, (Which == PickerGone) ? "its partition is not here" : "it did not start"));

  PickerLoadTexts ();
  UnicodeSPrint (Text, sizeof (Text), PickerText (Which), System->Name);
  Print (L"\n  %s\n\n  %s\n", Text, PickerText (PickerBack));
  PickerFreeTexts ();

  PickerFlushKeys ();
  gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &Index);
  PickerFlushKeys ();
}

/**
  Show the list once.

  @param[in] Again  the list comes back after a choice that did not start:
                    no countdown, and what keeps it away was looked at before

  @retval TRUE   a choice did not start: show the list again
  @retval FALSE  done, the boot manager goes on
**/
STATIC
BOOLEAN
PickerShow (
  IN BOOLEAN  Again
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  PICKER_SYSTEM                 Systems[PICKER_MAX_SYSTEMS + 1];
  PLATFORM_SYSTEM               Found[PICKER_MAX_SYSTEMS];
  EFI_BOOT_MANAGER_LOAD_OPTION  Installers[PICKER_MAX_SYSTEMS];
  UINTN                         InstallerCount;
  UINT32                        Setup;
  CONST CHAR16                  *SetupKind;
  UINTN                         SystemCount;
  UINTN                         NoGpu[PICKER_MAX_SYSTEMS];
  UINTN                         NoGpuCount;
  EFI_BOOT_MANAGER_LOAD_OPTION  BootManagerMenu;
  UINTN                         First;
  UINTN                         Next;
  UINTN                         Default;        // of Systems, or PICKER_NO_DEFAULT
  UINTN                         DefaultEntry;   // the entry the countdown starts, or PICKER_NO_DEFAULT
  PICKER_ENTRIES                Entries;
  SYSTEM_LIST_ITEM              *Item;
  SYSTEM_LIST                   List;
  SYSTEM_LIST_VIEW              *View;
  SYSTEM_LIST_PLACE             Place;
  CHAR16                        Countdown[PICKER_LINE_SIZE];
  CONST CHAR16                  *DefaultName;
  CHAR16                        DefaultNote[PICKER_LINE_SIZE];
  CHAR16                        BoardName[64];
  CHAR16                        Title[PICKER_LINE_SIZE];
  CONST CHAR16                  *Away;
  UINTN                         Choice;
  UINTN                         Start;
  PICKER_ACTION                 Do;
  PICKER_SYSTEM                 *System;
  UINTN                         Index;
  UINTN                         Timeout;
  UINTN                         SecondsLeft;
  UINT32                        Number;
  EFI_EVENT                     Timer;
  EFI_INPUT_KEY                 Key;
  BOOLEAN                       Counting;
  BOOLEAN                       Leave;
  BOOLEAN                       Hotkey;
  BOOLEAN                       FirstIsHere;
  BOOLEAN                       Failed;
  BOOLEAN                       Gone;

  PlatformUsbDiskKey ();                      // typed before there was a list

  Timeout = PickerTimeout ();
  if ((Timeout == 0) || (gST->ConIn == NULL) || (gST->ConOut == NULL)) {
    DEBUG ((DEBUG_INFO, "PlatformPickOs: off\n"));
    return FALSE;
  }

  if (PlatformBootStyle () == BOOT_STYLE_NORMAL) {
    DEBUG ((DEBUG_INFO, "PlatformPickOs: off (Boot Style: normal boot)\n"));
    return FALSE;
  }

  Options     = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  SystemCount = PlatformListSystems (Options, Count, Found, PICKER_MAX_SYSTEMS);
  for (Index = 0; Index < SystemCount; Index++) {
    Systems[Index].Option = &Options[Found[Index].Option];
    Systems[Index].Name   = Found[Index].Name;
    Systems[Index].Detail = Found[Index].Detail;
    Systems[Index].NoGpu  = FALSE;
  }

  InstallerCount = PickerAddInstallers (Systems, SystemCount, PICKER_MAX_SYSTEMS, Installers);
  SystemCount   += InstallerCount;

  Setup  = SetupRuns (Options, Count, &SetupKind);
  Hotkey = PickerFlushKeys ();
  if (!Again && !WbpPickerShown ((wbp_u32)Timeout, (wbp_u32)SystemCount, PickerHasBootNext (), PickerToFirmwareUi (), Setup != WBP_SETUP_NONE, Hotkey)) {
    if (WbpPickerShown ((wbp_u32)Timeout, (wbp_u32)SystemCount, PickerHasBootNext (), PickerToFirmwareUi (), 0, Hotkey)) {
      mSetup     = Setup;                     // the only reason: say so
      mSetupKind = SetupKind;
    }

    DEBUG ((
      DEBUG_INFO,
      "PlatformPickOs: not shown (%u systems%a%a%a)\n",
      (UINT32)SystemCount,
      PickerHasBootNext () ? ", BootNext set" : "",
      (Setup == WBP_SETUP_MARKER) ? ", Windows setup is not done" : (Setup == WBP_SETUP_MEDIUM) ? ", the boot order starts an installer" : "",
      Hotkey ? ", a hotkey was typed" : ""
      ));
    PickerFreeOptions (Options, Count, Installers, InstallerCount);
    return FALSE;
  }

  //
  // The default: the system the boot order would start.
  //
  // Options whose partition is not here are passed over, as the boot manager
  // does (DefaultBoot.c puts a Windows that is here behind such a default).
  //
  First       = PickerFirstInOrder (Options, Count);
  Next        = First;
  FirstIsHere = TRUE;
  while ((Next < Count) && !BootEntryPartitionIsHere (Options[Next].FilePath)) {
    FirstIsHere = FALSE;
    Next       += 1 + PickerFirstInOrder (&Options[Next + 1], Count - Next - 1);
  }

  Default = PICKER_NO_DEFAULT;
  for (Index = 0; Index < SystemCount; Index++) {
    if ((Next < Count) && (Systems[Index].Option == &Options[Next])) {
      Default = Index;
      break;
    }
  }

  Status = gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &Timer);
  if (EFI_ERROR (Status)) {
    PickerFreeOptions (Options, Count, Installers, InstallerCount);
    return FALSE;
  }

  //
  // The entries: the systems, and after a gap the rest.
  //
  PickerLoadTexts ();
  ZeroMem (&Entries, sizeof (Entries));
  DefaultEntry = Default;
  DefaultName  = NULL;
  for (Index = 0; Index < SystemCount; Index++) {
    Item                  = PickerAddEntry (&Entries, Systems[Index].Name, PickerDoStart);
    Entries.System[Index] = Index;
    Item->Note            = Systems[Index].Detail;
    if (Index == Default) {
      Item->Note  = PickerText (PickerDefault);
      DefaultName = Item->Name;
      if (Systems[Index].Detail != NULL) {
        UnicodeSPrint (DefaultNote, sizeof (DefaultNote), L"%s  %s", Systems[Index].Detail, Item->Note);
        Item->Note = DefaultNote;
      }
    }
  }

  if ((Default == PICKER_NO_DEFAULT) && (Next < Count)) {
    //
    // The boot order starts something else than these systems.
    //
    DefaultEntry = Entries.Count;
    DefaultName  = Options[Next].Description;
    Item         = PickerAddEntry (&Entries, DefaultName, PickerDoGoOn);
    Item->Note   = PickerText (PickerDefault);
  }

  Index      = Entries.Count;                   // the first of the second group
  NoGpuCount = PickerNoGpuSystems (Systems, SystemCount, NoGpu);
  if (NoGpuCount != 0) {
    //
    // The place behind the systems is for the one that starts without it.
    //
    CopyMem (&Systems[SystemCount], &Systems[NoGpu[0]], sizeof (Systems[0]));
    Systems[SystemCount].NoGpu    = TRUE;
    Entries.System[Entries.Count] = SystemCount;
    Item                          = PickerAddEntry (
                                      &Entries,
                                      (NoGpuCount == 1) ? Systems[NoGpu[0]].Name : L"Windows",
                                      (NoGpuCount == 1) ? PickerDoStart : PickerDoNoGpu
                                      );
    Item->Note      = PickerText (PickerNoGpu);
    Item->ShortNote = PickerText (PickerNoGpuShort);
    Item->Mark      = (NoGpuCount == 1) ? SystemListNoMark : SystemListOpens;
  }

  PickerAddEntry (&Entries, PickerText (PickerSetup), PickerDoSetup)->Mark = SystemListOpens;
  if (PlatformUsbDiskBuilt ()) {
    Item            = PickerAddEntry (&Entries, PickerText (PickerUsbDisk), PickerDoUsbDisk);
    Item->ShortName = PickerText (PickerUsbDiskShort);
    Item->Mark      = SystemListOpens;
  }

  Entries.Items[Index].NewGroup = TRUE;

  UnicodeSPrint (BoardName, sizeof (BoardName), L"%a", (CHAR8 *)PcdGetPtr (PcdPlatformName));
  PickerCountdown (Countdown, DefaultName, Timeout);
  ZeroMem (&List, sizeof (List));
  List.Title     = PickerText (PickerTitle);
  Away           = PlatformArmbianAwayName (PickerHasScreen () ? NULL : "en-US");
  if (Away != NULL) {
    //
    // Why something else is the default this time.
    //
    UnicodeSPrint (Title, sizeof (Title), PickerText (PickerAway), Away);
    List.Title = Title;
  }

  List.Countdown = Again ? NULL : Countdown;
  List.Hint      = PickerText (PickerHint);
  List.Board     = BoardName;
  List.Version   = PickerVersion ();
  List.Link      = PROJECT_LINK;
  List.LinkMore  = PROJECT_LINK_MORE;
  List.Qr        = mProjectQr;
  List.QrSize    = PROJECT_QR_SIZE;
  List.Items     = Entries.Items;
  List.Count     = Entries.Count;
  List.Touch     = PlatformHasTouchKeys ();
  Status         = SystemListOpen (&List, &View, &Place);
  if (EFI_ERROR (Status)) {
    gBS->CloseEvent (Timer);
    PickerFreeTexts ();
    PickerFreeOptions (Options, Count, Installers, InstallerCount);
    return FALSE;
  }

  PickerLogPlace (&Place, Entries.Count);

  Choice      = (DefaultEntry != PICKER_NO_DEFAULT) ? DefaultEntry : 0;
  SecondsLeft = Timeout;
  Counting    = !Again;
  Leave       = FALSE;
  Start       = PICKER_NO_DEFAULT;
  DEBUG ((DEBUG_INFO, "PlatformPickOs: %u systems, default %d, %u s%a\n", (UINT32)SystemCount, (Default == PICKER_NO_DEFAULT) ? -1 : (INT32)Default, (UINT32)Timeout, Again ? ", again" : ""));
  gBS->SetTimer (Timer, TimerPeriodic, EFI_TIMER_PERIOD_SECONDS (1));

  while (!Leave && (Start == PICKER_NO_DEFAULT)) {
    if (Counting) {
      PickerCountdown (Countdown, DefaultName, SecondsLeft);
    }

    SystemListDraw (View, Choice, Counting ? Countdown : NULL);
    switch (SystemListWait (View, Timer, &Key, &Index)) {
      case SystemListTick:
        if (!Counting || (--SecondsLeft != 0)) {
          break;
        }

        if (!FirstIsHere) {
          //
          // Once more: its drive may have needed the time
          //
          EfiBootManagerConnectAll ();
          FirstIsHere = BootEntryPartitionIsHere (Options[First].FilePath);
          DEBUG ((DEBUG_INFO, "PlatformPickOs: the default's partition is %a\n", FirstIsHere ? "here now" : "still not here"));
          if (FirstIsHere) {
            Leave = TRUE;     // first in the boot order: the boot manager starts it
            break;
          }
        }

        if (DefaultEntry == PICKER_NO_DEFAULT) {
          Leave = TRUE;
        } else {
          Start = DefaultEntry;
        }

        break;

      case SystemListPick:
        Counting = FALSE;
        Start    = Index;
        break;

      case SystemListTouch:
        Counting = FALSE;
        break;

      case SystemListKey:
        Counting = FALSE;     // the first key stops the countdown
        switch (WbpPickerKey (Key.ScanCode, Key.UnicodeChar, (wbp_u32)Entries.Count, &Number)) {
          case WBP_KEY_UP:
            Choice = (Choice == 0) ? Entries.Count - 1 : Choice - 1;
            break;
          case WBP_KEY_DOWN:
            Choice = (Choice + 1 == Entries.Count) ? 0 : Choice + 1;
            break;
          case WBP_KEY_START:
            Start = Choice;
            break;
          case WBP_KEY_PICK:
            Start = Number;
            break;
          case WBP_KEY_LEAVE:
            Leave = TRUE;
            break;
          default:
            for (Index = 0; (Key.ScanCode == SCAN_F3) && (Index < Entries.Count); Index++) {
              if (Entries.Action[Index] == PickerDoUsbDisk) {
                Start = Index;
              }
            }

            break;
        }

        break;

      default:
        Leave = TRUE;
        break;
    }

    if ((Start != PICKER_NO_DEFAULT) && (Entries.Action[Start] == PickerDoUsbDisk)) {
      //
      // Back from the pages: the list as it was, and the countdown stays
      // off.
      //
      DEBUG ((DEBUG_INFO, "PlatformPickOs: USB disk mode\n"));
      PlatformUsbDiskOpen ();
      SystemListRefresh (View);
      Choice = Start;
      Start  = PICKER_NO_DEFAULT;
    }

    if ((Start != PICKER_NO_DEFAULT) && (Entries.Action[Start] == PickerDoNoGpu)) {
      Index = PickerAskNoGpu (&List, Systems, NoGpu, NoGpuCount, Timer, &Leave);
      if (Index != PICKER_NO_DEFAULT) {
        CopyMem (&Systems[SystemCount], &Systems[Index], sizeof (Systems[0]));
        Systems[SystemCount].NoGpu = TRUE;
        Entries.Action[Start]      = PickerDoStart;
      } else {
        //
        // The list as it was, without the countdown.
        //
        SystemListRefresh (View);
        Choice = Start;
        Start  = PICKER_NO_DEFAULT;
      }
    }
  }

  if (Leave && Again) {
    //
    // The boot manager's hotkeys are gone once something was started.
    //
    Do = PickerDoSetup;
  } else {
    Do = Leave ? PickerDoGoOn : Entries.Action[Start];
  }

  System = (Do == PickerDoStart) ? &Systems[Entries.System[Start]] : NULL;
  gBS->CloseEvent (Timer);
  SystemListClose (View, Do != PickerDoSetup);
  PickerFreeTexts ();

  if (System == NULL) {
    //
    // Drop the continue key's trigger, if Enter picked it, so that the boot
    // manager counts down as it would without the picker.
    //
    PickerDropContinueKey ();
    if (Do == PickerDoSetup) {
      DEBUG ((DEBUG_INFO, "PlatformPickOs: Setup\n"));
      if (!EFI_ERROR (EfiBootManagerGetBootManagerMenu (&BootManagerMenu))) {
        EfiBootManagerBoot (&BootManagerMenu);
        EfiBootManagerFreeLoadOption (&BootManagerMenu);
        PickerClear ();
        PickerDropContinueKey ();
      }
    }

    //
    // Back to the boot manager's screen: its hotkey service has the key
    // that was pressed, and otherwise it counts down as usual.
    //
    DEBUG ((DEBUG_INFO, "PlatformPickOs: left to the boot manager\n"));
    BootLogoEnableLogo ();
    PickerFreeOptions (Options, Count, Installers, InstallerCount);
    return FALSE;
  }

  DEBUG ((
    DEBUG_INFO,
    "PlatformPickOs: starting Boot%04x \"%s\"%a\n",
    (UINT32)System->Option->OptionNumber,
    System->Name,
    (Start == DefaultEntry) ? " (the default)" : ""
    ));
  //
  // The list is gone: the logo in the place the BGRT names, which Windows
  // starts with.
  //
  BootLogoEnableLogo ();
  if (System->NoGpu) {
    PcdSetBoolS (PcdAcpiGpuHideOnce, TRUE);
    DEBUG ((DEBUG_INFO, "PlatformPickOs: the GPU is hidden from Windows this start: %u\n", PcdGetBool (PcdAcpiGpuHideOnce)));
  }

  //
  // An Armbian whose card was taken out since: U-Boot would look for it, too,
  // but only after a restart.
  //
  Gone = (BOOLEAN)(PlatformIsArmbianOnceOption (System->Option) && !PlatformArmbianIsHere (System->Option));
  if (Gone) {
    System->Option->Status = EFI_NOT_FOUND;
  } else {
    EfiBootManagerBoot (System->Option);
  }

  if (System->NoGpu) {
    PcdSetBoolS (PcdAcpiGpuHideOnce, FALSE);
  }

  DEBUG ((DEBUG_INFO, "PlatformPickOs: Boot%04x came back: %r\n", (UINT32)System->Option->OptionNumber, System->Option->Status));

  PickerClear ();
  Failed = (BOOLEAN)(Gone || (!Counting && EFI_ERROR (System->Option->Status)));
  if (Failed) {
    PickerDropContinueKey ();
    PickerSayFailed (System, Gone);
  } else {
    BootLogoEnableLogo ();
  }

  PickerFreeOptions (Options, Count, Installers, InstallerCount);
  return Failed;
}

VOID
PlatformPickOs (
  VOID
  )
{
  BOOLEAN  Again;

  for (Again = PickerShow (FALSE); Again; Again = PickerShow (TRUE)) {
  }
}
