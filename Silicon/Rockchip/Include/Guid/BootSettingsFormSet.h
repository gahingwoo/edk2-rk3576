/** @file

  The "Boot Settings" page (PlatformBootManagerLib, BootSettings.c): what
  starts by default, and whether the system picker is shown.  One form,
  reached from the front page, from Boot Maintenance Manager (both list it
  by its formset classes) and from RK3576 Platform Configuration > Boot (a
  goto to this formset).

  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#ifndef BOOT_SETTINGS_FORMSET_H_
#define BOOT_SETTINGS_FORMSET_H_

#define BOOT_SETTINGS_FORMSET_GUID \
  { 0x10db9f57, 0xb3c7, 0x4bc0, { 0x98, 0x5e, 0xdd, 0xf1, 0xc7, 0xd9, 0x21, 0x94 } }

#define BOOT_SETTINGS_FORM_ID  0x0001

//
// Boot Maintenance Manager (MdeModulePkg BootMaintenanceManagerUiLib,
// FormGuid.h): its formset and its boot options form, "Advanced Boot
// Options" here.
//
#define BOOT_SETTINGS_BMM_FORMSET_GUID \
  { 0x642237c7, 0x35d4, 0x472d, { 0x83, 0x65, 0x12, 0xe0, 0xcc, 0xf2, 0x7a, 0x22 } }
#define BOOT_SETTINGS_BMM_BOOT_FORM_ID  0x1014

//
// "Boot Style": the variable BootStyle (UINT8, NV+BS+RT, vendor GUID
// gRK3576DxeFormSetGuid like the other setup variables).  Absent reads as
// quick start.
//
#define BOOT_STYLE_VARIABLE  L"BootStyle"
#define BOOT_STYLE_QUICK   0    // the system picker
#define BOOT_STYLE_NORMAL  1    // the logo countdown and BootOrder

//
// "Start Last System Again": the variable StartLast (UINT8, as BootStyle).
// Absent reads as off.  DefaultBoot.c.
//
#define START_LAST_VARIABLE  L"StartLast"
#define START_LAST_OFF  0
#define START_LAST_ON   1

//
// No system to choose.
//
#define BOOT_SETTINGS_NO_SYSTEM  0xFFFF

//
// The form's buffer storage, "BootSettings".  It is not a variable: the
// page's config access fills it from BootOrder, DefaultBootOs, BootStyle
// and OsPickerTimeout, and writes it back to them (BootSettings.c).
//
#pragma pack(1)
typedef struct {
  UINT16    DefaultSystem;    // Boot#### of the default system
  UINT8     BootStyle;        // BOOT_STYLE_*
  UINT8     PickerTimeout;    // seconds, 1 to 30
  UINT8     StartLast;        // START_LAST_*
} BOOT_SETTINGS_DATA;
#pragma pack()

#define BOOT_SETTINGS_VARSTORE_ID  0x1000

#define BOOT_SETTINGS_KEY_FORM_OPEN       0x1100
#define BOOT_SETTINGS_KEY_DEFAULT_SYSTEM  0x1101

#define BOOT_SETTINGS_LABEL_SYSTEMS      0x2000
#define BOOT_SETTINGS_LABEL_SYSTEMS_END  0x2001

extern EFI_GUID  gRockchipBootSettingsFormSetGuid;

#endif // BOOT_SETTINGS_FORMSET_H_
