/** @file
 *
 *  The system picker: which system to start, asked on the screen when
 *  there is more than one.
 *
 *  The systems are the Windows boot options PlatformSyncWindowsBootOptions
 *  found this boot ("Windows 11 (NVMe)" ...) and "Armbian (U-Boot)" when it
 *  is listed, in BootOrder order.  With two or more, at the end of
 *  AfterConsole, the picker lists them for OsPickerTimeout seconds
 *  (RK3576 Platform Configuration > Boot > OS Selection Timeout, read
 *  through PcdOsPickerTimeout, default 3, 0 = never shown), with the
 *  default highlighted: the first entry of BootOrder, which DefaultBoot.c
 *  and "Default Boot Entry" put there.
 *
 *    - Up/Down (a drag on the touch screen) move, Enter (a tap) starts the
 *      highlighted one, 1 to 9 start that one; any key stops the countdown;
 *    - Esc (two fingers), F2, F1, F4 and F9 leave the picker: the boot
 *      manager then does what the key does there (Setup, Shell, MaskROM,
 *      Reset All Settings) and otherwise counts down as usual;
 *    - at the end of the countdown the default starts.
 *
 *  It takes the place of the countdown: what it starts is started from
 *  here.  A choice does not change the default (BootOrder is not touched),
 *  so the next boot offers the default again.  When what was started comes
 *  back (an error, or an application that returns), the boot manager goes
 *  on as it would have without the picker.
 *
 *  Not shown when BootNext is set (an OS's "restart to", or a tool that
 *  boots something once), when OsIndications asks for setup, or when a
 *  setup or boot hotkey was typed before it appeared.
 *
 *  English only, as the setup menus.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Guid/GlobalVariable.h>
#include <Library/BaseLib.h>
#include <Library/BootLogoLib.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextOut.h>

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
#define PICKER_NO_DEFAULT   MAX_UINTN

typedef struct {
  EFI_BOOT_MANAGER_LOAD_OPTION    *Option;    // in the Options array
} PICKER_SYSTEM;

STATIC CONST CHAR16  *mHeader[] = {
  L"Choose the system to start",
  L"",
};

STATIC CONST CHAR16  *mFooter[] = {
  L"",
  L"Change the default in Setup: RK3576 Platform Configuration > Boot.",
};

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

STATIC
VOID
PickerDraw (
  IN PICKER_SYSTEM  *Systems,
  IN UINTN          SystemCount,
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
  CHAR16                           Line[128];
  CHAR16                           Name[64];
  UINTN                            Index;
  UINTN                            Y;

  Out = gST->ConOut;
  Y   = Row;
  for (Index = 0; Index < ARRAY_SIZE (mHeader); Index++) {
    Out->SetCursorPosition (Out, Column, Y++);
    Out->SetAttribute (Out, EFI_TEXT_ATTR ((Index == 0) ? EFI_WHITE : EFI_LIGHTGRAY, EFI_BLACK));
    UnicodeSPrint (Line, sizeof (Line), L"%-*s", Width, mHeader[Index]);
    Out->OutputString (Out, Line);
  }

  for (Index = 0; Index < SystemCount; Index++) {
    Out->SetCursorPosition (Out, Column, Y++);
    Out->SetAttribute (Out, (Index == Choice) ? EFI_TEXT_ATTR (EFI_BLACK, EFI_LIGHTGRAY) : EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
    StrnCpyS (Name, ARRAY_SIZE (Name), Systems[Index].Option->Description, ARRAY_SIZE (Name) - 1);
    UnicodeSPrint (
      Line,
      sizeof (Line),
      L"  %c %d. %-*s%-9s",
      (Index == Choice) ? L'>' : L' ',
      (INT32)Index + 1,
      (Width > 8 + 9) ? Width - 8 - 9 : 1,
      Name,
      (Index == Default) ? L"(default)" : L""
      );
    Out->OutputString (Out, Line);
  }

  Out->SetAttribute (Out, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  for (Index = 0; Index < ARRAY_SIZE (mFooter); Index++) {
    Out->SetCursorPosition (Out, Column, Y++);
    UnicodeSPrint (Line, sizeof (Line), L"%-*s", Width, mFooter[Index]);
    Out->OutputString (Out, Line);
  }

  Out->SetCursorPosition (Out, Column, Y++);
  UnicodeSPrint (Line, sizeof (Line), L"%-*s", Width, L"Up/Down (drag) to move, Enter (tap) to start, Esc (two fingers) for Setup.");
  Out->OutputString (Out, Line);

  Out->SetCursorPosition (Out, Column, Y++);
  if (Counting && (Default != PICKER_NO_DEFAULT)) {
    StrnCpyS (Name, ARRAY_SIZE (Name), Systems[Default].Option->Description, ARRAY_SIZE (Name) - 1);
    UnicodeSPrint (Line, sizeof (Line), L"Starting %s in %u s. %-*s", Name, (UINT32)SecondsLeft, Width, L"");
  } else if (Counting) {
    UnicodeSPrint (Line, sizeof (Line), L"Going on to the boot menu in %u s. %-*s", (UINT32)SecondsLeft, Width, L"");
  } else {
    UnicodeSPrint (Line, sizeof (Line), L"%-*s", Width, L"");
  }

  Line[MIN (Width, ARRAY_SIZE (Line) - 1)] = L'\0';
  Out->OutputString (Out, Line);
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

VOID
PlatformPickOs (
  VOID
  )
{
  EFI_STATUS                       Status;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *Out;
  EFI_BOOT_MANAGER_LOAD_OPTION     *Options;
  UINTN                            Count;
  PICKER_SYSTEM                    Systems[PICKER_MAX_SYSTEMS];
  UINTN                            SystemCount;
  UINTN                            First;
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
  UINTN                            Which;
  UINT32                           Number;
  UINT32                           Action;
  EFI_EVENT                        Timer;
  EFI_EVENT                        Events[2];
  EFI_INPUT_KEY                    Key;
  BOOLEAN                          Counting;
  BOOLEAN                          Leave;
  BOOLEAN                          Hotkey;

  Timeout = PickerTimeout ();
  if ((Timeout == 0) || (gST->ConIn == NULL) || (gST->ConOut == NULL)) {
    DEBUG ((DEBUG_INFO, "%a: off\n", __func__));
    return;
  }

  Options     = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  SystemCount = 0;
  for (Index = 0; (Index < Count) && (SystemCount < PICKER_MAX_SYSTEMS); Index++) {
    if ((Options[Index].Attributes & LOAD_OPTION_HIDDEN) != 0) {
      continue;
    }

    if (  PlatformIsArmbianOnceOption (&Options[Index])
       || (((Options[Index].Attributes & LOAD_OPTION_ACTIVE) != 0) && PlatformIsWindowsOption (&Options[Index])))
    {
      Systems[SystemCount++].Option = &Options[Index];
    }
  }

  Hotkey = PickerFlushKeys ();
  if (!WbpPickerShown ((wbp_u32)Timeout, (wbp_u32)SystemCount, PickerHasBootNext (), PickerToFirmwareUi (), Hotkey)) {
    DEBUG ((
      DEBUG_INFO,
      "%a: not shown (%u systems%a%a)\n",
      __func__,
      (UINT32)SystemCount,
      PickerHasBootNext () ? ", BootNext set" : "",
      Hotkey ? ", a hotkey was typed" : ""
      ));
    EfiBootManagerFreeLoadOptions (Options, Count);
    return;
  }

  //
  // The default: the system the boot order would start.
  //
  First   = PickerFirstInOrder (Options, Count);
  Default = PICKER_NO_DEFAULT;
  for (Index = 0; Index < SystemCount; Index++) {
    if ((First < Count) && (Systems[Index].Option == &Options[First])) {
      Default = Index;
      break;
    }
  }

  Out = gST->ConOut;
  if (EFI_ERROR (Out->QueryMode (Out, Out->Mode->Mode, &Columns, &Rows))) {
    Columns = 80;
    Rows    = 25;
  }

  Width  = MIN (Columns > 2 ? Columns - 2 : Columns, 78);
  Column = (Columns - Width) / 2;
  Row    = ARRAY_SIZE (mHeader) + SystemCount + ARRAY_SIZE (mFooter) + 2;
  Row    = (Rows > Row) ? (Rows - Row) / 2 : 0;

  Status = gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &Timer);
  if (EFI_ERROR (Status)) {
    EfiBootManagerFreeLoadOptions (Options, Count);
    return;
  }

  gBS->SetTimer (Timer, TimerPeriodic, EFI_TIMER_PERIOD_SECONDS (1));
  Events[0] = gST->ConIn->WaitForKey;
  Events[1] = Timer;

  Out->EnableCursor (Out, FALSE);
  PickerClear ();

  Choice      = (Default != PICKER_NO_DEFAULT) ? Default : 0;
  SecondsLeft = Timeout;
  Counting    = TRUE;
  Leave       = FALSE;
  Start       = PICKER_NO_DEFAULT;
  DEBUG ((DEBUG_INFO, "%a: %u systems, default %d, %u s\n", __func__, (UINT32)SystemCount, (Default == PICKER_NO_DEFAULT) ? -1 : (INT32)Default, (UINT32)Timeout));

  while (!Leave && (Start == PICKER_NO_DEFAULT)) {
    PickerDraw (Systems, SystemCount, Default, Choice, Column, Row, Width, SecondsLeft, Counting);
    if (EFI_ERROR (gBS->WaitForEvent (2, Events, &Which))) {
      Leave = TRUE;
      break;
    }

    if (Which == 1) {
      if (Counting && (--SecondsLeft == 0)) {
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

    Counting = FALSE;
    Action   = WbpPickerKey (Key.ScanCode, Key.UnicodeChar, (wbp_u32)SystemCount, &Number);
    switch (Action) {
      case WBP_KEY_UP:
        Choice = (Choice == 0) ? SystemCount - 1 : Choice - 1;
        break;
      case WBP_KEY_DOWN:
        Choice = (Choice + 1 == SystemCount) ? 0 : Choice + 1;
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
        break;
    }
  }

  gBS->CloseEvent (Timer);
  PickerClear ();

  if (Start == PICKER_NO_DEFAULT) {
    //
    // Back to the boot manager's screen: its hotkey service has the key
    // that was pressed, and otherwise it counts down as usual.
    //
    DEBUG ((DEBUG_INFO, "%a: left to the boot manager\n", __func__));
    BootLogoEnableLogo ();
    EfiBootManagerFreeLoadOptions (Options, Count);
    return;
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: starting Boot%04x \"%s\"%a\n",
    __func__,
    (UINT32)Systems[Start].Option->OptionNumber,
    Systems[Start].Option->Description,
    (Start == Default) ? " (the default)" : ""
    ));
  EfiBootManagerBoot (Systems[Start].Option);
  DEBUG ((DEBUG_INFO, "%a: Boot%04x came back: %r\n", __func__, (UINT32)Systems[Start].Option->OptionNumber, Systems[Start].Option->Status));

  PickerClear ();
  EfiBootManagerFreeLoadOptions (Options, Count);
}
