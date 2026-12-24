/** @file
 *
 *  The system picker: which system to start, asked on the screen when
 *  there is more than one.
 *
 *  The systems are the Windows boot options PlatformSyncWindowsBootOptions
 *  found this boot ("Windows 11 (NVMe)" ...) and "Armbian (U-Boot)" when it
 *  is listed, in BootOrder order (PlatformListSystems).  With two or more,
 *  at the end of AfterConsole, the picker lists them for OsPickerTimeout
 *  seconds (Setup: Boot Settings, BootSettings.c; Boot Style "quick start",
 *  timeout read through PcdOsPickerTimeout, default 3), with the default
 *  highlighted: the first entry of BootOrder, which DefaultBoot.c and
 *  "Default System" put there.  Boot Style "normal boot", or a timeout of 0
 *  stored by an older firmware, turns it off.
 *
 *  After the systems and a blank line come two actions: "Continue normal
 *  boot" leaves the picker to the boot manager (the logo countdown, the
 *  boot order, the hotkeys), "Enter Setup" opens the front page.  In a
 *  firmware with USB disk mode a third one is last, "Connect this board's
 *  disks to a computer (USB)", also on F3 (UsbDiskAuto.c): it opens that
 *  mode's pages, and the list is back when they are left.  It is never the
 *  default, and the countdown never starts it.
 *
 *    - Up/Down (a drag on the touch screen) move, Enter (a tap) starts the
 *      highlighted one, 1 to 9 start that one (the actions too); any key
 *      stops the countdown;
 *    - Esc (two fingers), F2, F1, F4 and F9 leave the picker: the boot
 *      manager then does what the key does there (Setup, Shell, MaskROM,
 *      Reset All Settings) and otherwise counts down as usual;
 *    - at the end of the countdown the default starts.
 *
 *  The boot logo is above the list, smaller on a small screen
 *  (LogoLayout.h).  When a system is chosen the list goes and the logo is
 *  drawn where it is without a list, the place the BGRT names, so that the
 *  OS loader finds it on the screen.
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
 *  Under the systems, when one of them is a Windows and "Windows graphics
 *  driver" is on: that Windows (the default, else the first one) "no
 *  graphics driver (once)".  It hides the GPU from Windows for this start
 *  only (PcdAcpiGpuHideOnce), for a graphics driver that hangs Windows.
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
 *  Language: the picker's own texts (title, "(default)", the hints, the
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
 *  A CJK character takes two columns.  Every line is laid out in columns,
 *  counting the \wide / \narrow markers in the strings (PickerAppend),
 *  so the highlight bar and the countdown line keep their width.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Guid/BootSettingsFormSet.h>
#include <Guid/GlobalVariable.h>
#include <Guid/MdeModuleHii.h>
#include <Library/BaseLib.h>
#include <Library/BootEntryLib.h>
#include <Library/BootLogoLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/PlatformLogo.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextOut.h>

#include <VarStoreData.h>

#include "LogoLayout.h"
#include "PlatformBm.h"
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
  BOOLEAN                         NoGpu;      // hide the GPU from it
  UINT8                           Drive;      // for PlatformArmbianGoTo ()
} PICKER_SYSTEM;

#define PICKER_LINE_SIZE    256 // CHAR16s, markers and padding included

//
// The picker's texts, in the order of mTextIds.  The English here is used
// when the strings cannot be read from the HII database, and must match
// the en-US strings of PlatformBmStrings.uni.
//
typedef enum {
  PickerTitle,
  PickerDefault,
  PickerWhere,
  PickerKeys,
  PickerStarting,     // %s the system, %u the seconds
  PickerGoingOn,      // %u the seconds
  PickerContinue,
  PickerSetup,
  PickerUsbDisk,
  PickerGone,         // %s the system
  PickerFailed,       // %s the system
  PickerBack,
  PickerNoGpu,        // %s the system
  PickerTextCount
} PICKER_TEXT;

STATIC CONST EFI_STRING_ID  mTextIds[PickerTextCount] = {
  STRING_TOKEN (STR_PICKER_TITLE),
  STRING_TOKEN (STR_PICKER_DEFAULT),
  STRING_TOKEN (STR_PICKER_WHERE),
  STRING_TOKEN (STR_PICKER_KEYS),
  STRING_TOKEN (STR_PICKER_STARTING),
  STRING_TOKEN (STR_PICKER_GOING_ON),
  STRING_TOKEN (STR_PICKER_CONTINUE),
  STRING_TOKEN (STR_PICKER_SETUP),
  STRING_TOKEN (STR_PICKER_USB_DISK),
  STRING_TOKEN (STR_PICKER_GONE),
  STRING_TOKEN (STR_PICKER_FAILED),
  STRING_TOKEN (STR_PICKER_BACK),
  STRING_TOKEN (STR_PICKER_NO_GPU),
};

STATIC CONST CHAR16  *mEnglish[PickerTextCount] = {
  L"Choose the system to start",
  L"(default)",
  L"Change the default in Setup: Boot Settings.",
  L"Up/Down to move, Enter to start, Esc for Setup.",
  L"Starting %s in %u s.",
  L"Going on to the boot menu in %u s.",
  L"Continue normal boot",
  L"Enter Setup",
  L"Connect this board's disks to a computer (USB)",
  L"%s cannot start: it is not on any connected drive.",
  L"%s did not start.",
  L"Press any key to go back to the list.",
  L"%s, no graphics driver (once)",
};

STATIC CHAR16  *mText[PickerTextCount];

//
// Lines of text above and below the list of systems.
//
#define PICKER_HEADER_LINES  2    // the title and a blank line
#define PICKER_ACTION_LINES  1    // a blank line, and then the actions
#define PICKER_FOOTER_LINES  2    // a blank line and PickerWhere

//
// The actions after the systems, by their place after the last system.
//
#define PICKER_ACTION_CONTINUE  0
#define PICKER_ACTION_SETUP     1
#define PICKER_ACTION_USB_DISK  2 // only with USB disk mode in the firmware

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
    Systems[SystemCount + Added].NoGpu  = FALSE;
    Systems[SystemCount + Added].Drive  = 0;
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

  HiiHandle = PlatformBmStrings ();
  if ((mSetup == WBP_SETUP_NONE) || (HiiHandle == NULL)) {
    return NULL;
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
    if (mText[PickerKeys] != NULL) {
      FreePool (mText[PickerKeys]);
    }

    mText[PickerKeys] = HiiGetString (HiiHandle, STRING_TOKEN (STR_PICKER_KEYS_TOUCH), Language);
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
  How many screen columns Text takes: two for each character in a
  \wide run, one for the others, none for the markers.
**/
STATIC
UINTN
PickerColumns (
  IN CONST CHAR16  *Text
  )
{
  UINTN    Columns;
  BOOLEAN  Wide;

  Columns = 0;
  Wide    = FALSE;
  for ( ; *Text != L'\0'; Text++) {
    if ((*Text == WIDE_CHAR) || (*Text == NARROW_CHAR)) {
      Wide = (BOOLEAN)(*Text == WIDE_CHAR);
    } else {
      Columns += Wide ? 2 : 1;
    }
  }

  return Columns;
}

/**
  Append Text to Line so that it takes exactly Columns screen columns: cut
  where the next character would not fit (a wide one is never split), and
  padded with spaces.  The appended part starts and ends narrow, whatever
  the console's state was.
**/
STATIC
VOID
PickerAppend (
  IN OUT CHAR16        *Line,
  IN     CONST CHAR16  *Text,
  IN     UINTN         Columns
  )
{
  UINTN    Length;
  UINTN    Used;
  UINTN    Need;
  BOOLEAN  Wide;

  Length = StrLen (Line);
  if (Length + 2 >= PICKER_LINE_SIZE) {
    return;
  }

  Line[Length++] = NARROW_CHAR;
  Used           = 0;
  Wide           = FALSE;
  for ( ; (*Text != L'\0') && (Length + 2 < PICKER_LINE_SIZE); Text++) {
    if ((*Text == WIDE_CHAR) || (*Text == NARROW_CHAR)) {
      Wide           = (BOOLEAN)(*Text == WIDE_CHAR);
      Line[Length++] = *Text;
      continue;
    }

    Need = Wide ? 2 : 1;
    if (Used + Need > Columns) {
      break;
    }

    Line[Length++] = *Text;
    Used          += Need;
  }

  Line[Length++] = NARROW_CHAR;
  for ( ; (Used < Columns) && (Length + 1 < PICKER_LINE_SIZE); Used++) {
    Line[Length++] = L' ';
  }

  Line[Length] = L'\0';
}

/**
  Draw Text at Column, Row, in Columns columns.
**/
STATIC
VOID
PickerLine (
  IN UINTN         Column,
  IN UINTN         Row,
  IN CONST CHAR16  *Text,
  IN UINTN         Columns
  )
{
  CHAR16  Line[PICKER_LINE_SIZE];

  Line[0] = L'\0';
  PickerAppend (Line, Text, Columns);
  gST->ConOut->SetCursorPosition (gST->ConOut, Column, Row);
  gST->ConOut->OutputString (gST->ConOut, Line);
}

STATIC
VOID
PickerDraw (
  IN PICKER_SYSTEM  *Systems,
  IN UINTN          SystemCount,
  IN UINTN          ItemCount,
  IN UINTN          Default,
  IN UINTN          Choice,
  IN UINTN          Column,
  IN UINTN          Row,
  IN UINTN          Width,
  IN UINTN          SecondsLeft,
  IN BOOLEAN        Counting
  )
{
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *Out;
  CHAR16                           Line[PICKER_LINE_SIZE];
  CHAR16                           Text[PICKER_LINE_SIZE];
  UINTN                            Index;
  UINTN                            Y;
  UINTN                            Tag;

  Out = gST->ConOut;
  Y   = Row;
  Out->SetAttribute (Out, EFI_TEXT_ATTR (EFI_WHITE, EFI_BLACK));
  PickerLine (Column, Y++, PickerText (PickerTitle), Width);
  Out->SetAttribute (Out, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  PickerLine (Column, Y++, L"", Width);

  //
  // "  > 1. Name ... (default)": the name gets what the prefix and the
  // widest tag leave.
  //
  Tag = MAX (PickerColumns (PickerText (PickerDefault)), 9);
  for (Index = 0; Index < SystemCount; Index++) {
    Out->SetCursorPosition (Out, Column, Y++);
    Out->SetAttribute (Out, (Index == Choice) ? EFI_TEXT_ATTR (EFI_BLACK, EFI_LIGHTGRAY) : EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
    UnicodeSPrint (Line, sizeof (Line), L"  %c %d. ", (Index == Choice) ? L'>' : L' ', (INT32)Index + 1);
    PickerAppend (Line, Systems[Index].Name, (Width > 8 + Tag) ? Width - 8 - Tag : 1);
    PickerAppend (Line, L"", 1);
    PickerAppend (Line, (Index == Default) ? PickerText (PickerDefault) : L"", Tag);
    Out->OutputString (Out, Line);
  }

  Out->SetAttribute (Out, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  PickerLine (Column, Y++, L"", Width);
  for (Index = SystemCount; Index < ItemCount; Index++) {
    Out->SetCursorPosition (Out, Column, Y++);
    Out->SetAttribute (Out, (Index == Choice) ? EFI_TEXT_ATTR (EFI_BLACK, EFI_LIGHTGRAY) : EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
    UnicodeSPrint (Line, sizeof (Line), L"  %c %d. ", (Index == Choice) ? L'>' : L' ', (INT32)Index + 1);
    PickerAppend (
      Line,
      PickerText (PickerContinue + (Index - SystemCount)),
      (Width > 8) ? Width - 8 : 1
      );
    Out->OutputString (Out, Line);
  }

  Out->SetAttribute (Out, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  PickerLine (Column, Y++, L"", Width);
  PickerLine (Column, Y++, PickerText (PickerWhere), Width);
  PickerLine (Column, Y++, PickerText (PickerKeys), Width);

  if (Counting && (Default != PICKER_NO_DEFAULT)) {
    UnicodeSPrint (Text, sizeof (Text), PickerText (PickerStarting), Systems[Default].Name, (UINT32)SecondsLeft);
  } else if (Counting) {
    UnicodeSPrint (Text, sizeof (Text), PickerText (PickerGoingOn), (UINT32)SecondsLeft);
  } else {
    Text[0] = L'\0';
  }

  PickerLine (Column, Y++, Text, Width);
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

/**
  The board's logo without its black border, or NULL.  The caller frees
  Bitmap.
**/
STATIC
EFI_GRAPHICS_OUTPUT_BLT_PIXEL *
PickerLogo (
  OUT EFI_IMAGE_INPUT  *Image,
  OUT UINTN            *Left,
  OUT UINTN            *Top,
  OUT UINTN            *Width,
  OUT UINTN            *Height
  )
{
  EDKII_PLATFORM_LOGO_PROTOCOL           *PlatformLogo;
  EDKII_PLATFORM_LOGO_DISPLAY_ATTRIBUTE  Attribute;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL          *Pixel;
  UINT32                                 Instance;
  INTN                                   OffsetX;
  INTN                                   OffsetY;
  UINTN                                  X;
  UINTN                                  Y;
  UINTN                                  Right;
  UINTN                                  Bottom;

  Instance = 0;
  if (EFI_ERROR (gBS->LocateProtocol (&gEdkiiPlatformLogoProtocolGuid, NULL, (VOID **)&PlatformLogo)) ||
      EFI_ERROR (PlatformLogo->GetImage (PlatformLogo, &Instance, Image, &Attribute, &OffsetX, &OffsetY)))
  {
    return NULL;
  }

  *Left  = Image->Width;
  *Top   = Image->Height;
  Right  = 0;
  Bottom = 0;
  Pixel  = Image->Bitmap;
  for (Y = 0; Y < Image->Height; Y++) {
    for (X = 0; X < Image->Width; X++, Pixel++) {
      if ((Pixel->Red | Pixel->Green | Pixel->Blue) >= 0x10) {
        *Left  = MIN (*Left, X);
        *Top   = MIN (*Top, Y);
        Right  = MAX (Right, X + 1);
        Bottom = MAX (Bottom, Y + 1);
      }
    }
  }

  if (Right == 0) {
    FreePool (Image->Bitmap);
    return NULL;
  }

  *Width  = Right - *Left;
  *Height = Bottom - *Top;
  return Image->Bitmap;
}

/**
  Draw the logo above the list and return the list's first text line.
  Nothing is said to the BGRT here: the logo is drawn again in its own place
  before anything starts (BootLogoEnableLogo).
**/
STATIC
UINTN
PickerDrawLogo (
  IN UINTN  Rows,
  IN UINTN  ListRows
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *Gop;
  EFI_IMAGE_INPUT                Image;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Bitmap;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Small;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Pixel;
  LL_LAYOUT                      Layout;
  UINTN                          Left;
  UINTN                          Top;
  UINTN                          Width;
  UINTN                          Height;
  UINTN                          X;
  UINTN                          Y;
  UINTN                          I;
  UINTN                          J;
  UINT32                         Red;
  UINT32                         Green;
  UINT32                         Blue;
  UINT32                         Area;

  Gop    = NULL;
  Bitmap = NULL;
  Left   = 0;
  Top    = 0;
  Width  = 0;
  Height = 0;
  if (!EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) &&
      (Gop->Mode != NULL) && (Gop->Mode->Info != NULL))
  {
    Bitmap = PickerLogo (&Image, &Left, &Top, &Width, &Height);
  }

  LlPlace (
    (Bitmap != NULL) ? Gop->Mode->Info->HorizontalResolution : 0,
    (Bitmap != NULL) ? Gop->Mode->Info->VerticalResolution : 0,
    (ll_u32)Rows,
    (ll_u32)ListRows,
    (ll_u32)Width,
    (ll_u32)Height,
    &Layout
    );
  if (Bitmap == NULL) {
    return Layout.Row;
  }

  Small = NULL;
  if (Layout.Shrink != 0) {
    Small = AllocatePool ((UINTN)Layout.Width * Layout.Height * sizeof (*Small));
  }

  if (Small != NULL) {
    //
    // Each pixel shown is the average of Shrink x Shrink of the logo's.
    //
    Area = Layout.Shrink * Layout.Shrink;
    for (Y = 0; Y < Layout.Height; Y++) {
      for (X = 0; X < Layout.Width; X++) {
        Red   = 0;
        Green = 0;
        Blue  = 0;
        for (J = 0; J < Layout.Shrink; J++) {
          Pixel = &Bitmap[(Top + Y * Layout.Shrink + J) * Image.Width + Left + X * Layout.Shrink];
          for (I = 0; I < Layout.Shrink; I++) {
            Red   += Pixel[I].Red;
            Green += Pixel[I].Green;
            Blue  += Pixel[I].Blue;
          }
        }

        Pixel           = &Small[Y * Layout.Width + X];
        Pixel->Red      = (UINT8)(Red / Area);
        Pixel->Green    = (UINT8)(Green / Area);
        Pixel->Blue     = (UINT8)(Blue / Area);
        Pixel->Reserved = 0;
      }
    }

    Gop->Blt (Gop, Small, EfiBltBufferToVideo, 0, 0, Layout.X, Layout.Y, Layout.Width, Layout.Height, (UINTN)Layout.Width * sizeof (*Small));
    FreePool (Small);
  }

  FreePool (Bitmap);
  DEBUG ((
    DEBUG_INFO,
    "%a: %ux%u at %u,%u (1/%u), list from line %u\n",
    __func__,
    Layout.Width,
    Layout.Height,
    Layout.X,
    Layout.Y,
    Layout.Shrink,
    Layout.Row
    ));
  return Layout.Row;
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
      Name                  = PlatformArmbianName (PickerHasScreen () ? NULL : "en-US", &Systems[Found].Detail);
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
  The systems on other drives "Armbian (U-Boot)" can start, as entries after
  the systems.  They are the same boot option, told which drive.

  @return  How many were added to Systems, which has Max places in all.
**/
STATIC
UINTN
PickerAddArmbians (
  IN OUT PICKER_SYSTEM  *Systems,
  IN     UINTN          SystemCount,
  IN     UINTN          Max
  )
{
  UINTN         Armbian;
  UINTN         Next;
  UINTN         Added;
  CONST CHAR16  *Name;
  CONST CHAR16  *Detail;
  UINT8         Drive;

  for (Armbian = 0; (Armbian < SystemCount) && !PlatformIsArmbianOnceOption (Systems[Armbian].Option); Armbian++) {
  }

  if (Armbian == SystemCount) {
    return 0;
  }

  Next = 0;
  for (Added = 0; SystemCount + Added < Max; Added++) {
    Name = PlatformArmbianOther (&Next, PickerHasScreen () ? NULL : "en-US", &Detail, &Drive);
    if (Name == NULL) {
      break;
    }

    Systems[SystemCount + Added]       = Systems[Armbian];
    Systems[SystemCount + Added].Name  = Name;
    Systems[SystemCount + Added].Drive = Drive;
  }

  return Added;
}

/**
  The Windows to offer once more, without the graphics driver: Default when
  it is a Windows, else the first one listed.

  @return  Its place in Systems, or PICKER_NO_DEFAULT: there is none, or
           Windows does not get the GPU anyway.
**/
STATIC
UINTN
PickerNoGpuSystem (
  IN PICKER_SYSTEM  *Systems,
  IN UINTN          SystemCount,
  IN UINTN          Default
  )
{
  UINTN  Index;

  if (  ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_ACPI) == 0)
     || (PcdGet8 (PcdAcpiGpu) != ACPI_GPU_ON))
  {
    return PICKER_NO_DEFAULT;
  }

  if ((Default != PICKER_NO_DEFAULT) && PlatformIsWindowsOption (Systems[Default].Option)) {
    return Default;
  }

  for (Index = 0; Index < SystemCount; Index++) {
    if (PlatformIsWindowsOption (Systems[Index].Option)) {
      return Index;
    }
  }

  return PICKER_NO_DEFAULT;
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
  Say that System, which the user chose, did not start, and wait for a key.
  "Armbian (U-Boot)" that gave up has said why and waited itself.
**/
STATIC
VOID
PickerSayFailed (
  IN CONST PICKER_SYSTEM  *System
  )
{
  CHAR16       Text[PICKER_LINE_SIZE];
  PICKER_TEXT  Which;
  UINTN        Index;

  if (PlatformIsArmbianOnceOption (System->Option)) {
    return;
  }

  Which = BootEntryPartitionIsHere (System->Option->FilePath) ? PickerFailed : PickerGone;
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
  EFI_STATUS                       Status;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *Out;
  EFI_BOOT_MANAGER_LOAD_OPTION     *Options;
  UINTN                            Count;
  PICKER_SYSTEM                    Systems[PICKER_MAX_SYSTEMS];
  PLATFORM_SYSTEM                  Found[PICKER_MAX_SYSTEMS];
  EFI_BOOT_MANAGER_LOAD_OPTION     Installers[PICKER_MAX_SYSTEMS];
  UINTN                            InstallerCount;
  UINT32                           Setup;
  CONST CHAR16                     *SetupKind;
  UINTN                            SystemCount;
  UINTN                            ItemCount;
  UINTN                            Listed;
  UINTN                            NoGpu;
  CHAR16                           NoGpuName[PICKER_LINE_SIZE];
  EFI_BOOT_MANAGER_LOAD_OPTION     BootManagerMenu;
  UINTN                            First;
  UINTN                            Next;
  UINTN                            Default;
  UINTN                            Choice;
  UINTN                            Start;
  UINTN                            Index;
  UINTN                            Timeout;
  UINTN                            SecondsLeft;
  UINTN                            Columns;
  UINTN                            Rows;
  UINTN                            Width;
  UINTN                            Column;
  UINTN                            Row;
  UINTN                            ListRows;
  UINTN                            Which;
  UINT32                           Number;
  UINT32                           Action;
  EFI_EVENT                        Timer;
  EFI_EVENT                        Events[2];
  EFI_INPUT_KEY                    Key;
  BOOLEAN                          Counting;
  BOOLEAN                          Leave;
  BOOLEAN                          Hotkey;
  BOOLEAN                          Redraw;
  BOOLEAN                          FirstIsHere;
  BOOLEAN                          Failed;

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
    Systems[Index].NoGpu  = FALSE;
    Systems[Index].Drive  = 0;
  }

  SystemCount   += PickerAddArmbians (Systems, SystemCount, PICKER_MAX_SYSTEMS);
  InstallerCount = PickerAddInstallers (Systems, SystemCount, PICKER_MAX_SYSTEMS, Installers);
  SystemCount   += InstallerCount;
  ItemCount      = SystemCount + (PlatformUsbDiskBuilt () ? PICKER_ACTION_USB_DISK : PICKER_ACTION_SETUP) + 1;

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

  Listed = SystemCount;
  NoGpu  = (SystemCount < PICKER_MAX_SYSTEMS) ? PickerNoGpuSystem (Systems, SystemCount, Default) : PICKER_NO_DEFAULT;
  if (NoGpu != PICKER_NO_DEFAULT) {
    Systems[SystemCount].Option = Systems[NoGpu].Option;
    Systems[SystemCount].Name   = NoGpuName;      // once the texts are read
    Systems[SystemCount].NoGpu  = TRUE;
    Systems[SystemCount].Drive  = 0;
    SystemCount++;
    ItemCount++;
  }

  Out = gST->ConOut;
  if (EFI_ERROR (Out->QueryMode (Out, Out->Mode->Mode, &Columns, &Rows))) {
    Columns = 80;
    Rows    = 25;
  }

  Width  = MIN (Columns > 2 ? Columns - 2 : Columns, 78);
  Column = (Columns - Width) / 2;
  ListRows = PICKER_HEADER_LINES + ItemCount + PICKER_ACTION_LINES + PICKER_FOOTER_LINES + 2;

  Status = gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &Timer);
  if (EFI_ERROR (Status)) {
    PickerFreeOptions (Options, Count, Installers, InstallerCount);
    return FALSE;
  }

  gBS->SetTimer (Timer, TimerPeriodic, EFI_TIMER_PERIOD_SECONDS (1));
  Events[0] = gST->ConIn->WaitForKey;
  Events[1] = Timer;

  PickerLoadTexts ();
  if (NoGpu != PICKER_NO_DEFAULT) {
    UnicodeSPrint (NoGpuName, sizeof (NoGpuName), PickerText (PickerNoGpu), Systems[NoGpu].Name);
  }

  Out->EnableCursor (Out, FALSE);
  PickerClear ();
  Row = PickerDrawLogo (Rows, ListRows);

  Choice      = (Default != PICKER_NO_DEFAULT) ? Default : 0;
  SecondsLeft = Timeout;
  Counting    = !Again;
  Leave       = FALSE;
  Redraw      = TRUE;
  Start       = PICKER_NO_DEFAULT;
  DEBUG ((DEBUG_INFO, "PlatformPickOs: %u systems, default %d, %u s%a\n", (UINT32)Listed, (Default == PICKER_NO_DEFAULT) ? -1 : (INT32)Default, (UINT32)Timeout, Again ? ", again" : ""));

  while (!Leave && (Start == PICKER_NO_DEFAULT)) {
    //
    // Not for a key that does nothing: a held key, or a terminal that sends
    // a page of text, would draw the whole list for each character.
    //
    if (Redraw) {
      PickerDraw (Systems, SystemCount, ItemCount, Default, Choice, Column, Row, Width, SecondsLeft, Counting);
      Redraw = FALSE;
    }

    if (EFI_ERROR (gBS->WaitForEvent (2, Events, &Which))) {
      Leave = TRUE;
      break;
    }

    if (Which == 1) {
      Redraw = TRUE;
      if (Counting && (--SecondsLeft == 0)) {
        if (!FirstIsHere) {
          //
          // Once more: its drive may have needed the time
          //
          EfiBootManagerConnectAll ();
          FirstIsHere = BootEntryPartitionIsHere (Options[First].FilePath);
          DEBUG ((DEBUG_INFO, "PlatformPickOs: the default's partition is %a\n", FirstIsHere ? "here now" : "still not here"));
          if (FirstIsHere) {
            Leave = TRUE;   // first in the boot order: the boot manager starts it
            continue;
          }
        }

        if (Default == PICKER_NO_DEFAULT) {
          Leave = TRUE;     // the boot order starts something else: let it
        } else {
          Start = Default;
        }
      }

      continue;
    }

    if (EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
      continue;
    }

    Redraw   = Counting;        // the first key stops the countdown
    Counting = FALSE;
    Action   = WbpPickerKey (Key.ScanCode, Key.UnicodeChar, (wbp_u32)ItemCount, &Number);
    switch (Action) {
      case WBP_KEY_UP:
        Choice = (Choice == 0) ? ItemCount - 1 : Choice - 1;
        Redraw = TRUE;
        break;
      case WBP_KEY_DOWN:
        Choice = (Choice + 1 == ItemCount) ? 0 : Choice + 1;
        Redraw = TRUE;
        break;
      case WBP_KEY_START:
        Start = Choice;
        break;
      case WBP_KEY_PICK:
        Start = Number;
        break;
      case WBP_KEY_LEAVE:
        if (Again) {
          //
          // The boot manager's hotkeys are gone once something was started.
          //
          Start = SystemCount + PICKER_ACTION_SETUP;
        } else {
          Leave = TRUE;
        }

        break;
      default:
        if ((Key.ScanCode == SCAN_F3) && (ItemCount > SystemCount + PICKER_ACTION_USB_DISK)) {
          Start = SystemCount + PICKER_ACTION_USB_DISK;
        }

        break;
    }

    if ((Start != PICKER_NO_DEFAULT) && (Start == SystemCount + PICKER_ACTION_USB_DISK)) {
      //
      // Only a key gets here.  Back from the pages: the list as it was, and
      // the countdown stays off.
      //
      DEBUG ((DEBUG_INFO, "PlatformPickOs: USB disk mode\n"));
      PlatformUsbDiskOpen ();
      Out->EnableCursor (Out, FALSE);
      Row    = PickerDrawLogo (Rows, ListRows);
      Choice = Start;
      Start  = PICKER_NO_DEFAULT;
      Redraw = TRUE;
    }
  }

  gBS->CloseEvent (Timer);
  PickerFreeTexts ();
  PickerClear ();

  if ((Start != PICKER_NO_DEFAULT) && (Start >= SystemCount)) {
    //
    // An action.  Drop the continue key's trigger, if Enter picked it, so
    // that the boot manager counts down as it would without the picker.
    //
    PickerDropContinueKey ();
    if (Start - SystemCount == PICKER_ACTION_SETUP) {
      DEBUG ((DEBUG_INFO, "PlatformPickOs: Enter Setup\n"));
      if (!EFI_ERROR (EfiBootManagerGetBootManagerMenu (&BootManagerMenu))) {
        EfiBootManagerBoot (&BootManagerMenu);
        EfiBootManagerFreeLoadOption (&BootManagerMenu);
        PickerClear ();
        PickerDropContinueKey ();
      }
    } else {
      DEBUG ((DEBUG_INFO, "PlatformPickOs: Continue normal boot\n"));
    }

    Start = PICKER_NO_DEFAULT;
  }

  if (Start == PICKER_NO_DEFAULT) {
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
    (UINT32)Systems[Start].Option->OptionNumber,
    Systems[Start].Name,
    (Start == Default) ? " (the default)" : ""
    ));
  //
  // The list is gone: the logo in the place the BGRT names, which Windows
  // starts with.
  //
  BootLogoEnableLogo ();
  if (Systems[Start].NoGpu) {
    PcdSetBoolS (PcdAcpiGpuHideOnce, TRUE);
    DEBUG ((DEBUG_INFO, "PlatformPickOs: the GPU is hidden from Windows this start: %u\n", PcdGetBool (PcdAcpiGpuHideOnce)));
  }

  if (PlatformIsArmbianOnceOption (Systems[Start].Option)) {
    PlatformArmbianGoTo (Systems[Start].Drive);
  }

  EfiBootManagerBoot (Systems[Start].Option);
  if (Systems[Start].NoGpu) {
    PcdSetBoolS (PcdAcpiGpuHideOnce, FALSE);
  }

  DEBUG ((DEBUG_INFO, "PlatformPickOs: Boot%04x came back: %r\n", (UINT32)Systems[Start].Option->OptionNumber, Systems[Start].Option->Status));

  PickerClear ();
  Failed = (BOOLEAN)(!Counting && EFI_ERROR (Systems[Start].Option->Status));
  if (Failed) {
    PickerDropContinueKey ();
    PickerSayFailed (&Systems[Start]);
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
