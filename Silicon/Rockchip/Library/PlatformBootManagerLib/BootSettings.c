/** @file
 *
 *  The "Boot Settings" page (BootSettingsVfr.vfr): Boot Style, Default System
 *  and the picker's timeout, one form reached from the front page, from
 *  Boot Maintenance Manager and from RK3576 Platform Configuration > Boot.
 *
 *  The page keeps nothing of its own.  Its storage, BootSettings, is filled
 *  from and written back to what the firmware already uses:
 *
 *    Default System  the first system of BootOrder (the systems are those
 *                    the picker lists, PlatformListSystems), or Armbian
 *                    (U-Boot) while DefaultBootOs is "Armbian".  Choosing a
 *                    Windows moves its entry to the front of BootOrder, as
 *                    Advanced Boot Options > Change Boot Order does, and
 *                    DefaultBoot.c then takes it as the remembered default
 *                    (at ReadyToBoot, or at a reset before the OS).  An
 *                    order changed there shows here the next time the page
 *                    is opened.  Choosing Armbian (U-Boot) sets DefaultBootOs
 *                    to "Armbian" (PlatformBm.c makes the entry active and
 *                    puts it first at the next boot), and choosing a Windows
 *                    while it is "Armbian" sets it back to "remembered".
 *    Boot Style      the variable BootStyle: 0 quick start (the picker),
 *                    1 normal boot (no picker).  An OsPickerTimeout of 0,
 *                    which turned the picker off before there was a
 *                    BootStyle, shows as normal boot; choosing quick start
 *                    then stores the default timeout.
 *    Timeout         OsPickerTimeout (PcdOsPickerTimeout), 1 to 30.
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
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/HiiConfigAccess.h>
#include <Protocol/HiiConfigRouting.h>

#include "PlatformBm.h"
#include "WindowsBootPlan.h"

#define BOOT_SETTINGS_MAX_SYSTEMS  9   // as the picker

extern UINT8  BootSettingsVfrBin[];
extern UINT8  PlatformBootManagerLibStrings[];

STATIC CHAR16  mStorageName[] = L"BootSettings";

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} BOOT_SETTINGS_DEVICE_PATH;
#pragma pack()

STATIC BOOT_SETTINGS_DEVICE_PATH  mDevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      { (UINT8)sizeof (VENDOR_DEVICE_PATH), (UINT8)(sizeof (VENDOR_DEVICE_PATH) >> 8) }
    },
    BOOT_SETTINGS_FORMSET_GUID
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    { (UINT8)sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 }
  }
};

STATIC EFI_HANDLE      mDriverHandle;
STATIC EFI_HII_HANDLE  mHiiHandle;

//
// One string per place in the list of systems, set again to the system's
// name each time the list is made, so that opening the page does not add
// strings to the HII database.
//
STATIC EFI_STRING_ID  mSystemNames[BOOT_SETTINGS_MAX_SYSTEMS];

/**
  The systems the picker lists, as Boot#### numbers in BootOrder order, and
  which of them is the default now.  Returns the number of systems.
**/
STATIC
UINTN
BootSettingsSystems (
  OUT UINT16  *Numbers,
  OUT UINT16  *Default
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  PLATFORM_SYSTEM               Systems[BOOT_SETTINGS_MAX_SYSTEMS];
  UINTN                         SystemCount;
  UINTN                         Each;
  BOOLEAN                       Armbian;

  *Default    = BOOT_SETTINGS_NO_SYSTEM;
  Armbian     = PlatformDefaultIsArmbian ();
  Options     = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  SystemCount = PlatformListSystems (Options, Count, Systems, BOOT_SETTINGS_MAX_SYSTEMS);
  for (Each = 0; Each < SystemCount; Each++) {
    Numbers[Each] = (UINT16)Options[Systems[Each].Option].OptionNumber;
    if (Armbian && PlatformIsArmbianOnceOption (&Options[Systems[Each].Option])) {
      *Default = Numbers[Each];
    }

    //
    // The boot order may start with the system that ran last instead.
    //
    if (!Armbian && PlatformStartLastIsOn () && PlatformIsStoredDefault (&Options[Systems[Each].Option])) {
      *Default = Numbers[Each];
    }
  }

  //
  // Otherwise the first active one, the one the boot order starts first
  // among them (Armbian (U-Boot) is not active unless it is the default).
  //
  for (Each = 0; (Each < SystemCount) && (*Default == BOOT_SETTINGS_NO_SYSTEM); Each++) {
    if ((Options[Systems[Each].Option].Attributes & LOAD_OPTION_ACTIVE) != 0) {
      *Default = Numbers[Each];
    }
  }

  if ((*Default == BOOT_SETTINGS_NO_SYSTEM) && (SystemCount > 0)) {
    *Default = Numbers[0];
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
  return SystemCount;
}

/**
  Make "Default System" again, one option per system, between the form's
  labels; "No system found" when there is none.
**/
STATIC
VOID
BootSettingsUpdateForm (
  VOID
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  PLATFORM_SYSTEM               Systems[BOOT_SETTINGS_MAX_SYSTEMS];
  UINTN                         SystemCount;
  UINTN                         Each;
  VOID                          *Start;
  VOID                          *End;
  VOID                          *OneOf;
  EFI_IFR_GUID_LABEL            *Label;

  Start = HiiAllocateOpCodeHandle ();
  End   = HiiAllocateOpCodeHandle ();
  OneOf = HiiAllocateOpCodeHandle ();
  if ((Start == NULL) || (End == NULL) || (OneOf == NULL)) {
    goto Done;
  }

  Label               = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (Start, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  Label->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  Label->Number       = BOOT_SETTINGS_LABEL_SYSTEMS;
  Label               = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (End, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  Label->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  Label->Number       = BOOT_SETTINGS_LABEL_SYSTEMS_END;

  Options     = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  SystemCount = PlatformListSystems (Options, Count, Systems, BOOT_SETTINGS_MAX_SYSTEMS);
  for (Each = 0; Each < SystemCount; Each++) {
    //
    // The name the picker shows (PlatformListSystems), not the option's
    // description.
    //
    mSystemNames[Each] = HiiSetString (mHiiHandle, mSystemNames[Each], (EFI_STRING)Systems[Each].Name, NULL);
    HiiCreateOneOfOptionOpCode (
      OneOf,
      mSystemNames[Each],
      0,
      EFI_IFR_TYPE_NUM_SIZE_16,
      Options[Systems[Each].Option].OptionNumber
      );
  }

  EfiBootManagerFreeLoadOptions (Options, Count);

  if (SystemCount == 0) {
    HiiCreateTextOpCode (
      Start,
      STRING_TOKEN (STR_DEFAULT_SYSTEM_PROMPT),
      STRING_TOKEN (STR_DEFAULT_SYSTEM_HELP),
      STRING_TOKEN (STR_DEFAULT_SYSTEM_NONE)
      );
  } else {
    HiiCreateOneOfOpCode (
      Start,
      BOOT_SETTINGS_KEY_DEFAULT_SYSTEM,
      BOOT_SETTINGS_VARSTORE_ID,
      (UINT16)OFFSET_OF (BOOT_SETTINGS_DATA, DefaultSystem),
      STRING_TOKEN (STR_DEFAULT_SYSTEM_PROMPT),
      STRING_TOKEN (STR_DEFAULT_SYSTEM_HELP),
      0,
      EFI_IFR_NUMERIC_SIZE_2,
      OneOf,
      NULL
      );
  }

  HiiUpdateForm (mHiiHandle, &gRockchipBootSettingsFormSetGuid, BOOT_SETTINGS_FORM_ID, Start, End);

Done:
  if (Start != NULL) {
    HiiFreeOpCodeHandle (Start);
  }

  if (End != NULL) {
    HiiFreeOpCodeHandle (End);
  }

  if (OneOf != NULL) {
    HiiFreeOpCodeHandle (OneOf);
  }
}

STATIC
UINT8
BootSettingsStoredStyle (
  VOID
  )
{
  UINT8  Style;
  UINTN  Size;

  Size = sizeof (Style);
  if (  EFI_ERROR (gRT->GetVariable (BOOT_STYLE_VARIABLE, &gRK3576DxeFormSetGuid, NULL, &Size, &Style))
     || (Size != sizeof (Style))
     || (Style > BOOT_STYLE_NORMAL))
  {
    Style = BOOT_STYLE_QUICK;
  }

  return Style;
}

UINT8
PlatformBootStyle (
  VOID
  )
{
  return (PcdGet8 (PcdOsPickerTimeout) == 0) ? BOOT_STYLE_NORMAL : BootSettingsStoredStyle ();
}

/**
  The page's values, from the settings they stand for.
**/
STATIC
VOID
BootSettingsRead (
  OUT BOOT_SETTINGS_DATA  *Data
  )
{
  UINT16  Numbers[BOOT_SETTINGS_MAX_SYSTEMS];
  UINT8   Timeout;

  ZeroMem (Data, sizeof (*Data));
  BootSettingsSystems (Numbers, &Data->DefaultSystem);
  Data->BootStyle = PlatformBootStyle ();

  Timeout = PcdGet8 (PcdOsPickerTimeout);
  if ((Timeout == 0) || (Timeout > WBP_PICKER_TIMEOUT_MAX)) {
    Timeout = FixedPcdGet8 (PcdOsPickerTimeoutDefault);
  }

  Data->PickerTimeout = Timeout;
  Data->StartLast     = PlatformStartLastIsOn () ? START_LAST_ON : START_LAST_OFF;
}

/**
  Store what changed from Old to New.
**/
STATIC
VOID
BootSettingsWrite (
  IN CONST BOOT_SETTINGS_DATA  *Old,
  IN CONST BOOT_SETTINGS_DATA  *New
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         Index;
  UINT8                         Style;
  UINT8                         Timeout;

  if (  (New->PickerTimeout != Old->PickerTimeout)
     || ((New->BootStyle == BOOT_STYLE_QUICK) && (PcdGet8 (PcdOsPickerTimeout) == 0)))
  {
    Timeout = New->PickerTimeout;
    if ((Timeout == 0) || (Timeout > WBP_PICKER_TIMEOUT_MAX)) {
      Timeout = FixedPcdGet8 (PcdOsPickerTimeoutDefault);
    }

    Status = PcdSet8S (PcdOsPickerTimeout, Timeout);
    DEBUG ((DEBUG_INFO, "BootSettings: OsPickerTimeout %u: %r\n", Timeout, Status));
  }

  if (New->BootStyle != BootSettingsStoredStyle ()) {
    Style  = (New->BootStyle == BOOT_STYLE_NORMAL) ? BOOT_STYLE_NORMAL : BOOT_STYLE_QUICK;
    Status = gRT->SetVariable (
                    BOOT_STYLE_VARIABLE,
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Style),
                    &Style
                    );
    DEBUG ((DEBUG_INFO, "BootSettings: BootStyle %u: %r\n", Style, Status));
  }

  if (New->StartLast != Old->StartLast) {
    Style  = (New->StartLast == START_LAST_ON) ? START_LAST_ON : START_LAST_OFF;
    Status = gRT->SetVariable (
                    START_LAST_VARIABLE,
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Style),
                    &Style
                    );
    DEBUG ((DEBUG_INFO, "BootSettings: StartLast %u: %r\n", Style, Status));
  }

  if ((New->DefaultSystem == Old->DefaultSystem) || (New->DefaultSystem == BOOT_SETTINGS_NO_SYSTEM)) {
    return;
  }

  PlatformForgetLast ();
  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  for (Index = 0; Index < Count; Index++) {
    if (Options[Index].OptionNumber == New->DefaultSystem) {
      break;
    }
  }

  if (Index == Count) {
    DEBUG ((DEBUG_WARN, "BootSettings: Boot%04x is gone, the default is left as it is\n", (UINT32)New->DefaultSystem));
  } else if (PlatformIsArmbianOnceOption (&Options[Index])) {
    Status = PcdSet8S (PcdDefaultBootOs, WBP_DEFAULT_ARMBIAN);
    DEBUG ((DEBUG_INFO, "BootSettings: default Armbian (U-Boot): %r\n", Status));
  } else {
    if (PlatformDefaultIsArmbian ()) {
      Status = PcdSet8S (PcdDefaultBootOs, WBP_DEFAULT_REMEMBERED);
      DEBUG ((DEBUG_INFO, "BootSettings: DefaultBootOs remembered: %r\n", Status));
    }

    //
    // Stored here too: with the system that ran last in front, it may be first
    // already, which DefaultBoot.c does not take for a choice.
    //
    PlatformStoreDefault (&Options[Index]);
    PlatformMoveBootOptionToFront (Options[Index].OptionNumber);
    DEBUG ((
      DEBUG_INFO,
      "BootSettings: default Boot%04x \"%s\", moved to the front of BootOrder\n",
      (UINT32)Options[Index].OptionNumber,
      Options[Index].Description
      ));
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
}

STATIC
EFI_HII_CONFIG_ROUTING_PROTOCOL *
BootSettingsRouting (
  VOID
  )
{
  STATIC EFI_HII_CONFIG_ROUTING_PROTOCOL  *Routing;

  if (Routing == NULL) {
    gBS->LocateProtocol (&gEfiHiiConfigRoutingProtocolGuid, NULL, (VOID **)&Routing);
  }

  return Routing;
}

STATIC
EFI_STATUS
EFIAPI
BootSettingsExtractConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Request,
  OUT EFI_STRING                            *Progress,
  OUT EFI_STRING                            *Results
  )
{
  EFI_STATUS                       Status;
  EFI_HII_CONFIG_ROUTING_PROTOCOL  *Routing;
  BOOT_SETTINGS_DATA               Data;
  EFI_STRING                       ConfigHdr;
  EFI_STRING                       ConfigRequest;
  EFI_STRING                       Allocated;
  UINTN                            Size;

  if ((Progress == NULL) || (Results == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Progress = Request;
  if ((Request != NULL) && !HiiIsConfigHdrMatch (Request, &gRockchipBootSettingsFormSetGuid, mStorageName)) {
    return EFI_NOT_FOUND;
  }

  Routing = BootSettingsRouting ();
  if (Routing == NULL) {
    return EFI_NOT_FOUND;
  }

  BootSettingsRead (&Data);

  Allocated     = NULL;
  ConfigRequest = Request;
  if ((Request == NULL) || (StrStr (Request, L"OFFSET") == NULL)) {
    //
    // The whole storage.
    //
    ConfigHdr = HiiConstructConfigHdr (&gRockchipBootSettingsFormSetGuid, mStorageName, mDriverHandle);
    if (ConfigHdr == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Size      = (StrLen (ConfigHdr) + 32 + 1) * sizeof (CHAR16);
    Allocated = AllocateZeroPool (Size);
    if (Allocated == NULL) {
      FreePool (ConfigHdr);
      return EFI_OUT_OF_RESOURCES;
    }

    UnicodeSPrint (Allocated, Size, L"%s&OFFSET=0&WIDTH=%016LX", ConfigHdr, (UINT64)sizeof (Data));
    FreePool (ConfigHdr);
    ConfigRequest = Allocated;
  }

  Status = Routing->BlockToConfig (Routing, ConfigRequest, (UINT8 *)&Data, sizeof (Data), Results, Progress);

  if (Allocated != NULL) {
    FreePool (Allocated);
    *Progress = (Request == NULL) ? NULL : Request + StrLen (Request);
  }

  return Status;
}

STATIC
EFI_STATUS
EFIAPI
BootSettingsRouteConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Configuration,
  OUT EFI_STRING                            *Progress
  )
{
  EFI_STATUS                       Status;
  EFI_HII_CONFIG_ROUTING_PROTOCOL  *Routing;
  BOOT_SETTINGS_DATA               Old;
  BOOT_SETTINGS_DATA               New;
  UINTN                            Size;

  if ((Configuration == NULL) || (Progress == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Progress = Configuration;
  if (!HiiIsConfigHdrMatch (Configuration, &gRockchipBootSettingsFormSetGuid, mStorageName)) {
    return EFI_NOT_FOUND;
  }

  Routing = BootSettingsRouting ();
  if (Routing == NULL) {
    return EFI_NOT_FOUND;
  }

  BootSettingsRead (&Old);
  CopyMem (&New, &Old, sizeof (New));
  Size   = sizeof (New);
  Status = Routing->ConfigToBlock (Routing, Configuration, (UINT8 *)&New, &Size, Progress);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  BootSettingsWrite (&Old, &New);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
BootSettingsCallback (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  EFI_BROWSER_ACTION                    Action,
  IN  EFI_QUESTION_ID                       QuestionId,
  IN  UINT8                                 Type,
  IN  EFI_IFR_TYPE_VALUE                    *Value,
  OUT EFI_BROWSER_ACTION_REQUEST            *ActionRequest
  )
{
  if ((Action == EFI_BROWSER_ACTION_FORM_OPEN) && (QuestionId == BOOT_SETTINGS_KEY_FORM_OPEN)) {
    BootSettingsUpdateForm ();
    return EFI_SUCCESS;
  }

  return EFI_UNSUPPORTED;
}

STATIC EFI_HII_CONFIG_ACCESS_PROTOCOL  mConfigAccess = {
  BootSettingsExtractConfig,
  BootSettingsRouteConfig,
  BootSettingsCallback
};

VOID
PlatformInstallBootSettings (
  VOID
  )
{
  EFI_STATUS  Status;

  if (mHiiHandle != NULL) {
    return;
  }

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mDriverHandle,
                  &gEfiDevicePathProtocolGuid,
                  &mDevicePath,
                  &gEfiHiiConfigAccessProtocolGuid,
                  &mConfigAccess,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: no Boot Settings page: %r\n", __func__, Status));
    return;
  }

  mHiiHandle = HiiAddPackages (
                 &gRockchipBootSettingsFormSetGuid,
                 mDriverHandle,
                 BootSettingsVfrBin,
                 PlatformBootManagerLibStrings,
                 NULL
                 );
  if (mHiiHandle == NULL) {
    DEBUG ((DEBUG_WARN, "%a: no Boot Settings page: HiiAddPackages failed\n", __func__));
    gBS->UninstallMultipleProtocolInterfaces (
           mDriverHandle,
           &gEfiDevicePathProtocolGuid,
           &mDevicePath,
           &gEfiHiiConfigAccessProtocolGuid,
           &mConfigAccess,
           NULL
           );
    mDriverHandle = NULL;
    return;
  }

  BootSettingsUpdateForm ();
}
