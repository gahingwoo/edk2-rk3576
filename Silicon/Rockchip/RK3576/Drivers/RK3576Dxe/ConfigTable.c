/** @file
 *
 *  RK3576 ACPI / Device Tree config table mode management.
 *
 *  SetupConfigTableVariables: called at driver entry. Reads HII EFI variables
 *  and seeds the dynamic PCDs consumed by AcpiPlatformDxe and FdtPlatformDxe.
 *  When no saved variable exists the FixedPcd default is used.
 *
 *  ApplyConfigTableVariables: called after HII variables are applied. Nothing
 *  to do here, because the PCDs are read directly by the platform drivers.
 *
 *  Copyright (c) 2020, Jeremy Linton
 *  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/RockchipPlatformLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <VarStoreData.h>

#include "RK3576DxeFormSetGuid.h"
#include "ConfigTable.h"
#include "SettingStored.h"

typedef struct {
  UINT32    Id;
  CHAR16    *SupportedVarString;
} FDT_COMPAT_MODE_VAR;

STATIC FDT_COMPAT_MODE_VAR  mFdtCompatModeVarTable[] = {
  { FDT_COMPAT_MODE_VENDOR,   L"FdtCompatModeVendorSupported"   },
  { FDT_COMPAT_MODE_MAINLINE, L"FdtCompatModeMainlineSupported" },
};

STATIC
BOOLEAN
IsFdtCompatModeSupported (
  IN UINT32  CompatMode
  )
{
  return PlatformGetDtbFileGuid (CompatMode) != NULL;
}

STATIC
BOOLEAN
IsAcpiPcieEcamCompatModeSupported (
  IN UINT32  CompatMode
  )
{
  switch (CompatMode) {
    case ACPI_PCIE_ECAM_COMPAT_MODE_AUTO:
    case ACPI_PCIE_ECAM_COMPAT_MODE_SINGLE_DEV:
    case ACPI_PCIE_ECAM_COMPAT_MODE_NXPMX6:
    case ACPI_PCIE_ECAM_COMPAT_MODE_GRAVITON:
      return TRUE;
  }

  return FALSE;
}

VOID
EFIAPI
ApplyConfigTableVariables (
  VOID
  )
{
  /* Nothing to do here: PCDs are read directly by AcpiPlatformDxe / FdtPlatformDxe. */
}

VOID
EFIAPI
SetupConfigTableVariables (
  VOID
  )
{
  UINTN                            Size;
  UINT32                           Var32;
  UINT8                            Var8;
  UINT8                            VarFrom;
  EFI_STATUS                       Status;
  UINTN                            Index;
  UINT32                           FirstFdtCompatModeSupported;
  FDT_OVERRIDE_PATH_VARSTORE_DATA  FdtOverridePath;

  //
  // ConfigTableMode: seeds PcdConfigTableMode used by both platform drivers.
  //
  Size   = sizeof (UINT32);
  Status = gRT->GetVariable (
                  L"ConfigTableMode",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var32
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet32S (PcdConfigTableMode, FixedPcdGet32 (PcdConfigTableModeDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiPcieEcamCompatMode: controls PCIe ECAM quirk in ACPI mode.
  //
  Size   = sizeof (UINT32);
  Status = gRT->GetVariable (
                  L"AcpiPcieEcamCompatMode",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var32
                  );
  if (EFI_ERROR (Status) || !IsAcpiPcieEcamCompatModeSupported (Var32)) {
    Status = PcdSet32S (PcdAcpiPcieEcamCompatMode, FixedPcdGet32 (PcdAcpiPcieEcamCompatModeDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiFanControl, "Fan Mode": Always on or Off (no fan SSDT; Off holds the
  // fan at 0%) or the trip points the fan SSDT gets (ACPI_FAN_MODE_*).  The option is only shown on a board
  // that has one (AcpiFanControlSupported).
  //
  Var8   = FixedPcdGetBool (PcdAcpiFanControlSupported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiFanControlSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiFanControl",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status) || (Var8 > ACPI_FAN_MODE_MAX)) {
    Status = PcdSet8S (PcdAcpiFanControl, FixedPcdGet8 (PcdAcpiFanControlDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiCpuIdleStates: which _LPI SSDT is installed, CpuIdle.asl (1, WFI
  // and core power-down) or CpuIdleWfi.asl (0, WFI only).
  // Every board that builds ACPI tables carries it, so there is no
  // "supported" variable.
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiCpuIdleStates",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiCpuIdleStates, FixedPcdGet8 (PcdAcpiCpuIdleStatesDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiGpu: whether Windows sees the display and the GPU.
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiGpu",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status) || (Var8 > ACPI_GPU_ONCE)) {
    Status = PcdSet8S (PcdAcpiGpu, FixedPcdGet8 (PcdAcpiGpuDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiNpu: whether the NPU is powered and its SSDT installed.  The option
  // is only shown on a board that can set the NPU rail (AcpiNpuSupported:
  // the board names its RK806's I2C bus, see Npu.c).
  //
  Var8   = (FixedPcdGet32 (PcdRk806I2cBase) != 0) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiNpuSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiNpu",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiNpu, FixedPcdGet8 (PcdAcpiNpuDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiVdec: whether the video decoder is powered and its SSDT installed.
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiVdec",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiVdec, FixedPcdGet8 (PcdAcpiVdecDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiSdioWifi: whether the board powers and probes its SDIO Wi-Fi module
  // and installs the Wi-Fi SSDT.  Shown only on a board that has both
  // (AcpiSdioWifiSupported).
  //
  Var8   = FixedPcdGetBool (PcdAcpiSdioWifiSupported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiSdioWifiSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiSdioWifi",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiSdioWifi, FixedPcdGet8 (PcdAcpiSdioWifiDefault));
    SETTING_STORED (Status);
  }

  //
  // UsbcDp: DisplayPort Alt Mode on the USB-C port (UsbHcd, the board's
  // UsbTypeCDpAltModeEnter).  Shown only on a board that does it
  // (UsbcDpSupported).
  //
  Var8   = FixedPcdGetBool (PcdUsbcDpSupported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"UsbcDpSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"UsbcDp",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  //
  // Firmware 0.7.1 and older stored their default, off, at the first start.  A
  // board whose default is on now takes it once: UsbcDpDefault is the default
  // the stored setting was last given.  What the user sets after that stays.
  //
  Size    = sizeof (UINT8);
  VarFrom = 0;
  if (EFI_ERROR (gRT->GetVariable (
                        L"UsbcDpDefault",
                        &gRK3576DxeFormSetGuid,
                        NULL,
                        &Size,
                        &VarFrom
                        )))
  {
    VarFrom = 0;
  }

  if (EFI_ERROR (Status) || (VarFrom != FixedPcdGet8 (PcdUsbcDpDefault))) {
    Status = PcdSet8S (PcdUsbcDp, FixedPcdGet8 (PcdUsbcDpDefault));
    SETTING_STORED (Status);
  }

  if (VarFrom != FixedPcdGet8 (PcdUsbcDpDefault)) {
    VarFrom = FixedPcdGet8 (PcdUsbcDpDefault);
    Status  = gRT->SetVariable (
                     L"UsbcDpDefault",
                     &gRK3576DxeFormSetGuid,
                     EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                     sizeof (VarFrom),
                     &VarFrom
                     );
    SETTING_STORED (Status);
  }

  //
  // Pin40Uart / Pin40RhProxy: the 40-pin header's UARTs, and its GPIO, I2C
  // and SPI for applications.  Shown only on a board whose library and
  // AcpiTables describe its header (Pin40Supported).
  //
  Var8   = FixedPcdGetBool (PcdPin40Supported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"Pin40Supported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"Pin40Uart",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdPin40Uart, FixedPcdGet8 (PcdPin40UartDefault));
    SETTING_STORED (Status);
  }

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"Pin40RhProxy",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdPin40RhProxy, FixedPcdGet8 (PcdPin40RhProxyDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiHibernate: whether the FACS is installed (Facs.aslc).
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiHibernate",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiHibernate, FixedPcdGet8 (PcdAcpiHibernateDefault));
    SETTING_STORED (Status);
  }

  //
  // HwWatchdog: whether RK3576AcpiPlatformDxe prepares WDT_NS and installs
  // the WDAT for an ACPI OS (Wdat.aslc).
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"HwWatchdog",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdHwWatchdog, FixedPcdGet8 (PcdHwWatchdogDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiPwrKey: the RK806 power key as the OS's power button.  Shown only on
  // a board with a button on the RK806's PWRON pin whose RK806 the firmware
  // reaches (AcpiPwrKeySupported).
  //
  Var8   = (FixedPcdGetBool (PcdAcpiPwrKeySupported) && (FixedPcdGet32 (PcdRk806I2cBase) != 0)) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiPwrKeySupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiPwrKey",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiPwrKey, FixedPcdGet8 (PcdAcpiPwrKeyDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiLeds: the board's LEDs for the OS.  Shown only on a board whose
  // AcpiTables carry an LED SSDT (AcpiLedsSupported).
  //
  Var8   = FixedPcdGetBool (PcdAcpiLedsSupported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiLedsSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiLeds",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiLeds, FixedPcdGet8 (PcdAcpiLedsDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiSaradc: the SARADC and the board's keys on it for the OS.  Shown
  // only on a board whose AcpiTables carry a SARADC SSDT
  // (AcpiSaradcSupported).
  //
  Var8   = FixedPcdGetBool (PcdAcpiSaradcSupported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiSaradcSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiSaradc",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiSaradc, FixedPcdGet8 (PcdAcpiSaradcDefault));
    SETTING_STORED (Status);
  }

  //
  // AcpiVenc: the video encoder for the OS (Venc.asl).  Shown only on a board
  // whose AcpiTables have it (AcpiVencSupported).
  //
  Var8   = FixedPcdGetBool (PcdAcpiVencSupported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiVencSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiVenc",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  //
  // Firmware 0.7.0 stored its default, off, at the first start.  A board whose
  // default is on now takes it once: AcpiVencDefault is the default the stored
  // setting was last given.  What the user sets after that stays.
  //
  Size     = sizeof (UINT8);
  VarFrom  = 0;
  if (EFI_ERROR (gRT->GetVariable (
                        L"AcpiVencDefault",
                        &gRK3576DxeFormSetGuid,
                        NULL,
                        &Size,
                        &VarFrom
                        )))
  {
    VarFrom = 0;
  }

  if (EFI_ERROR (Status) || (VarFrom != FixedPcdGet8 (PcdAcpiVencDefault))) {
    Status = PcdSet8S (PcdAcpiVenc, FixedPcdGet8 (PcdAcpiVencDefault));
    SETTING_STORED (Status);
  }

  if (VarFrom != FixedPcdGet8 (PcdAcpiVencDefault)) {
    VarFrom = FixedPcdGet8 (PcdAcpiVencDefault);
    Status  = gRT->SetVariable (
                     L"AcpiVencDefault",
                     &gRK3576DxeFormSetGuid,
                     EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                     sizeof (VarFrom),
                     &VarFrom
                     );
    SETTING_STORED (Status);
  }

  //
  // AcpiUsbcPort: the USB-C port chip for the OS (the board's UsbC.asl).  Shown
  // only on a board that has it (AcpiUsbcPortSupported).
  //
  Var8   = FixedPcdGetBool (PcdAcpiUsbcPortSupported) ? 1 : 0;
  Status = gRT->SetVariable (
                  L"AcpiUsbcPortSupported",
                  &gRK3576DxeFormSetGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (Var8),
                  &Var8
                  );
  SETTING_STORED (Status);

  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"AcpiUsbcPort",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdAcpiUsbcPort, FixedPcdGet8 (PcdAcpiUsbcPortDefault));
    SETTING_STORED (Status);
  }

  //
  // Publish which FDT compat modes are actually supported (have an embedded DTB).
  // The HII form grays out the selector when only one mode is available.
  //
  FirstFdtCompatModeSupported = FDT_COMPAT_MODE_UNSUPPORTED;

  for (Index = 0; Index < ARRAY_SIZE (mFdtCompatModeVarTable); Index++) {
    FDT_COMPAT_MODE_VAR  CompatModeVar       = mFdtCompatModeVarTable[Index];
    UINT8                CompatModeSupported = IsFdtCompatModeSupported (CompatModeVar.Id);

    Status = gRT->SetVariable (
                    CompatModeVar.SupportedVarString,
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS,
                    sizeof (CompatModeSupported),
                    &CompatModeSupported
                    );
    SETTING_STORED (Status);

    if (CompatModeSupported &&
        (FirstFdtCompatModeSupported == FDT_COMPAT_MODE_UNSUPPORTED))
    {
      FirstFdtCompatModeSupported = CompatModeVar.Id;
    }
  }

  //
  // FdtCompatMode
  //
  Size   = sizeof (UINT32);
  Status = gRT->GetVariable (
                  L"FdtCompatMode",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var32
                  );
  if (EFI_ERROR (Status) || !IsFdtCompatModeSupported (Var32)) {
    UINT32  FdtCompatModeDefault = FixedPcdGet32 (PcdFdtCompatModeDefault);
    if (!IsFdtCompatModeSupported (FdtCompatModeDefault)) {
      FdtCompatModeDefault = FirstFdtCompatModeSupported;
    }

    Status = PcdSet32S (PcdFdtCompatMode, FdtCompatModeDefault);
    SETTING_STORED (Status);
  }

  //
  // FdtForceGop
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"FdtForceGop",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdFdtForceGop, FixedPcdGet8 (PcdFdtForceGopDefault));
    SETTING_STORED (Status);
  }

  //
  // FdtSupportOverrides
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"FdtSupportOverrides",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdFdtSupportOverrides, FixedPcdGet8 (PcdFdtSupportOverridesDefault));
    SETTING_STORED (Status);
  }

  //
  // FdtOverrideFixup
  //
  Size   = sizeof (UINT8);
  Status = gRT->GetVariable (
                  L"FdtOverrideFixup",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &Var8
                  );
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdFdtOverrideFixup, FixedPcdGet8 (PcdFdtOverrideFixupDefault));
    SETTING_STORED (Status);
  }

  //
  // FdtOverrideBasePath
  //
  Size   = sizeof (FDT_OVERRIDE_PATH_VARSTORE_DATA);
  Status = gRT->GetVariable (
                  L"FdtOverrideBasePath",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &FdtOverridePath
                  );
  if (EFI_ERROR (Status) || (FdtOverridePath.Path[0] == L' ')) {
    if (FixedPcdGetSize (PcdFdtOverrideBasePathDefault) <= Size) {
      Status = PcdSetPtrS (PcdFdtOverrideBasePath, &Size, FixedPcdGetPtr (PcdFdtOverrideBasePathDefault));
    } else {
      ASSERT (FALSE);
      ZeroMem (&FdtOverridePath, Size);
      Status = PcdSetPtrS (PcdFdtOverrideBasePath, &Size, &FdtOverridePath);
    }

    SETTING_STORED (Status);
  }

  //
  // FdtOverrideOverlayPath
  //
  Size   = sizeof (FDT_OVERRIDE_PATH_VARSTORE_DATA);
  Status = gRT->GetVariable (
                  L"FdtOverrideOverlayPath",
                  &gRK3576DxeFormSetGuid,
                  NULL,
                  &Size,
                  &FdtOverridePath
                  );
  if (EFI_ERROR (Status) || (FdtOverridePath.Path[0] == L' ')) {
    if (FixedPcdGetSize (PcdFdtOverrideOverlayPathDefault) <= Size) {
      Status = PcdSetPtrS (PcdFdtOverrideOverlayPath, &Size, FixedPcdGetPtr (PcdFdtOverrideOverlayPathDefault));
    } else {
      ASSERT (FALSE);
      ZeroMem (&FdtOverridePath, Size);
      Status = PcdSetPtrS (PcdFdtOverrideOverlayPath, &Size, &FdtOverridePath);
    }

    SETTING_STORED (Status);
  }
}
