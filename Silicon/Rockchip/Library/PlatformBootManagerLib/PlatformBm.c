/** @file
  Implementation for PlatformBootManagerLib library class interfaces.

  Copyright (c) 2023-2024, Mario Bălănică <mariobalanica02@gmail.com>
  Copyright (C) 2015-2016, Red Hat, Inc.
  Copyright (c) 2014 - 2021, ARM Ltd. All rights reserved.<BR>
  Copyright (c) 2004 - 2018, Intel Corporation. All rights reserved.<BR>
  Copyright (c) 2016, Linaro Ltd. All rights reserved.<BR>
  Copyright (c) 2021, Semihalf All rights reserved.<BR>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <IndustryStandard/Pci22.h>
#include <IndustryStandard/SmBios.h>
#include <Protocol/Smbios.h>
#include <Library/ArmbianOnceLib.h>
#include <Library/BootEntryLib.h>
#include <Library/BootLogoLib.h>
#include <Library/CapsuleLib.h>
#include <Guid/GlobalVariable.h>
#include <Guid/MdeModuleHii.h>
#include <Library/DevicePathLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/HiiLib.h>
#include <Library/HobLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/AbsolutePointer.h>
#include <Protocol/BootManagerPolicy.h>
#include <Protocol/DevicePath.h>
#include <Protocol/EsrtManagement.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/PciIo.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/PlatformBootManager.h>
#include <Protocol/SimpleTextIn.h>
#include <Guid/BootDiscoveryPolicy.h>
#include <Guid/EventGroup.h>
#include <Guid/NonDiscoverableDevice.h>
#include <Guid/TtyTerm.h>
#include <Guid/SerialPortLibVendor.h>
#include <Protocol/FirmwareVolume2.h>

#include "PlatformBm.h"
#include "BootProgress.h"

#define BOOT_PROMPT  L"Setup (ESC/F2)   Shell (F1)   Reset to MaskROM (F4)   Continue (Enter)"
//
// The same with a touch screen that types keys (TouchKeysDxe on the
// TaishanPi 3M): what the fingers do goes into the prompt, since a board
// with a screen may have no keyboard at all.
//
#define BOOT_PROMPT_TOUCH  L"Setup (ESC/F2, or two fingers)   Shell (F1)   MaskROM (F4)   Continue (Enter, or tap)"

//
// The two prompts above are what the serial console gets, through Print (),
// which cannot draw Chinese.  The copy under the logo comes from
// PlatformBmStrings.uni instead, in the language being shown.
//
extern UINT8  PlatformBootManagerLibStrings[];

STATIC EFI_GUID  mPlatformBmStringsGuid = {
  0x49e466f8, 0x3197, 0x4e68, { 0x94, 0x6d, 0xd6, 0x7e, 0xb1, 0x8e, 0x00, 0x7e }
};

/**
  The HII handle of PlatformBmStrings.uni, added to the HII database the
  first time it is asked for.  NULL when that failed.
**/
EFI_HII_HANDLE
PlatformBmStrings (
  VOID
  )
{
  STATIC EFI_HII_HANDLE  HiiHandle;

  if (HiiHandle == NULL) {
    HiiHandle = HiiAddPackages (&mPlatformBmStringsGuid, NULL, PlatformBootManagerLibStrings, NULL);
  }

  return HiiHandle;
}

/**
  Is there a touch screen that acts as a keyboard?  It is the one device
  that is both a text input and an absolute pointer; the console splitter's
  own handle has both too and is left out.
**/
BOOLEAN
PlatformHasTouchKeys (
  VOID
  )
{
  STATIC BOOLEAN  Known;
  STATIC BOOLEAN  Present;
  EFI_HANDLE      *Handles;
  UINTN           Count;
  UINTN           Index;
  VOID            *Interface;

  if (Known) {
    return Present;
  }

  Known = TRUE;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiAbsolutePointerProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }

  for (Index = 0; Index < Count; Index++) {
    if ((Handles[Index] != gST->ConsoleInHandle) &&
        !EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiSimpleTextInProtocolGuid, &Interface)))
    {
      Present = TRUE;
      break;
    }
  }

  FreePool (Handles);
  return Present;
}

/**
  The boot prompt for under the logo, in the platform language.

  PlatformBmUpdateProgress () centres its title as StrLen () narrow cells.  A
  wide character takes two, and the \wide / \narrow markers take none, so
  the string is given as many leading NARROW_CHARs (drawn as nothing) as it
  has wide characters beyond its markers, and is centred again.

  @return The prompt.  Never NULL; falls back to the English literals.
**/
STATIC
CONST CHAR16 *
PlatformBmLogoPrompt (
  VOID
  )
{
  STATIC CHAR16   *Prompt;
  EFI_HII_HANDLE  HiiHandle;
  CHAR16          *Text;
  UINTN           Index;
  UINTN           Wide;
  UINTN           Markers;
  UINTN           Pad;
  BOOLEAN         InWide;

  if (Prompt != NULL) {
    return Prompt;
  }

  HiiHandle = PlatformBmStrings ();
  Text      = NULL;
  if (HiiHandle != NULL) {
    Text = HiiGetString (
             HiiHandle,
             PlatformHasTouchKeys () ? STRING_TOKEN (STR_BOOT_PROMPT_TOUCH) : STRING_TOKEN (STR_BOOT_PROMPT),
             NULL
             );
  }

  if (Text == NULL) {
    return PlatformHasTouchKeys () ? BOOT_PROMPT_TOUCH : BOOT_PROMPT;
  }

  Wide    = 0;
  Markers = 0;
  InWide  = FALSE;
  for (Index = 0; Text[Index] != L'\0'; Index++) {
    if ((Text[Index] == WIDE_CHAR) || (Text[Index] == NARROW_CHAR)) {
      InWide = (BOOLEAN)(Text[Index] == WIDE_CHAR);
      Markers++;
    } else if (InWide) {
      Wide++;
    }
  }

  Pad    = (Wide > Markers) ? Wide - Markers : 0;
  Prompt = AllocatePool ((Pad + Index + 1) * sizeof (CHAR16));
  if (Prompt == NULL) {
    FreePool (Text);
    return PlatformHasTouchKeys () ? BOOT_PROMPT_TOUCH : BOOT_PROMPT;
  }

  for (Index = 0; Index < Pad; Index++) {
    Prompt[Index] = NARROW_CHAR;
  }

  StrCpyS (&Prompt[Pad], StrLen (Text) + 1, Text);
  FreePool (Text);
  return Prompt;
}

//
// How long PlatformProbeArmbianOnce () waits for a slow disk: 3 s.
//
#define ARMBIAN_WAIT_STEP   (100 * 1000)
#define ARMBIAN_WAIT_TRIES  30

//
// "Armbian (U-Boot)" is the only system there is: PlatformDemoteBootOptions ()
// keeps it behind everything but the network.
//
STATIC BOOLEAN  mArmbianLast;

#define DP_NODE_LEN(Type)  { (UINT8)sizeof (Type), (UINT8)(sizeof (Type) >> 8) }

#pragma pack (1)
typedef struct {
  VENDOR_DEVICE_PATH            SerialDxe;
  UART_DEVICE_PATH              Uart;
  VENDOR_DEFINED_DEVICE_PATH    TermType;
  EFI_DEVICE_PATH_PROTOCOL      End;
} PLATFORM_SERIAL_CONSOLE;
#pragma pack ()

STATIC PLATFORM_SERIAL_CONSOLE  mSerialConsole = {
  //
  // VENDOR_DEVICE_PATH SerialDxe
  //
  {
    { HARDWARE_DEVICE_PATH,  HW_VENDOR_DP, DP_NODE_LEN (VENDOR_DEVICE_PATH) },
    EDKII_SERIAL_PORT_LIB_VENDOR_GUID
  },

  //
  // UART_DEVICE_PATH Uart
  //
  {
    { MESSAGING_DEVICE_PATH, MSG_UART_DP,  DP_NODE_LEN (UART_DEVICE_PATH)   },
    0,                                      // Reserved
    0,                                      // BaudRate
    0,                                      // DataBits
    0,                                      // Parity
    0,                                      // StopBits
  },

  //
  // VENDOR_DEFINED_DEVICE_PATH TermType
  //
  {
    {
      MESSAGING_DEVICE_PATH, MSG_VENDOR_DP,
      DP_NODE_LEN (VENDOR_DEFINED_DEVICE_PATH)
    }
    //
    // Guid to be filled in dynamically
    //
  },

  //
  // EFI_DEVICE_PATH_PROTOCOL End
  //
  {
    END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE,
    DP_NODE_LEN (EFI_DEVICE_PATH_PROTOCOL)
  }
};

#pragma pack (1)
typedef struct {
  USB_CLASS_DEVICE_PATH       Keyboard;
  EFI_DEVICE_PATH_PROTOCOL    End;
} PLATFORM_USB_KEYBOARD;
#pragma pack ()

STATIC PLATFORM_USB_KEYBOARD  mUsbKeyboard = {
  //
  // USB_CLASS_DEVICE_PATH Keyboard
  //
  {
    {
      MESSAGING_DEVICE_PATH, MSG_USB_CLASS_DP,
      DP_NODE_LEN (USB_CLASS_DEVICE_PATH)
    },
    0xFFFF, // VendorId: any
    0xFFFF, // ProductId: any
    3,      // DeviceClass: HID
    1,      // DeviceSubClass: boot
    1       // DeviceProtocol: keyboard
  },

  //
  // EFI_DEVICE_PATH_PROTOCOL End
  //
  {
    END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE,
    DP_NODE_LEN (EFI_DEVICE_PATH_PROTOCOL)
  }
};

/**
  Check if the handle satisfies a particular condition.

  @param[in] Handle      The handle to check.
  @param[in] ReportText  A caller-allocated string passed in for reporting
                         purposes. It must never be NULL.

  @retval TRUE   The condition is satisfied.
  @retval FALSE  Otherwise. This includes the case when the condition could not
                 be fully evaluated due to an error.
**/
typedef
BOOLEAN
(EFIAPI *FILTER_FUNCTION)(
  IN EFI_HANDLE   Handle,
  IN CONST CHAR16 *ReportText
  );

/**
  Process a handle.

  @param[in] Handle      The handle to process.
  @param[in] ReportText  A caller-allocated string passed in for reporting
                         purposes. It must never be NULL.
**/
typedef
VOID
(EFIAPI *CALLBACK_FUNCTION)(
  IN EFI_HANDLE   Handle,
  IN CONST CHAR16 *ReportText
  );

/**
  Locate all handles that carry the specified protocol, filter them with a
  callback function, and pass each handle that passes the filter to another
  callback.

  @param[in] ProtocolGuid  The protocol to look for.

  @param[in] Filter        The filter function to pass each handle to. If this
                           parameter is NULL, then all handles are processed.

  @param[in] Process       The callback function to pass each handle to that
                           clears the filter.
**/
STATIC
VOID
FilterAndProcess (
  IN EFI_GUID           *ProtocolGuid,
  IN FILTER_FUNCTION    Filter         OPTIONAL,
  IN CALLBACK_FUNCTION  Process
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  *Handles;
  UINTN       NoHandles;
  UINTN       Idx;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  ProtocolGuid,
                  NULL /* SearchKey */,
                  &NoHandles,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    //
    // This is not an error, just an informative condition.
    //
    DEBUG ((
      DEBUG_VERBOSE,
      "%a: %g: %r\n",
      __FUNCTION__,
      ProtocolGuid,
      Status
      ));
    return;
  }

  ASSERT (NoHandles > 0);
  for (Idx = 0; Idx < NoHandles; ++Idx) {
    CHAR16         *DevicePathText;
    STATIC CHAR16  Fallback[] = L"<device path unavailable>";

    //
    // The ConvertDevicePathToText() function handles NULL input transparently.
    //
    DevicePathText = ConvertDevicePathToText (
                       DevicePathFromHandle (Handles[Idx]),
                       FALSE, // DisplayOnly
                       FALSE  // AllowShortcuts
                       );
    if (DevicePathText == NULL) {
      DevicePathText = Fallback;
    }

    if ((Filter == NULL) || Filter (Handles[Idx], DevicePathText)) {
      Process (Handles[Idx], DevicePathText);
    }

    if (DevicePathText != Fallback) {
      FreePool (DevicePathText);
    }
  }

  gBS->FreePool (Handles);
}

/**
  This FILTER_FUNCTION checks if a handle corresponds to a PCI display device.
**/
STATIC
BOOLEAN
EFIAPI
IsPciDisplay (
  IN EFI_HANDLE    Handle,
  IN CONST CHAR16  *ReportText
  )
{
  EFI_STATUS           Status;
  EFI_PCI_IO_PROTOCOL  *PciIo;
  PCI_TYPE00           Pci;

  Status = gBS->HandleProtocol (
                  Handle,
                  &gEfiPciIoProtocolGuid,
                  (VOID **)&PciIo
                  );
  if (EFI_ERROR (Status)) {
    //
    // This is not an error worth reporting.
    //
    return FALSE;
  }

  Status = PciIo->Pci.Read (
                        PciIo,
                        EfiPciIoWidthUint32,
                        0 /* Offset */,
                        sizeof Pci / sizeof (UINT32),
                        &Pci
                        );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: %s: %r\n", __FUNCTION__, ReportText, Status));
    return FALSE;
  }

  return IS_PCI_DISPLAY (&Pci);
}

/**
  This FILTER_FUNCTION checks if a handle corresponds to a non-discoverable
  USB host controller.
**/
STATIC
BOOLEAN
EFIAPI
IsUsbHost (
  IN EFI_HANDLE    Handle,
  IN CONST CHAR16  *ReportText
  )
{
  NON_DISCOVERABLE_DEVICE  *Device;
  EFI_STATUS               Status;

  Status = gBS->HandleProtocol (
                  Handle,
                  &gEdkiiNonDiscoverableDeviceProtocolGuid,
                  (VOID **)&Device
                  );
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  if (CompareGuid (Device->Type, &gEdkiiNonDiscoverableUhciDeviceGuid) ||
      CompareGuid (Device->Type, &gEdkiiNonDiscoverableEhciDeviceGuid) ||
      CompareGuid (Device->Type, &gEdkiiNonDiscoverableXhciDeviceGuid))
  {
    return TRUE;
  }

  return FALSE;
}

/**
  This CALLBACK_FUNCTION attempts to connect a handle non-recursively, asking
  the matching driver to produce all first-level child handles.
**/
STATIC
VOID
EFIAPI
Connect (
  IN EFI_HANDLE    Handle,
  IN CONST CHAR16  *ReportText
  )
{
  EFI_STATUS  Status;

  Status = gBS->ConnectController (
                  Handle, // ControllerHandle
                  NULL,   // DriverImageHandle
                  NULL,   // RemainingDevicePath -- produce all children
                  FALSE   // Recursive
                  );
  DEBUG ((
    EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_VERBOSE,
    "%a: %s: %r\n",
    __FUNCTION__,
    ReportText,
    Status
    ));
}

/**
  This CALLBACK_FUNCTION retrieves the EFI_DEVICE_PATH_PROTOCOL from the
  handle, and adds it to ConOut and ErrOut.
**/
STATIC
VOID
EFIAPI
AddOutput (
  IN EFI_HANDLE    Handle,
  IN CONST CHAR16  *ReportText
  )
{
  EFI_STATUS                Status;
  EFI_DEVICE_PATH_PROTOCOL  *DevicePath;

  DevicePath = DevicePathFromHandle (Handle);
  if (DevicePath == NULL) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: %s: handle %p: device path not found\n",
      __FUNCTION__,
      ReportText,
      Handle
      ));
    return;
  }

  Status = EfiBootManagerUpdateConsoleVariable (ConOut, DevicePath, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: %s: adding to ConOut: %r\n",
      __FUNCTION__,
      ReportText,
      Status
      ));
    return;
  }

  Status = EfiBootManagerUpdateConsoleVariable (ErrOut, DevicePath, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: %s: adding to ErrOut: %r\n",
      __FUNCTION__,
      ReportText,
      Status
      ));
    return;
  }

  DEBUG ((
    DEBUG_VERBOSE,
    "%a: %s: added to ConOut and ErrOut\n",
    __FUNCTION__,
    ReportText
    ));
}

/**
  TRUE if the firmware volume this driver came from has the file FileGuid.
**/
STATIC
BOOLEAN
PlatformFvHasFile (
  CONST EFI_GUID  *FileGuid
  )
{
  EFI_STATUS                     Status;
  EFI_LOADED_IMAGE_PROTOCOL      *LoadedImage;
  EFI_FIRMWARE_VOLUME2_PROTOCOL  *Fv;
  EFI_FV_FILETYPE                FileType;
  EFI_FV_FILE_ATTRIBUTES         Attributes;
  UINTN                          Size;
  UINT32                         AuthenticationStatus;

  Status = gBS->HandleProtocol (gImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedImage);
  if (!EFI_ERROR (Status)) {
    Status = gBS->HandleProtocol (LoadedImage->DeviceHandle, &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv);
  }

  if (!EFI_ERROR (Status)) {
    Status = Fv->ReadFile (Fv, FileGuid, NULL, &Size, &FileType, &Attributes, &AuthenticationStatus);
  }

  return !EFI_ERROR (Status);
}

/**
  The path of the application FileGuid in the firmware volume this is in, to be
  freed by the caller.
**/
STATIC
EFI_DEVICE_PATH_PROTOCOL *
PlatformFvFilePath (
  IN CONST EFI_GUID  *FileGuid
  )
{
  EFI_STATUS                         Status;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH  FileNode;
  EFI_LOADED_IMAGE_PROTOCOL          *LoadedImage;
  EFI_DEVICE_PATH_PROTOCOL           *DevicePath;

  Status = gBS->HandleProtocol (
                  gImageHandle,
                  &gEfiLoadedImageProtocolGuid,
                  (VOID **)&LoadedImage
                  );
  ASSERT_EFI_ERROR (Status);

  EfiInitializeFwVolDevicepathNode (&FileNode, FileGuid);
  DevicePath = DevicePathFromHandle (LoadedImage->DeviceHandle);
  ASSERT (DevicePath != NULL);
  DevicePath = AppendDevicePathNode (
                 DevicePath,
                 (EFI_DEVICE_PATH_PROTOCOL *)&FileNode
                 );
  ASSERT (DevicePath != NULL);
  return DevicePath;
}

STATIC
VOID
PlatformRegisterFvBootOption (
  CONST EFI_GUID  *FileGuid,
  CHAR16          *Description,
  UINT32          Attributes,
  EFI_INPUT_KEY   *Key
  )
{
  EFI_STATUS                         Status;
  INTN                               OptionIndex;
  EFI_BOOT_MANAGER_LOAD_OPTION       NewOption;
  EFI_BOOT_MANAGER_LOAD_OPTION       *BootOptions;
  UINTN                              BootOptionCount;
  EFI_DEVICE_PATH_PROTOCOL           *DevicePath;

  DevicePath = PlatformFvFilePath (FileGuid);

  Status = EfiBootManagerInitializeLoadOption (
             &NewOption,
             LoadOptionNumberUnassigned,
             LoadOptionTypeBoot,
             Attributes,
             Description,
             DevicePath,
             NULL,
             0
             );
  ASSERT_EFI_ERROR (Status);
  FreePool (DevicePath);

  BootOptions = EfiBootManagerGetLoadOptions (
                  &BootOptionCount,
                  LoadOptionTypeBoot
                  );

  OptionIndex = EfiBootManagerFindLoadOption (
                  &NewOption,
                  BootOptions,
                  BootOptionCount
                  );

  if (OptionIndex == -1) {
    //
    // Not an assert, which stops the board: a full or damaged variable store
    // can refuse this at every start, and setup is where it is put right.
    //
    Status = EfiBootManagerAddLoadOptionVariable (&NewOption, MAX_UINTN);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "%a: could not add \"%s\": %r\n", __func__, Description, Status));
    } else if (Key != NULL) {
      Status = EfiBootManagerAddKeyOptionVariable (
                 NULL,
                 (UINT16)NewOption.OptionNumber,
                 0,
                 Key,
                 NULL
                 );
      if (EFI_ERROR (Status) && (Status != EFI_ALREADY_STARTED)) {
        DEBUG ((DEBUG_ERROR, "%a: no key for \"%s\": %r\n", __func__, Description, Status));
      }
    }
  }

  EfiBootManagerFreeLoadOption (&NewOption);
  EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);
}

STATIC
VOID
GetPlatformOptions (
  VOID
  )
{
  EFI_STATUS                      Status;
  EFI_BOOT_MANAGER_LOAD_OPTION    *CurrentBootOptions;
  EFI_BOOT_MANAGER_LOAD_OPTION    *BootOptions;
  EFI_INPUT_KEY                   *BootKeys;
  PLATFORM_BOOT_MANAGER_PROTOCOL  *PlatformBootManager;
  UINTN                           CurrentBootOptionCount;
  UINTN                           Index;
  UINTN                           BootCount;

  Status = gBS->LocateProtocol (
                  &gPlatformBootManagerProtocolGuid,
                  NULL,
                  (VOID **)&PlatformBootManager
                  );
  if (EFI_ERROR (Status)) {
    return;
  }

  Status = PlatformBootManager->GetPlatformBootOptionsAndKeys (
                                  &BootCount,
                                  &BootOptions,
                                  &BootKeys
                                  );
  if (EFI_ERROR (Status)) {
    return;
  }

  //
  // Fetch the existent boot options. If there are none, CurrentBootCount
  // will be zeroed.
  //
  CurrentBootOptions = EfiBootManagerGetLoadOptions (
                         &CurrentBootOptionCount,
                         LoadOptionTypeBoot
                         );
  //
  // Process the platform boot options.
  //
  for (Index = 0; Index < BootCount; Index++) {
    INTN   Match;
    UINTN  BootOptionNumber;

    //
    // If there are any preexistent boot options, and the subject platform boot
    // option is already among them, then don't try to add it. Just get its
    // assigned boot option number so we can associate a hotkey with it. Note
    // that EfiBootManagerFindLoadOption() deals fine with (CurrentBootOptions
    // == NULL) if (CurrentBootCount == 0).
    //
    Match = EfiBootManagerFindLoadOption (
              &BootOptions[Index],
              CurrentBootOptions,
              CurrentBootOptionCount
              );
    if (Match >= 0) {
      BootOptionNumber = CurrentBootOptions[Match].OptionNumber;
    } else {
      //
      // Add the platform boot options as a new one, at the end of the boot
      // order. Note that if the platform provided this boot option with an
      // unassigned option number, then the below function call will assign a
      // number.
      //
      Status = EfiBootManagerAddLoadOptionVariable (
                 &BootOptions[Index],
                 MAX_UINTN
                 );
      if (EFI_ERROR (Status)) {
        DEBUG ((
          DEBUG_ERROR,
          "%a: failed to register \"%s\": %r\n",
          __FUNCTION__,
          BootOptions[Index].Description,
          Status
          ));
        continue;
      }

      BootOptionNumber = BootOptions[Index].OptionNumber;
    }

    //
    // Register a hotkey with the boot option, if requested.
    //
    if (BootKeys[Index].UnicodeChar == L'\0') {
      continue;
    }

    Status = EfiBootManagerAddKeyOptionVariable (
               NULL,
               BootOptionNumber,
               0,
               &BootKeys[Index],
               NULL
               );
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: failed to register hotkey for \"%s\": %r\n",
        __FUNCTION__,
        BootOptions[Index].Description,
        Status
        ));
    }
  }

  EfiBootManagerFreeLoadOptions (CurrentBootOptions, CurrentBootOptionCount);
  EfiBootManagerFreeLoadOptions (BootOptions, BootCount);
  FreePool (BootKeys);
}

/**
  Remove all MemoryMapped(...)/FvFile(...) and Fv(...)/FvFile(...) boot options
  whose device paths do not resolve exactly to an FvFile in the system.

  This removes any boot options that point to binaries built into the firmware
  and have become stale due to any of the following:
  - DXEFV's base address or size changed (historical),
  - DXEFV's FvNameGuid changed,
  - the FILE_GUID of the pointed-to binary changed,
  - the referenced binary is no longer built into the firmware.

  EfiBootManagerFindLoadOption() used in PlatformRegisterFvBootOption() only
  avoids exact duplicates.
**/
VOID
RemoveStaleFvFileOptions (
  VOID
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  *BootOptions;
  UINTN                         BootOptionCount;
  UINTN                         Index;

  BootOptions = EfiBootManagerGetLoadOptions (
                  &BootOptionCount,
                  LoadOptionTypeBoot
                  );

  for (Index = 0; Index < BootOptionCount; ++Index) {
    EFI_DEVICE_PATH_PROTOCOL  *Node1, *Node2, *SearchNode;
    EFI_STATUS                Status;
    EFI_HANDLE                FvHandle;

    //
    // If the device path starts with neither MemoryMapped(...) nor Fv(...),
    // then keep the boot option.
    //
    Node1 = BootOptions[Index].FilePath;
    if (!((DevicePathType (Node1) == HARDWARE_DEVICE_PATH) &&
          (DevicePathSubType (Node1) == HW_MEMMAP_DP)) &&
        !((DevicePathType (Node1) == MEDIA_DEVICE_PATH) &&
          (DevicePathSubType (Node1) == MEDIA_PIWG_FW_VOL_DP)))
    {
      continue;
    }

    //
    // If the second device path node is not FvFile(...), then keep the boot
    // option.
    //
    Node2 = NextDevicePathNode (Node1);
    if ((DevicePathType (Node2) != MEDIA_DEVICE_PATH) ||
        (DevicePathSubType (Node2) != MEDIA_PIWG_FW_FILE_DP))
    {
      continue;
    }

    //
    // Locate the Firmware Volume2 protocol instance that is denoted by the
    // boot option. If this lookup fails (i.e., the boot option references a
    // firmware volume that doesn't exist), then we'll proceed to delete the
    // boot option.
    //
    SearchNode = Node1;
    Status     = gBS->LocateDevicePath (
                        &gEfiFirmwareVolume2ProtocolGuid,
                        &SearchNode,
                        &FvHandle
                        );

    if (!EFI_ERROR (Status)) {
      //
      // The firmware volume was found; now let's see if it contains the FvFile
      // identified by GUID.
      //
      EFI_FIRMWARE_VOLUME2_PROTOCOL      *FvProtocol;
      MEDIA_FW_VOL_FILEPATH_DEVICE_PATH  *FvFileNode;
      UINTN                              BufferSize;
      EFI_FV_FILETYPE                    FoundType;
      EFI_FV_FILE_ATTRIBUTES             FileAttributes;
      UINT32                             AuthenticationStatus;

      Status = gBS->HandleProtocol (
                      FvHandle,
                      &gEfiFirmwareVolume2ProtocolGuid,
                      (VOID **)&FvProtocol
                      );
      ASSERT_EFI_ERROR (Status);

      FvFileNode = (MEDIA_FW_VOL_FILEPATH_DEVICE_PATH *)Node2;
      //
      // Buffer==NULL means we request metadata only: BufferSize, FoundType,
      // FileAttributes.
      //
      Status = FvProtocol->ReadFile (
                             FvProtocol,
                             &FvFileNode->FvFileName, // NameGuid
                             NULL,                    // Buffer
                             &BufferSize,
                             &FoundType,
                             &FileAttributes,
                             &AuthenticationStatus
                             );
      if (!EFI_ERROR (Status)) {
        //
        // The FvFile was found. Keep the boot option.
        //
        continue;
      }
    }

    //
    // Delete the boot option.
    //
    Status = EfiBootManagerDeleteLoadOptionVariable (
               BootOptions[Index].OptionNumber,
               LoadOptionTypeBoot
               );
    DEBUG_CODE (
      CHAR16 *DevicePathString;

      DevicePathString = ConvertDevicePathToText (
                           BootOptions[Index].FilePath,
                           FALSE,
                           FALSE
                           );
      DEBUG ((
        EFI_ERROR (Status) ? DEBUG_WARN : DEBUG_VERBOSE,
        "%a: removing stale Boot#%04x %s: %r\n",
        __FUNCTION__,
        (UINT32)BootOptions[Index].OptionNumber,
        DevicePathString == NULL ? L"<unavailable>" : DevicePathString,
        Status
        ));
      if (DevicePathString != NULL) {
      FreePool (DevicePathString);
    }

      );
  }

  EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);
}

STATIC
VOID
PlatformRegisterOptionsAndKeys (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_INPUT_KEY                 Enter;
  EFI_INPUT_KEY                 F2;
  EFI_INPUT_KEY                 Esc;
  EFI_INPUT_KEY                 F1;
  EFI_INPUT_KEY                 F4;
  EFI_INPUT_KEY                 F9;
  EFI_BOOT_MANAGER_LOAD_OPTION  BootOption;

  GetPlatformOptions ();

  RemoveStaleFvFileOptions ();

  //
  // Register ENTER as CONTINUE key
  //
  Enter.ScanCode    = SCAN_NULL;
  Enter.UnicodeChar = CHAR_CARRIAGE_RETURN;
  Status            = EfiBootManagerRegisterContinueKeyOption (0, &Enter, NULL);
  ASSERT_EFI_ERROR (Status);

  //
  // Map F2 and ESC to Boot Manager Menu
  //
  F2.ScanCode     = SCAN_F2;
  F2.UnicodeChar  = CHAR_NULL;
  Esc.ScanCode    = SCAN_ESC;
  Esc.UnicodeChar = CHAR_NULL;
  Status          = EfiBootManagerGetBootManagerMenu (&BootOption);
  if (!EFI_ERROR (Status)) {
    Status = EfiBootManagerAddKeyOptionVariable (
               NULL,
               (UINT16)BootOption.OptionNumber,
               0,
               &F2,
               NULL
               );
    if (!EFI_ERROR (Status) || (Status == EFI_ALREADY_STARTED)) {
      Status = EfiBootManagerAddKeyOptionVariable (
                 NULL,
                 (UINT16)BootOption.OptionNumber,
                 0,
                 &Esc,
                 NULL
                 );
    }

    EfiBootManagerFreeLoadOption (&BootOption);
  }

  if (EFI_ERROR (Status) && (Status != EFI_ALREADY_STARTED)) {
    DEBUG ((DEBUG_ERROR, "%a: no keys for setup: %r\n", __func__, Status));
  }

  //
  // Register UEFI Shell
  //
  F1.ScanCode    = SCAN_F1;
  F1.UnicodeChar = CHAR_NULL;
  PlatformRegisterFvBootOption (&gUefiShellFileGuid, L"UEFI Shell", 0, &F1);

  //
  // Register Maskrom Reset
  //
  F4.ScanCode    = SCAN_F4;
  F4.UnicodeChar = CHAR_NULL;
  PlatformRegisterFvBootOption (&gRockchipMaskromResetFileGuid, L"Reset to MaskROM", 0, &F4);

  //
  // Register Reset All Settings.  F9 is the key firmware setups use for
  // "load defaults", and as a hotkey it works during the boot countdown from
  // a serial terminal too, for a board whose settings keep the screen or the
  // menu from coming up.  The application asks before it does anything.
  // A full reset erases this option and its key with everything else; this
  // code puts them back on the boot after.
  //
  F9.ScanCode    = SCAN_F9;
  F9.UnicodeChar = CHAR_NULL;
  PlatformRegisterFvBootOption (&gRockchipFullResetFileGuid, L"Reset All Settings", 0, &F9);

  //
  // "Armbian (U-Boot)" is not registered here: it depends on the disks,
  // which are connected later (PlatformSyncArmbianOnceOption).
  //
}

/**
  TRUE if Option boots FileGuid from a firmware volume (Fv(...)/FvFile(GUID),
  whatever its description or attributes).
**/
STATIC
BOOLEAN
IsFvFileOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option,
  IN CONST EFI_GUID                      *FileGuid
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;

  for (Node = Option->FilePath; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if (  (DevicePathType (Node) == MEDIA_DEVICE_PATH)
       && (DevicePathSubType (Node) == MEDIA_PIWG_FW_FILE_DP))
    {
      return CompareGuid (&((MEDIA_FW_VOL_FILEPATH_DEVICE_PATH *)Node)->FvFileName, FileGuid);
    }
  }

  return FALSE;
}

/**
  Move Boot#### OptionNumber from the front of BootOrder to its end, if it
  is at the front and not alone there.
**/
STATIC
VOID
PlatformKeepOptionOffFront (
  IN UINTN  OptionNumber
  )
{
  UINT16  *BootOrder;
  UINTN   Size;
  UINTN   Count;

  GetEfiGlobalVariable2 (EFI_BOOT_ORDER_VARIABLE_NAME, (VOID **)&BootOrder, &Size);
  if (BootOrder == NULL) {
    return;
  }

  Count = Size / sizeof (UINT16);
  if ((Count > 1) && (BootOrder[0] == OptionNumber)) {
    CopyMem (&BootOrder[0], &BootOrder[1], (Count - 1) * sizeof (UINT16));
    BootOrder[Count - 1] = (UINT16)OptionNumber;
    gRT->SetVariable (
           EFI_BOOT_ORDER_VARIABLE_NAME,
           &gEfiGlobalVariableGuid,
           EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
           Size,
           BootOrder
           );
    DEBUG ((DEBUG_INFO, "%a: Boot%04x moved to the end of BootOrder\n", __func__, (UINT32)OptionNumber));
  }

  FreePool (BootOrder);
}

BOOLEAN
PlatformIsArmbianOnceOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  return IsFvFileOption (Option, &gRockchipArmbianOnceFileGuid);
}

/**
  Delete the entries whose partition is gone from the eMMC or the NVMe drive
  that is here (BootEntryLib).  After the Windows entries are synced, so that
  the disk of a new one is remembered, and before DefaultBoot.c, which then
  forgets a default that went with its partition.
**/
STATIC
VOID
PlatformDeleteGoneBootOptions (
  VOID
  )
{
  EFI_HANDLE  *Handles;
  UINTN       Count;

  //
  // RkFvbDxe marks the disk this firmware and its variables are on.
  //
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gRockchipFirmwareBootDeviceProtocolGuid, NULL, &Count, &Handles))) {
    BootEntryDeleteGone (NULL);
    return;
  }

  BootEntryDeleteGone ((Count == 1) ? Handles[0] : NULL);
  FreePool (Handles);
}

/**
  How many disks and partitions there are.
**/
STATIC
UINTN
PlatformBlockIoCount (
  VOID
  )
{
  EFI_HANDLE  *Handles;
  UINTN       Count;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles))) {
    return 0;
  }

  FreePool (Handles);
  return Count;
}

//
// What was found this boot: the drives with a system for U-Boot, in its
// order, the one it starts by itself (mUBootSystemCount: cannot be told), and
// the entries for them (ArmbianPlan.h).
//
STATIC BOOT_ENTRY_UBOOT_SYSTEM  mUBootSystems[BootEntryDriveMax];
STATIC UINTN                    mUBootSystemCount;
STATIC UINTN                    mUBootStarts;
STATIC UINT8                    mArmbianEntries[AP_DRIVE_MAX];
STATIC UINT32                   mArmbianEntryCount;

//
// The drive of the default Armbian while it is not here, else AP_DRIVE_ANY.
//
STATIC UINT8  mArmbianAway;

STATIC_ASSERT (AP_DRIVE_SD == BootEntryDriveSd, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_EMMC == BootEntryDriveEmmc, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_NVME == BootEntryDriveNvme, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_SATA == BootEntryDriveSata, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_USB == BootEntryDriveUsb, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_MAX == BootEntryDriveMax, "ArmbianPlan.h drives");

/**
  BootEntryUBootSystems () of the disks that are connected.  Reads only.
**/
STATIC
UINTN
PlatformUBootSystems (
  OUT BOOT_ENTRY_UBOOT_SYSTEM  *Systems
  )
{
  ARMBIAN_ONCE_DISK  Emmc;
  BOOLEAN            HasEmmc;

  HasEmmc = ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdDwcSdhciBaseAddress), &Emmc);
  return BootEntryUBootSystems (HasEmmc ? Emmc.DevicePath : NULL, Systems);
}

/**
  Is there a system for U-Boot on Drive (AP_DRIVE_*), now?
**/
STATIC
BOOLEAN
PlatformDriveHasUBootSystem (
  IN UINT8  Drive
  )
{
  BOOT_ENTRY_UBOOT_SYSTEM  Systems[BootEntryDriveMax];
  UINTN                    Count;

  for (Count = PlatformUBootSystems (Systems); Count != 0; Count--) {
    if ((UINT8)Systems[Count - 1].Drive == Drive) {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  Is Armbian the default, on a drive that is not here?  Status and Found are
  ArmbianOnceProbe ()'s.
**/
STATIC
BOOLEAN
PlatformDefaultArmbianIsAway (
  IN EFI_STATUS                Status,
  IN CONST ARMBIAN_ONCE_FOUND  *Found
  )
{
  return PlatformDefaultIsArmbian () &&
         !EFI_ERROR (Status) &&
         (Found->Spl == ArmbianOnceSplCommands) &&
         (PlatformDefaultArmbianDrive () != AP_DRIVE_ANY) &&
         !PlatformDriveHasUBootSystem (PlatformDefaultArmbianDrive ());
}

/**
  ArmbianOnceProbe (), with a second look when there is a U-Boot and no
  system for it, or not the default one: when not all disks were connected,
  and, with Armbian as the default, for a USB disk that needs some time after
  power on.
**/
STATIC
EFI_STATUS
PlatformProbeArmbianOnce (
  OUT ARMBIAN_ONCE_FOUND  *Found
  )
{
  EFI_STATUS  Status;
  UINTN       Tries;
  UINTN       Count;
  UINTN       Before;
  BOOLEAN     Wait;

  Status = ArmbianOnceProbe (Found);
  if (  (PcdGet32 (PcdBootDiscoveryPolicy) != BDP_CONNECT_ALL)
     && ((Status == EFI_NO_MEDIA) || PlatformDefaultArmbianIsAway (Status, Found)))
  {
    EfiBootManagerConnectAll ();
    Status = ArmbianOnceProbe (Found);
  }

  Wait = (BOOLEAN)(  ((Status == EFI_NO_MEDIA) && PlatformDefaultIsArmbian ())
                  || ((PlatformDefaultArmbianDrive () == AP_DRIVE_USB) && PlatformDefaultArmbianIsAway (Status, Found)));
  if (Wait) {
    DEBUG ((DEBUG_INFO, "%a: no system for U-Boot, waiting for a slow disk\n", __func__));
  }

  Before = PlatformBlockIoCount ();
  for (Tries = 0; Wait && (Tries < ARMBIAN_WAIT_TRIES); Tries++) {
    gBS->Stall (ARMBIAN_WAIT_STEP);
    Count = PlatformBlockIoCount ();
    if ((Count != Before) && BootEntryUBootSystemIsHere ()) {
      Status = EFI_SUCCESS;
      Wait   = (BOOLEAN)(  (PlatformDefaultArmbianDrive () == AP_DRIVE_USB)
                        && PlatformDefaultArmbianIsAway (Status, Found));
    }

    Before = Count;
  }

  return Status;
}

/**
  Look for the systems U-Boot starts, and decide on the entries.
**/
STATIC
VOID
PlatformFindUBootSystems (
  IN CONST ARMBIAN_ONCE_FOUND  *Found
  )
{
  BOOT_ENTRY_UBOOT_SYSTEM  System;
  UINT8                    Drive[BootEntryDriveMax];
  UINT8                    Sure[BootEntryDriveMax];
  UINTN                    Index;
  UINTN                    To;

  //
  // In the order this U-Boot looks at them, which depends on what it calls
  // the SD card and the eMMC.
  //
  mUBootSystemCount = PlatformUBootSystems (mUBootSystems);
  for (Index = 1; Index < mUBootSystemCount; Index++) {
    CopyMem (&System, &mUBootSystems[Index], sizeof (System));
    for (To = Index; (To > 0) && (ApRank (mUBootSystems[To - 1].Drive, &Found->Mmc) > ApRank (System.Drive, &Found->Mmc)); To--) {
      CopyMem (&mUBootSystems[To], &mUBootSystems[To - 1], sizeof (System));
    }

    CopyMem (&mUBootSystems[To], &System, sizeof (System));
  }

  mUBootStarts = BootEntryUBootStarts (mUBootSystems, mUBootSystemCount);

  for (Index = 0; Index < mUBootSystemCount; Index++) {
    Drive[Index] = (UINT8)mUBootSystems[Index].Drive;
    Sure[Index]  = mUBootSystems[Index].Sure ? 1 : 0;
  }

  mArmbianEntryCount = ApEntries (
                         Drive,
                         Sure,
                         (UINT32)mUBootSystemCount,
                         Found->Spl == ArmbianOnceSplCommands,
                         &Found->Mmc,
                         mArmbianEntries
                         );
  if (Found->Spl != ArmbianOnceSplCommands) {
    DEBUG ((
      DEBUG_WARN,
      "%a: the SPL is an older one (no \"%a\" in it): U-Boot starts the first of %u system(s), one entry for all\n",
      __func__,
      ARMBIAN_ONCE_SPL_COMMAND_TAG,
      (UINT32)mUBootSystemCount
      ));
  } else if ((mArmbianEntryCount == 1) && (mArmbianEntries[0] == AP_DRIVE_ANY)) {
    DEBUG ((DEBUG_WARN, "%a: the drives cannot be told apart, one entry for all\n", __func__));
  }
}

/**
  "Armbian (SD card)", in Language (NULL: the one set in Setup), or NULL for a
  drive without a name.  Valid until the next call for the same Drive.
**/
STATIC
CONST CHAR16 *
PlatformDriveSystemName (
  IN UINT8        Drive,
  IN BOOLEAN      Armbian,
  IN CONST CHAR8  *Language  OPTIONAL
  )
{
  STATIC CHAR16        Names[AP_DRIVE_MAX][48];
  STATIC CONST CHAR16  *Drives[AP_DRIVE_MAX] = { NULL, L"SD card", L"eMMC", L"NVMe", L"SATA", L"USB" };
  EFI_HII_HANDLE       HiiHandle;
  CHAR16               *SdCard;

  if ((Drive == AP_DRIVE_ANY) || (Drive >= AP_DRIVE_MAX)) {
    return NULL;
  }

  //
  // HiiGetString asserts without a handle.
  //
  HiiHandle = PlatformBmStrings ();
  SdCard    = NULL;
  if ((Drive == AP_DRIVE_SD) && (HiiHandle != NULL)) {
    SdCard = HiiGetString (HiiHandle, STRING_TOKEN (STR_PICKER_SD_CARD), Language);
  }

  UnicodeSPrint (
    Names[Drive],
    sizeof (Names[Drive]),
    L"%s (%s)",
    Armbian ? L"Armbian" : L"Linux",
    (SdCard != NULL) ? SdCard : Drives[Drive]
    );
  if (SdCard != NULL) {
    FreePool (SdCard);
  }

  return Names[Drive];
}

CONST CHAR16 *
PlatformArmbianName (
  IN  CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option,
  IN  CONST CHAR8                         *Language  OPTIONAL,
  OUT CONST CHAR16                        **Detail
  )
{
  STATIC CHAR16   Via[32];
  CONST CHAR16    *Name;
  UINTN           Index;
  UINT8           Drive;
  EFI_HII_HANDLE  HiiHandle;
  CHAR16          *Text;

  *Detail = NULL;
  Drive   = PlatformArmbianDrive (Option);
  if (Drive == AP_DRIVE_ANY) {
    Index = mUBootStarts;
  } else {
    for (Index = 0; (Index < mUBootSystemCount) && ((UINT8)mUBootSystems[Index].Drive != Drive); Index++) {
    }
  }

  if (Index >= mUBootSystemCount) {
    return NULL;
  }

  Name = PlatformDriveSystemName ((UINT8)mUBootSystems[Index].Drive, mUBootSystems[Index].Armbian, Language);
  if (Name == NULL) {
    return NULL;
  }

  HiiHandle = PlatformBmStrings ();
  Text      = (HiiHandle != NULL) ? HiiGetString (HiiHandle, STRING_TOKEN (STR_PICKER_VIA_UBOOT), Language) : NULL;
  StrCpyS (Via, ARRAY_SIZE (Via), L"via U-Boot");
  if (Text != NULL) {
    if (StrLen (Text) < ARRAY_SIZE (Via)) {
      StrCpyS (Via, ARRAY_SIZE (Via), Text);
    }

    FreePool (Text);
  }

  *Detail = Via;
  return Name;
}

CONST CHAR16 *
PlatformArmbianAwayName (
  IN CONST CHAR8  *Language  OPTIONAL
  )
{
  return PlatformDriveSystemName (mArmbianAway, TRUE, Language);
}

UINT8
PlatformArmbianDrive (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  return ArmbianOnceOptionDrive (Option->OptionalData, Option->OptionalDataSize);
}

BOOLEAN
PlatformArmbianIsHere (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  UINT8  Drive;

  Drive = PlatformArmbianDrive (Option);
  return (BOOLEAN)((Drive == AP_DRIVE_ANY) || PlatformDriveHasUBootSystem (Drive));
}

/**
  Write an "Armbian (U-Boot)" option: Old with what changed, or a new one at
  the end of BootOrder when Old is NULL.  Nothing is written when Old is as it
  should be.

  @param[in] Why  for the log, why it is active, or NULL: it is not
**/
STATIC
VOID
PlatformWriteArmbianOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Old  OPTIONAL,
  IN CHAR16                              *Description,
  IN UINT8                               Drive,
  IN CONST CHAR8                         *Why  OPTIONAL
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  New;
  EFI_DEVICE_PATH_PROTOCOL      *DevicePath;
  ARMBIAN_ONCE_OPTION           Data;
  UINT32                        Attributes;

  Attributes = (Old != NULL) ? (Old->Attributes & ~(UINT32)LOAD_OPTION_ACTIVE) : 0;
  Attributes = Attributes | ((Why != NULL) ? LOAD_OPTION_ACTIVE : 0);
  if (  (Old != NULL)
     && (Old->Attributes == Attributes)
     && (PlatformArmbianDrive (Old) == Drive)
     && (StrCmp (Old->Description, Description) == 0))
  {
    return;
  }

  DevicePath = (Old != NULL) ? Old->FilePath : PlatformFvFilePath (&gRockchipArmbianOnceFileGuid);
  if (DevicePath == NULL) {
    return;
  }

  Data.Signature = ARMBIAN_ONCE_OPTION_SIGNATURE;
  Data.Drive     = Drive;
  Status         = EfiBootManagerInitializeLoadOption (
                     &New,
                     (Old != NULL) ? Old->OptionNumber : LoadOptionNumberUnassigned,
                     LoadOptionTypeBoot,
                     Attributes,
                     Description,
                     DevicePath,
                     (Drive != AP_DRIVE_ANY) ? (UINT8 *)&Data : NULL,
                     (Drive != AP_DRIVE_ANY) ? sizeof (Data) : 0
                     );
  if (Old == NULL) {
    FreePool (DevicePath);
  }

  if (EFI_ERROR (Status)) {
    return;
  }

  Status = (Old != NULL) ? EfiBootManagerLoadOptionToVariable (&New) : EfiBootManagerAddLoadOptionVariable (&New, MAX_UINTN);
  DEBUG ((
    DEBUG_INFO,
    "%a: Boot%04x \"%s\" %a, made %a%a%a: %r\n",
    __func__,
    (UINT32)New.OptionNumber,
    Description,
    (Old != NULL) ? "changed" : "added",
    (Why != NULL) ? "active (" : "inactive",
    (Why != NULL) ? Why : "",
    (Why != NULL) ? ")" : "",
    Status
    ));
  EfiBootManagerFreeLoadOption (&New);
}

//
// More than there can be: one per kind of drive.
//
#define ARMBIAN_MAX_OPTIONS  16

/**
  "Armbian (U-Boot)" is listed only while it has something to boot: a U-Boot
  FIT on the SD card (or on the eMMC when this firmware runs from the card,
  or on a USB/NVMe disk, or already copied to the eMMC slot), an SPL that
  takes requests, and a system for U-Boot on a connected disk.  Checked once
  per boot, after the disks are connected and before the boot manager reads
  the options; a card put in later shows the option on the next boot.  With no
  card the SD disk has no media and the check costs a sector read or two on
  the eMMC, and a few file opens when there is a U-Boot.

  There is one option for each drive with such a system; which one is in its
  optional data.  With an SPL that cannot tell U-Boot the drive there is one
  option, for the system U-Boot finds first, as before there were several.

  Normally the option is not active, so the boot order never picks it, and
  it is added at the end of BootOrder and kept off its front.  When "Default
  Boot Entry" is Armbian (U-Boot) (DefaultBoot.c), the one of the remembered
  drive is made active and put first instead, so the boot order starts it
  after the countdown, while BootNext and the boot menu still go first.  When
  that drive is not here, no other Armbian takes its place
  (PlatformArmbianAwayName).  Not while an OS installation
  may run (PlatformOsSetupPending), whose restarts must reach that OS.  With
  no Windows on any disk one is active too, but behind the other disks
  (PlatformDemoteBootOptions): when nothing else starts, the only system there
  is does.  Not while the remembered default is a Windows whose drive did not
  come up this time: that is not a board with only Armbian.  The variables are
  only written when something changes.
**/
STATIC
VOID
PlatformSyncArmbianOnceOption (
  VOID
  )
{
  EFI_STATUS                    Status;
  ARMBIAN_ONCE_FOUND            Found;
  EFI_BOOT_MANAGER_LOAD_OPTION  *BootOptions;
  UINTN                         BootOptionCount;
  UINTN                         Index;
  UINTN                         Option[ARMBIAN_MAX_OPTIONS];
  UINT8                         Have[ARMBIAN_MAX_OPTIONS];
  UINT32                        Use[ARMBIAN_MAX_OPTIONS];
  UINT8                         Made[AP_DRIVE_MAX];
  UINT32                        HaveCount;
  UINT32                        Each;
  UINT32                        First;
  UINT8                         Stored;
  CONST CHAR8                   *Why;
  BOOLEAN                       Pending;
  BOOLEAN                       Default;
  BOOLEAN                       OnlyOne;
  UINT8                         Kind;
  UINT32                        Seen;
  CHAR16                        System[64];
  CHAR16                        Description[AP_DRIVE_MAX][96];

  if (!PlatformFvHasFile (&gRockchipArmbianOnceFileGuid)) {
    return;
  }

  ArmbianOnceConnectSd ();
  mArmbianEntryCount = 0;
  mArmbianAway       = AP_DRIVE_ANY;
  Status             = PlatformProbeArmbianOnce (&Found);
  if (!EFI_ERROR (Status)) {
    PlatformFindUBootSystems (&Found);
  }

  //
  // Which one is the default.  A setting from a firmware without the drive
  // means the one U-Boot started until now: remember its drive.  With a
  // Windows as the default no drive is remembered.
  //
  Pending = PlatformOsSetupPending ();
  Stored  = PlatformDefaultArmbianDrive ();
  if (!PlatformDefaultIsArmbian () && (Stored != AP_DRIVE_ANY)) {
    Stored = AP_DRIVE_ANY;
    PlatformSetDefaultArmbianDrive (Stored);
  }

  First   = ApDefault (Stored, mArmbianEntries, mArmbianEntryCount);
  Default = (BOOLEAN)(PlatformDefaultIsArmbian () && !Pending && (First < mArmbianEntryCount));
  if (  PlatformDefaultIsArmbian () && !Pending && !Default
     && (Stored != AP_DRIVE_ANY) && (Status != EFI_UNSUPPORTED))
  {
    mArmbianAway = Stored;
    DEBUG ((DEBUG_WARN, "%a: the default is the Armbian on the %a, which is not here\n", __func__, ApDriveName (Stored)));
  }

  if (Default && (Stored == AP_DRIVE_ANY) && (mArmbianEntries[First] != AP_DRIVE_ANY)) {
    PlatformSetDefaultArmbianDrive (mArmbianEntries[First]);
  }

  OnlyOne = (BOOLEAN)(  !Default && (mArmbianAway == AP_DRIVE_ANY) && (mArmbianEntryCount != 0)
                     && (PlatformWindowsFound (&Kind, &Seen, 1) == 0) && !PlatformDefaultWindowsIsAway () && !Pending);

  mArmbianLast = OnlyOne;
  Why          = Default ? "the default" : OnlyOne ? "the only system" : NULL;

  //
  // The name in the boot menu, which has no line of its own for the drive.
  //
  for (Each = 0; Each < mArmbianEntryCount; Each++) {
    if (mArmbianEntryCount > 1) {
      UnicodeSPrint (Description[Each], sizeof (Description[Each]), L"Armbian (U-Boot, %a)", ApDriveName (mArmbianEntries[Each]));
    } else {
      //
      // A U-Boot on the SD card is named after the card, and after the system
      // on it when the card says which ("SD card U-Boot (Armbian 26.11.0
      // resolute)").  The others keep "Armbian (U-Boot)".
      //
      StrCpyS (Description[Each], ARRAY_SIZE (Description[Each]), L"Armbian (U-Boot)");
      if ((Found.Where != NULL) && (StrCmp (Found.Where, L"the SD card") == 0)) {
        if (!EFI_ERROR (ArmbianOnceSdSystemName (System, ARRAY_SIZE (System)))) {
          UnicodeSPrint (Description[Each], sizeof (Description[Each]), L"SD card U-Boot (%s)", System);
        } else {
          StrCpyS (Description[Each], ARRAY_SIZE (Description[Each]), L"SD card U-Boot");
        }
      }
    }
  }

  //
  // The options there are, each with its drive, and what becomes of them.
  //
  HaveCount   = 0;
  BootOptions = EfiBootManagerGetLoadOptions (&BootOptionCount, LoadOptionTypeBoot);
  for (Index = 0; (Index < BootOptionCount) && (HaveCount < ARMBIAN_MAX_OPTIONS); Index++) {
    if (PlatformIsArmbianOnceOption (&BootOptions[Index])) {
      Have[HaveCount]     = PlatformArmbianDrive (&BootOptions[Index]);
      Option[HaveCount++] = Index;
    }
  }

  ApAssign (Have, HaveCount, mArmbianEntries, mArmbianEntryCount, Use, Made);
  for (Index = 0; Index < HaveCount; Index++) {
    if (Use[Index] == AP_UNUSED) {
      //
      // Also takes it out of BootOrder.
      //
      EfiBootManagerDeleteLoadOptionVariable (BootOptions[Option[Index]].OptionNumber, LoadOptionTypeBoot);
      DEBUG ((DEBUG_INFO, "%a: Boot%04x removed: %r\n", __func__, (UINT32)BootOptions[Option[Index]].OptionNumber, Status));
    } else {
      PlatformWriteArmbianOption (
        &BootOptions[Option[Index]],
        Description[Use[Index]],
        mArmbianEntries[Use[Index]],
        (Use[Index] == First) ? Why : NULL
        );
    }
  }

  EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);

  for (Each = 0; Each < mArmbianEntryCount; Each++) {
    if (!Made[Each]) {
      PlatformWriteArmbianOption (
        NULL,
        Description[Each],
        mArmbianEntries[Each],
        (Each == First) ? Why : NULL
        );
    }
  }

  //
  // Their places in BootOrder: the default first, after the others left it.
  //
  BootOptions = EfiBootManagerGetLoadOptions (&BootOptionCount, LoadOptionTypeBoot);
  for (Index = 0; Index < BootOptionCount; Index++) {
    if (  PlatformIsArmbianOnceOption (&BootOptions[Index])
       && !(Default && (PlatformArmbianDrive (&BootOptions[Index]) == mArmbianEntries[First])))
    {
      PlatformKeepOptionOffFront (BootOptions[Index].OptionNumber);
    }
  }

  for (Index = 0; Default && (Index < BootOptionCount); Index++) {
    if (  PlatformIsArmbianOnceOption (&BootOptions[Index])
       && (PlatformArmbianDrive (&BootOptions[Index]) == mArmbianEntries[First]))
    {
      PlatformMoveBootOptionToFront (BootOptions[Index].OptionNumber);
      break;
    }
  }

  EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);

  DEBUG ((
    DEBUG_INFO,
    "%a: %a (%r)%s%s%a%a%a, %u entries\n",
    __func__,
    EFI_ERROR (Status) ? "not listed" : "listed",
    Status,
    (Found.Where != NULL) ? L", U-Boot on " : L"",
    (Found.Where != NULL) ? Found.Where : L"",
    (Status == EFI_NO_MEDIA) ? ", and no system for it on any disk" : "",
    Default ? ", the default on the " : "",
    Default ? ApDriveName (mArmbianEntries[First]) : "",
    mArmbianEntryCount
    ));
}

//
// BDS Platform Functions
//

/**
  Do the platform init, can be customized by OEM/IBV
  Possible things that can be done in PlatformBootManagerBeforeConsole:
  > Update console variable: 1. include hot-plug devices;
  >                          2. Clear ConIn and add SOL for AMT
  > Register new Driver#### or Boot####
  > Register new Key####: e.g.: F12
  > Signal ReadyToLock event
  > Authentication action: 1. connect Auth devices;
  >                        2. Identify auto logon user.
**/
VOID
EFIAPI
PlatformBootManagerBeforeConsole (
  VOID
  )
{

  //
  // Signal EndOfDxe PI Event
  //
  EfiEventGroupSignal (&gEfiEndOfDxeEventGroupGuid);

  //
  // Dispatch deferred images after EndOfDxe event.
  //
  EfiBootManagerDispatchDeferredImages ();

  //
  // Add the hardcoded short-form USB keyboard device path to ConIn.
  // This must be done prior to connecting any USB bus controllers, because
  // when a keyboard gets installed, ConPlatformDxe will immediately check
  // that its device path exists in the ConIn variable before enabling input
  // from it. Since this variable is not initially populated at first boot,
  // we would otherwise end up with no keyboard input during BDS countdown.
  //
  EfiBootManagerUpdateConsoleVariable (
    ConIn,
    (EFI_DEVICE_PATH_PROTOCOL *)&mUsbKeyboard,
    NULL
    );

  //
  // Locate the PCI root bridges and make the PCI bus driver connect each,
  // non-recursively. This will produce a number of child handles with PciIo on
  // them.
  //
  FilterAndProcess (&gEfiPciRootBridgeIoProtocolGuid, NULL, Connect);

  //
  // Find all display class PCI devices (using the handles from the previous
  // step), and connect them non-recursively. This should produce a number of
  // child handles with GOPs on them.
  //
  FilterAndProcess (&gEfiPciIoProtocolGuid, IsPciDisplay, Connect);

  //
  // Now add the device path of all handles with GOP on them to ConOut and
  // ErrOut.
  //
  FilterAndProcess (&gEfiGraphicsOutputProtocolGuid, NULL, AddOutput);

  //
  // The core BDS code connects short-form USB device paths by explicitly
  // looking for handles with PCI I/O installed, and checking the PCI class
  // code whether it matches the one for a USB host controller. This means
  // non-discoverable USB host controllers need to have the non-discoverable
  // PCI driver attached first.
  //
  FilterAndProcess (&gEdkiiNonDiscoverableDeviceProtocolGuid, IsUsbHost, Connect);

  //
  // Connect USB OHCI controller(s)
  //
  FilterAndProcess (&gOhciDeviceProtocolGuid, NULL, Connect);

  //
  // Add the hardcoded serial console device path to ConIn, ConOut, ErrOut.
  //
  STATIC_ASSERT (
    FixedPcdGet8 (PcdDefaultTerminalType) == 4,
    "PcdDefaultTerminalType must be TTYTERM"
    );
  STATIC_ASSERT (
    FixedPcdGet8 (PcdUartDefaultParity) != 0,
    "PcdUartDefaultParity must be set to an actual value, not 'default'"
    );
  STATIC_ASSERT (
    FixedPcdGet8 (PcdUartDefaultStopBits) != 0,
    "PcdUartDefaultStopBits must be set to an actual value, not 'default'"
    );

  mSerialConsole.Uart.BaudRate = PcdGet64 (PcdUartDefaultBaudRate);
  mSerialConsole.Uart.DataBits = PcdGet8 (PcdUartDefaultDataBits);
  mSerialConsole.Uart.Parity   = PcdGet8 (PcdUartDefaultParity);
  mSerialConsole.Uart.StopBits = PcdGet8 (PcdUartDefaultStopBits);

  CopyGuid (&mSerialConsole.TermType.Guid, &gEfiTtyTermGuid);

  EfiBootManagerUpdateConsoleVariable (
    ConIn,
    (EFI_DEVICE_PATH_PROTOCOL *)&mSerialConsole,
    NULL
    );
  EfiBootManagerUpdateConsoleVariable (
    ConOut,
    (EFI_DEVICE_PATH_PROTOCOL *)&mSerialConsole,
    NULL
    );
  EfiBootManagerUpdateConsoleVariable (
    ErrOut,
    (EFI_DEVICE_PATH_PROTOCOL *)&mSerialConsole,
    NULL
    );

  //
  // Register platform-specific boot options and keyboard shortcuts.
  //
  PlatformRegisterOptionsAndKeys ();
}

STATIC
VOID
HandleCapsules (
  VOID
  )
{
  ESRT_MANAGEMENT_PROTOCOL  *EsrtManagement;
  EFI_PEI_HOB_POINTERS      HobPointer;
  EFI_CAPSULE_HEADER        *CapsuleHeader;
  BOOLEAN                   NeedReset;
  EFI_STATUS                Status;

  DEBUG ((DEBUG_INFO, "%a: processing capsules ...\n", __FUNCTION__));

  Status = gBS->LocateProtocol (
                  &gEsrtManagementProtocolGuid,
                  NULL,
                  (VOID **)&EsrtManagement
                  );
  if (!EFI_ERROR (Status)) {
    EsrtManagement->SyncEsrtFmp ();
  }

  //
  // Find all capsule images from hob
  //
  HobPointer.Raw = GetHobList ();
  NeedReset      = FALSE;
  while ((HobPointer.Raw = GetNextHob (
                             EFI_HOB_TYPE_UEFI_CAPSULE,
                             HobPointer.Raw
                             )) != NULL)
  {
    CapsuleHeader = (VOID *)(UINTN)HobPointer.Capsule->BaseAddress;

    Status = ProcessCapsuleImage (CapsuleHeader);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: failed to process capsule %p - %r\n",
        __FUNCTION__,
        CapsuleHeader,
        Status
        ));
      return;
    }

    NeedReset      = TRUE;
    HobPointer.Raw = GET_NEXT_HOB (HobPointer);
  }

  if (NeedReset) {
    DEBUG ((
      DEBUG_WARN,
      "%a: capsule update successful, resetting ...\n",
      __FUNCTION__
      ));

    gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
    CpuDeadLoop ();
  }
}

#define VERSION_STRING_PREFIX  L"Tianocore/EDK2 firmware version "

/**
  This functions checks the value of BootDiscoverPolicy variable and
  connect devices of class specified by that variable. Then it refreshes
  Boot order for newly discovered boot device.

  @retval  EFI_SUCCESS  Devices connected successfully or connection
                        not required.
  @retval  others       Return values from GetVariable(), LocateProtocol()
                        and ConnectDeviceClass().
**/
STATIC
EFI_STATUS
BootDiscoveryPolicyHandler (
  VOID
  )
{
  EFI_STATUS                        Status;
  UINT32                            DiscoveryPolicy;
  UINT32                            DiscoveryPolicyOld;
  UINTN                             Size;
  EFI_BOOT_MANAGER_POLICY_PROTOCOL  *BMPolicy;
  EFI_GUID                          *Class;

  Size   = sizeof (DiscoveryPolicy);
  Status = gRT->GetVariable (
                  BOOT_DISCOVERY_POLICY_VAR,
                  &gBootDiscoveryPolicyMgrFormsetGuid,
                  NULL,
                  &Size,
                  &DiscoveryPolicy
                  );
  if (Status == EFI_NOT_FOUND) {
    DiscoveryPolicy = PcdGet32 (PcdBootDiscoveryPolicy);
    Status          = PcdSet32S (PcdBootDiscoveryPolicy, DiscoveryPolicy);
    if (Status == EFI_NOT_FOUND) {
      return EFI_SUCCESS;
    } else if (EFI_ERROR (Status)) {
      return Status;
    }
  } else if (EFI_ERROR (Status)) {
    return Status;
  }

  if (DiscoveryPolicy == BDP_CONNECT_MINIMAL) {
    return EFI_SUCCESS;
  }

  switch (DiscoveryPolicy) {
    case BDP_CONNECT_NET:
      Class = &gEfiBootManagerPolicyNetworkGuid;
      break;
    case BDP_CONNECT_ALL:
      Class = &gEfiBootManagerPolicyConnectAllGuid;
      break;
    default:
      DEBUG ((
        DEBUG_INFO,
        "%a - Unexpected DiscoveryPolicy (0x%x). Run Minimal Discovery Policy\n",
        __FUNCTION__,
        DiscoveryPolicy
        ));
      return EFI_SUCCESS;
  }

  Status = gBS->LocateProtocol (
                  &gEfiBootManagerPolicyProtocolGuid,
                  NULL,
                  (VOID **)&BMPolicy
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_INFO,
      "%a - Failed to locate gEfiBootManagerPolicyProtocolGuid."
      "Driver connect will be skipped.\n",
      __FUNCTION__
      ));
    return Status;
  }

  Status = BMPolicy->ConnectDeviceClass (BMPolicy, Class);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a - ConnectDeviceClass returns - %r\n", __FUNCTION__, Status));
    return Status;
  }

  //
  // Refresh Boot Options if Boot Discovery Policy has been changed
  //
  Size   = sizeof (DiscoveryPolicyOld);
  Status = gRT->GetVariable (
                  BOOT_DISCOVERY_POLICY_OLD_VAR,
                  &gBootDiscoveryPolicyMgrFormsetGuid,
                  NULL,
                  &Size,
                  &DiscoveryPolicyOld
                  );
  if ((Status == EFI_NOT_FOUND) || (DiscoveryPolicyOld != DiscoveryPolicy)) {
    EfiBootManagerRefreshAllBootOption ();

    Status = gRT->SetVariable (
                    BOOT_DISCOVERY_POLICY_OLD_VAR,
                    &gBootDiscoveryPolicyMgrFormsetGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                    sizeof (DiscoveryPolicyOld),
                    &DiscoveryPolicy
                    );
  }

  return EFI_SUCCESS;
}

/**
  Tell whether a boot option boots from the network.

  @param[in] DevicePath  The boot option's device path.

  @retval TRUE   The path has a MAC address node (PXE, HTTP boot).
  @retval FALSE  Anything else.
**/
STATIC
BOOLEAN
PlatformIsNetworkBootOption (
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;

  for (Node = DevicePath; (Node != NULL) && !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if (  (DevicePathType (Node) == MESSAGING_DEVICE_PATH)
       && (DevicePathSubType (Node) == MSG_MAC_ADDR_DP))
    {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  How far back in BootOrder an option belongs: 0 where it is, 1 behind those
  ("Armbian (U-Boot)" as the only system), 2 last (the network).
**/
STATIC
UINTN
PlatformBootOptionRank (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  if (PlatformIsNetworkBootOption (Option->FilePath)) {
    return 2;
  }

  return (mArmbianLast && PlatformIsArmbianOnceOption (Option)) ? 1 : 0;
}

/**
  Move network boot options behind every other boot option in BootOrder, and
  "Armbian (U-Boot)" as the only system behind the other disks, keeping the
  relative order inside each group.

  EfiBootManagerRefreshAllBootOption() appends whatever it finds new to the end
  of BootOrder.  The PXE option exists from the first boot, so a disk that shows
  up later lands behind it: a USB stick plugged in afterwards, or the firmware's
  own disk, whose description gains " [Fw]" once RkFvbDxe has identified it and
  which is therefore deleted and added again as a "new" option.  On a network
  with a boot server that is not a delay, it is a board that boots the network
  image instead of the installed system.  Seen on the TaishanPi 3M on
  2026-11-13: BootOrder was eMMC Boot 1, eMMC Boot 2, PXEv4, eMMC User Data
  [Fw], and the board ended up in iPXE instead of Windows.

  Variables written by an operating system at runtime are not kept on boards
  whose store is on SD or eMMC, so the OS cannot put its own entry first
  either.  Hence a fixed rule here: network boot is tried last.  It can still
  be picked by hand from the Boot Manager.
**/
STATIC
VOID
PlatformDemoteBootOptions (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  *BootOptions;
  UINTN                         BootOptionCount;
  UINT16                        *NewOrder;
  UINTN                         Index;
  UINTN                         Next;
  UINTN                         Rank;
  BOOLEAN                       Changed;

  BootOptions = EfiBootManagerGetLoadOptions (&BootOptionCount, LoadOptionTypeBoot);
  if ((BootOptions == NULL) || (BootOptionCount < 2)) {
    EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);
    return;
  }

  NewOrder = AllocatePool (BootOptionCount * sizeof (UINT16));
  if (NewOrder == NULL) {
    EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);
    return;
  }

  Next = 0;
  for (Rank = 0; Rank <= 2; Rank++) {
    for (Index = 0; Index < BootOptionCount; Index++) {
      if (PlatformBootOptionRank (&BootOptions[Index]) == Rank) {
        NewOrder[Next++] = (UINT16)BootOptions[Index].OptionNumber;
      }
    }
  }

  Changed = FALSE;
  for (Index = 0; Index < BootOptionCount; Index++) {
    if (NewOrder[Index] != (UINT16)BootOptions[Index].OptionNumber) {
      Changed = TRUE;
      break;
    }
  }

  if (Changed) {
    Status = gRT->SetVariable (
                    EFI_BOOT_ORDER_VARIABLE_NAME,
                    &gEfiGlobalVariableGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    BootOptionCount * sizeof (UINT16),
                    NewOrder
                    );
    DEBUG ((
      DEBUG_INFO,
      "%a: moved the options for last behind the others in BootOrder: %r\n",
      __FUNCTION__,
      Status
      ));
  }

  FreePool (NewOrder);
  EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);
}

/**
  Do the platform specific action after the console is ready
  Possible things that can be done in PlatformBootManagerAfterConsole:
  > Console post action:
    > Dynamically switch output mode from 100x31 to 80x25 for certain scenario
    > Signal console ready platform customized event
  > Run diagnostics like memory testing
  > Connect certain devices
  > Dispatch additional option roms
  > Special boot: e.g.: USB boot, enter UI
**/
VOID
EFIAPI
PlatformBootManagerAfterConsole (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *GraphicsOutput;
  UINTN                         FirmwareVerLength;
  UINTN                         PosX;
  UINTN                         PosY;

  EfiEventGroupSignal (&gRockchipEventPlatformBmAfterConsoleGuid);

  //
  // Before anything that asks or waits: an installer may want the disk.  The
  // variable driver has connected the disk this firmware came from by now;
  // if not, it is looked at again below.
  //
  PlatformUsbDiskAuto ();

  FirmwareVerLength = StrLen (PcdGetPtr (PcdFirmwareVersionString));

  PlatformUsbDiskWatchKey ();

  //
  // First boot with a screen, on a board that offers Max: ask once which
  // CPU maximum frequency to use (CpuMaxFreqAsk.c).  Before the logo, which
  // the question would draw over.
  //
  PlatformAskCpuMaxFreqOnce ();

  //
  // Show the splash screen.
  //
  Status = BootLogoEnableLogo ();
  if (EFI_ERROR (Status)) {
    if (FirmwareVerLength > 0) {
      Print (
        VERSION_STRING_PREFIX L"%s\n",
        PcdGetPtr (PcdFirmwareVersionString)
        );
    }

    Print (PlatformHasTouchKeys () ? BOOT_PROMPT_TOUCH : BOOT_PROMPT);
  } else if (FirmwareVerLength > 0) {
    Status = gBS->HandleProtocol (
                    gST->ConsoleOutHandle,
                    &gEfiGraphicsOutputProtocolGuid,
                    (VOID **)&GraphicsOutput
                    );
    if (!EFI_ERROR (Status)) {
      PosX = (GraphicsOutput->Mode->Info->HorizontalResolution -
              (StrLen (VERSION_STRING_PREFIX) + FirmwareVerLength) *
              EFI_GLYPH_WIDTH) / 2;
      PosY = 0;

      PrintXY (
        PosX,
        PosY,
        NULL,
        NULL,
        VERSION_STRING_PREFIX L"%s",
        PcdGetPtr (PcdFirmwareVersionString)
        );
    }
  }

  //
  // Connect device specified by BootDiscoverPolicy variable and
  // refresh Boot order for newly discovered boot devices
  //
  BootDiscoveryPolicyHandler ();
  PlatformUsbDiskAuto ();

  //
  // Disks are connected and the boot manager has not read the options yet.
  // Windows first, without what is left over from a replaced system, then the
  // default entry to the front of BootOrder (DefaultBoot.c); Armbian once is
  // kept off the front behind it, or put in front of it when it is the default.
  //
  PlatformSyncWindowsBootOptions ();
  PlatformDeleteGoneBootOptions ();
  PlatformApplyDefaultBootEntry ();
  PlatformSyncArmbianOnceOption ();

  //
  // Devices are connected; the boot timeout has not started yet.  Work that
  // should overlap it rather than delay it starts here (NetworkTimeSyncDxe).
  //
  EfiEventGroupSignal (&gRockchipEventPlatformBmDevicesConnectedGuid);

  //
  // Local media before the network, whatever order the options were found in.
  //
  PlatformDemoteBootOptions ();

  //
  // On ARM, there is currently no reason to use the phased capsule
  // update approach where some capsules are dispatched before EndOfDxe
  // and some are dispatched after. So just handle all capsules here,
  // when the console is up and we can actually give the user some
  // feedback about what is going on.
  //
  HandleCapsules ();

  //
  // PlatformSmbiosDxe runs before DxeCore has promoted all PrePi resource
  // HOBs into GCD SystemMemory; its mMemorySize is sourced from the HOBs
  // directly. As a safety net, recompute the total from GCD here (which is
  // fully populated by AfterConsole) and patch any Type 17 / Type 19 records
  // that are still zero (e.g. SDRAM PCD path returned 0 on this silicon).
  //
  {
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR  *MemSpaceMap = NULL;
    UINTN                            NumDescriptors = 0;
    UINTN                            i;
    UINT64                           Total = 0;
    EFI_SMBIOS_PROTOCOL              *Smbios = NULL;
    EFI_SMBIOS_HANDLE                Handle;
    EFI_SMBIOS_TABLE_HEADER          *Record;
    EFI_SMBIOS_TYPE                  TableType;
    SMBIOS_TABLE_TYPE17              *T17;
    SMBIOS_TABLE_TYPE19              *T19;
    UINT64                           StartKb;
    UINT64                           EndKb;

    if (!EFI_ERROR (gDS->GetMemorySpaceMap (&NumDescriptors, &MemSpaceMap)) &&
        (MemSpaceMap != NULL)) {
      for (i = 0; i < NumDescriptors; i++) {
        if (MemSpaceMap[i].GcdMemoryType == EfiGcdMemoryTypeSystemMemory) {
          Total += MemSpaceMap[i].Length;
        }
      }
      gBS->FreePool (MemSpaceMap);
    }

    if ((Total != 0) &&
        !EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Smbios))) {
      Handle    = SMBIOS_HANDLE_PI_RESERVED;
      TableType = SMBIOS_TYPE_MEMORY_DEVICE;
      while (!EFI_ERROR (Smbios->GetNext (Smbios, &Handle, &TableType, &Record, NULL))) {
        T17 = (SMBIOS_TABLE_TYPE17 *)Record;
        if ((T17->Size == 0) || (T17->Size == 0xFFFF)) {
          if (Total / (1024 * 1024) < 0x8000) {
            T17->Size = (UINT16)(Total / (1024 * 1024));
          } else {
            T17->Size         = 0x7FFF;
            T17->ExtendedSize = (UINT32)(Total / (1024 * 1024));
          }
          T17->VolatileSize = Total;
        }
      }

      Handle    = SMBIOS_HANDLE_PI_RESERVED;
      TableType = SMBIOS_TYPE_MEMORY_ARRAY_MAPPED_ADDRESS;
      StartKb   = 0;
      EndKb     = (Total / 1024) - 1;
      while (!EFI_ERROR (Smbios->GetNext (Smbios, &Handle, &TableType, &Record, NULL))) {
        T19 = (SMBIOS_TABLE_TYPE19 *)Record;
        if ((T19->StartingAddress == 0) && (T19->EndingAddress == 0)) {
          if (EndKb <= 0xFFFFFFFF) {
            T19->StartingAddress = (UINT32)StartKb;
            T19->EndingAddress   = (UINT32)EndKb;
          } else {
            T19->StartingAddress         = 0xFFFFFFFF;
            T19->EndingAddress           = 0xFFFFFFFF;
            T19->ExtendedStartingAddress = StartKb * 1024;
            T19->ExtendedEndingAddress   = (StartKb + Total / 1024 - 1) * 1024;
          }
        }
      }
    }
  }

  //
  // The "Boot Settings" page, for Setup, which the picker can open too.
  //
  PlatformInstallBootSettings ();

  //
  // Last: BootOrder is final for this boot unless someone changes it in
  // setup or the Shell, which then sets the default (DefaultBoot.c).
  //
  PlatformWatchDefaultBootEntry ();

  //
  // With two systems or more, the picker (OsPicker.c) takes the place of
  // the countdown: it starts the choice, or the default, from here.
  //
  PlatformPickOs ();
}

/**
  BootLogoUpdateProgress () of MdeModulePkg with a bar that reaches the
  right edge: the blocks come from BpBlock () (BootProgress.h) instead of
  being HorizontalResolution / 100 pixels each, rounded down.  The rest,
  the clearing, the place of the bar and the title, is the same.

  @param TitleForeground  Foreground color of the title.
  @param TitleBackground  Background color of the title.
  @param Title            The title, centred as StrLen () narrow cells.
  @param ProgressColor    Color of the bar.
  @param Progress         Progress, 0 - 100.
  @param PreviousValue    Progress drawn before; its blocks are not drawn
                          again.

  @retval EFI_SUCCESS            Drawn.
  @retval EFI_INVALID_PARAMETER  Progress is over 100.
  @retval EFI_UNSUPPORTED        The console has no GOP.
**/
STATIC
EFI_STATUS
PlatformBmUpdateProgress (
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  TitleForeground,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  TitleBackground,
  IN CHAR16                         *Title,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  ProgressColor,
  IN UINTN                          Progress,
  IN UINTN                          PreviousValue
  )
{
  EFI_STATUS                     Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *GraphicsOutput;
  UINT32                         SizeOfX;
  UINT32                         SizeOfY;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Color;
  UINTN                          BlockHeight;
  UINTN                          PosY;
  UINTN                          Index;
  bp_u32                         BlockX;
  bp_u32                         BlockW;

  if (Progress > BP_BLOCKS) {
    return EFI_INVALID_PARAMETER;
  }

  Status = gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&GraphicsOutput);
  if (EFI_ERROR (Status)) {
    return EFI_UNSUPPORTED;
  }

  SizeOfX = GraphicsOutput->Mode->Info->HorizontalResolution;
  SizeOfY = GraphicsOutput->Mode->Info->VerticalResolution;
  if ((SizeOfY < 50) || (SizeOfY * 48 / 50 < EFI_GLYPH_HEIGHT + 1)) {
    return EFI_UNSUPPORTED;
  }

  BlockHeight = SizeOfY / 50;
  PosY        = SizeOfY * 48 / 50;

  if (Progress == 0) {
    //
    // Clear progress area
    //
    SetMem (&Color, sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL), 0x0);
    GraphicsOutput->Blt (
                      GraphicsOutput,
                      &Color,
                      EfiBltVideoFill,
                      0,
                      0,
                      0,
                      PosY - EFI_GLYPH_HEIGHT - 1,
                      SizeOfX,
                      SizeOfY - (PosY - EFI_GLYPH_HEIGHT - 1),
                      SizeOfX * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL)
                      );
  }

  for (Index = PreviousValue; Index < Progress; Index++) {
    BpBlock (SizeOfX, (bp_u32)Index, &BlockX, &BlockW);
    if (BlockW == 0) {
      continue;
    }

    GraphicsOutput->Blt (
                      GraphicsOutput,
                      &ProgressColor,
                      EfiBltVideoFill,
                      0,
                      0,
                      BlockX,
                      PosY,
                      BlockW,
                      BlockHeight,
                      0
                      );
  }

  PrintXY (
    (SizeOfX - StrLen (Title) * EFI_GLYPH_WIDTH) / 2,
    PosY - EFI_GLYPH_HEIGHT - 1,
    &TitleForeground,
    &TitleBackground,
    Title
    );

  return EFI_SUCCESS;
}

STATIC BOOLEAN  mNoticeDrawn;

/**
  PlatformPickerNotice () in one line above the boot prompt, or else the key
  for USB disk mode where the firmware has it.  Drawn once: the progress bar
  clears only its own lines.
**/
STATIC
VOID
PlatformBmDrawNotice (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL         *GraphicsOutput;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL_UNION  Black;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL_UNION  Color;
  CHAR16                               *Text;
  UINTN                                Index;
  UINTN                                Width;
  UINTN                                Cell;
  UINT32                               SizeOfX;
  UINT32                               SizeOfY;

  if (mNoticeDrawn) {
    return;
  }

  mNoticeDrawn = TRUE;
  Color.Raw    = 0x00FFFF00;
  Text         = PlatformPickerNotice ();
  if ((Text == NULL) && PlatformUsbDiskBuilt () && (PlatformBmStrings () != NULL)) {
    Color.Raw = 0x00C0C0C0;
    Text      = HiiGetString (PlatformBmStrings (), STRING_TOKEN (STR_USB_DISK_HINT), NULL);
  }

  if (Text == NULL) {
    return;
  }

  if (!EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&GraphicsOutput))) {
    SizeOfX = GraphicsOutput->Mode->Info->HorizontalResolution;
    SizeOfY = GraphicsOutput->Mode->Info->VerticalResolution;
    Width   = 0;
    Cell    = EFI_GLYPH_WIDTH;
    for (Index = 0; Text[Index] != L'\0'; Index++) {
      if (Text[Index] == WIDE_CHAR) {
        Cell = 2 * EFI_GLYPH_WIDTH;
      } else if (Text[Index] == NARROW_CHAR) {
        Cell = EFI_GLYPH_WIDTH;
      } else {
        Width += Cell;
      }
    }

    Black.Raw = 0x00000000;
    if (SizeOfY * 48 / 50 > 3 * EFI_GLYPH_HEIGHT) {
      PrintXY (
        (SizeOfX > Width) ? (SizeOfX - Width) / 2 : 0,
        SizeOfY * 48 / 50 - 2 * EFI_GLYPH_HEIGHT - 6,
        &Color.Pixel,
        &Black.Pixel,
        L"%s",
        Text
        );
    }
  }

  FreePool (Text);
}

/**
  This function is called each second during the boot manager waits the
  timeout.

  @param TimeoutRemain  The remaining timeout.
**/
VOID
EFIAPI
PlatformBootManagerWaitCallback (
  UINT16  TimeoutRemain
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL_UNION  Black;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL_UNION  White;
  UINT16                               Timeout;
  EFI_STATUS                           Status;

  Timeout = PcdGet16 (PcdPlatformBootTimeOut);

  if (PlatformUsbDiskKey ()) {
    BootLogoEnableLogo ();
    mNoticeDrawn = FALSE;
  }

  Black.Raw = 0x00000000;
  White.Raw = 0x00FFFFFF;

  Status = PlatformBmUpdateProgress (
             White.Pixel,
             Black.Pixel,
             (CHAR16 *)PlatformBmLogoPrompt (),
             White.Pixel,
             (Timeout - TimeoutRemain) * 100 / Timeout,
             0
             );
  if (EFI_ERROR (Status)) {
    Print (L".");
  }

  PlatformBmDrawNotice ();
}

/**
  The function is called when no boot option could be launched,
  including platform recovery options and options pointing to applications
  built into firmware volumes.

  If this function returns, BDS attempts to enter an infinite loop.
**/
VOID
EFIAPI
PlatformBootManagerUnableToBoot (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  BootManagerMenu;
  EFI_BOOT_MANAGER_LOAD_OPTION  *BootOptions;
  UINTN                         OldBootOptionCount;
  UINTN                         NewBootOptionCount;

  //
  // Record the total number of boot configured boot options
  //
  BootOptions = EfiBootManagerGetLoadOptions (
                  &OldBootOptionCount,
                  LoadOptionTypeBoot
                  );
  EfiBootManagerFreeLoadOptions (BootOptions, OldBootOptionCount);

  //
  // Connect all devices, and regenerate all boot options
  //
  EfiBootManagerConnectAll ();
  EfiBootManagerRefreshAllBootOption ();

  //
  // Record the updated number of boot configured boot options
  //
  BootOptions = EfiBootManagerGetLoadOptions (
                  &NewBootOptionCount,
                  LoadOptionTypeBoot
                  );
  EfiBootManagerFreeLoadOptions (BootOptions, NewBootOptionCount);

  //
  // If the number of configured boot options has changed, reboot
  // the system so the new boot options will be taken into account
  // while executing the ordinary BDS bootflow sequence.
  // *Unless* persistent varstore is being emulated, since we would
  // then end up in an endless reboot loop.
  //
  if (!PcdGetBool (PcdEmuVariableNvModeEnable)) {
    if (NewBootOptionCount != OldBootOptionCount) {
      DEBUG ((
        DEBUG_WARN,
        "%a: rebooting after refreshing all boot options\n",
        __FUNCTION__
        ));
      gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
    }
  }

  Status = EfiBootManagerGetBootManagerMenu (&BootManagerMenu);
  if (EFI_ERROR (Status)) {
    return;
  }

  for ( ; ;) {
    EfiBootManagerBoot (&BootManagerMenu);
  }
}
