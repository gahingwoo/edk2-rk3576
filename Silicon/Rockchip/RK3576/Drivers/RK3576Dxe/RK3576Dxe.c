/** @file
 *
 *  RK3576 SoC DXE init driver (Radxa ROCK 4D)
 *
 *  Initializes: Display, ComboPHY, LED, early platform config.
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/HiiLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/RockchipPlatformLib.h>
#include <Library/GpioLib.h>
#include <Library/Rk3576TsadcLib.h>
#include <Protocol/DevicePath.h>
#include <VarStoreData.h>
/*
 * Force RK3576's own Soc.h via relative path so the shared __SOC_H__ guard
 * fires here first. That keeps RK3588/Include/Soc.h (which appears earlier
 * on the compiler search path due to RK3588.dec in [Packages]) from shadowing
 * the RK3576-specific register definitions.
 */
#include "../../Include/Soc.h"
#include "RK3576DxeFormSetGuid.h"
#include "ConfigTable.h"
#include "Gpu.h"
#include "GpuRail.h"
#include "Npu.h"
#include "Vdec.h"
#include "Saradc.h"
#include "Pin40.h"
#include "CpuPerf.h"
#include "Display.h"
#include "ComboPhy.h"
#include <Guid/BootSettingsFormSet.h>

extern UINT8  RK3576DxeHiiBin[];
extern UINT8  RK3576DxeStrings[];

STATIC EFI_HANDLE  mRK3576DxeHandle = NULL;

/*
 * HII vendor device path for attaching HII package lists.
 */
typedef struct {
  VENDOR_DEVICE_PATH        VendorDevicePath;
  EFI_DEVICE_PATH_PROTOCOL  End;
} HII_VENDOR_DEVICE_PATH;

STATIC HII_VENDOR_DEVICE_PATH  mVendorDevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      {
        (UINT8)(sizeof (VENDOR_DEVICE_PATH)),
        (UINT8)((sizeof (VENDOR_DEVICE_PATH)) >> 8)
      }
    },
    RK3576DXE_FORMSET_GUID
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 }
  }
};

/*
 * Set TargetId, in every language the package list has, to Prefix (if any)
 * followed by SourceId in that language.  HiiSetString() with a NULL
 * language writes one text into every language, so a string that has to
 * stay translated is set one language at a time.
 */
STATIC
VOID
RK3576SetStringPerLanguage (
  IN EFI_HII_HANDLE  HiiHandle,
  IN EFI_STRING_ID   TargetId,
  IN CONST CHAR16    *Prefix OPTIONAL,
  IN EFI_STRING_ID   SourceId
  )
{
  CHAR8   *Languages;
  CHAR8   *Lang;
  CHAR8   *Next;
  CHAR16  *Source;
  CHAR16  Text[128];

  Languages = HiiGetSupportedLanguages (HiiHandle);
  if (Languages == NULL) {
    return;
  }

  for (Lang = Languages; *Lang != '\0'; Lang = Next) {
    for (Next = Lang; (*Next != '\0') && (*Next != ';'); Next++) {
    }

    if (*Next == ';') {
      *Next++ = '\0';
    }

    Source = HiiGetString (HiiHandle, SourceId, Lang);
    if (Source == NULL) {
      continue;
    }

    if (Prefix != NULL) {
      UnicodeSPrint (Text, sizeof (Text), L"%s %s", Prefix, Source);
    } else {
      UnicodeSPrint (Text, sizeof (Text), L"%s", Source);
    }

    HiiSetString (HiiHandle, TargetId, Text, Lang);
    FreePool (Source);
  }

  FreePool (Languages);
}

/*
 * Register the HII package list (VFR form + UNI strings) so the UEFI
 * setup browser shows the ROCK 4D / RK3576 Configuration page.
 */
STATIC
EFI_STATUS
RK3576InstallHiiPages (
  VOID
  )
{
  EFI_STATUS      Status;
  EFI_HII_HANDLE  HiiHandle;
  EFI_HANDLE      DriverHandle;
  CHAR8           *PlatformName;
  CHAR16          Name[64];

  DriverHandle = NULL;
  Status       = gBS->InstallMultipleProtocolInterfaces (
                        &DriverHandle,
                        &gEfiDevicePathProtocolGuid,
                        &mVendorDevicePath,
                        NULL
                        );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  HiiHandle = HiiAddPackages (
                &gRK3576DxeFormSetGuid,
                DriverHandle,
                RK3576DxeStrings,
                RK3576DxeHiiBin,
                NULL
                );
  if (HiiHandle == NULL) {
    gBS->UninstallMultipleProtocolInterfaces (
           DriverHandle,
           &gEfiDevicePathProtocolGuid,
           &mVendorDevicePath,
           NULL
           );
    return EFI_OUT_OF_RESOURCES;
  }

  //
  // Name the form after the board that is actually running.  This driver is
  // shared by every RK3576 board, and the static title in RK3576DxeHii.uni
  // said "ROCK 4D / RK3576 Platform Configuration" on all of them, so a
  // CM5-IO owner opening Setup was told they had a ROCK 4D.
  //
  // A failure here costs nothing but the fallback string, so it is not
  // propagated.
  //
  // The title is set per language: the board name, then "Platform
  // Configuration" in that language.
  //
  PlatformName = (CHAR8 *)PcdGetPtr (PcdPlatformName);
  if ((PlatformName != NULL) && (PlatformName[0] != '\0')) {
    UnicodeSPrint (Name, sizeof (Name), L"%a", PlatformName);
    RK3576SetStringPerLanguage (
      HiiHandle,
      STRING_TOKEN (STR_FORM_SET_TITLE),
      Name,
      STRING_TOKEN (STR_PLATFORM_CONFIGURATION)
      );
  }

  return EFI_SUCCESS;
}


STATIC
VOID
RK3576InitStatusLed (
  VOID
  )
{
  UINT8   LedGpio    = PcdGet8  (PcdStatusLedGpio);
  BOOLEAN LedPolarity = PcdGetBool (PcdStatusLedGpioPolarity);

  if (LedGpio == 0xFF) {
    return;  /* No status LED configured */
  }

  /* Power LED on (active high = TRUE means ON) */
  PlatformSetStatusLed (LedPolarity);
  DEBUG ((DEBUG_INFO, "RK3576Dxe: Status LED GPIO%u set to %u\n",
          LedGpio, LedPolarity));
}

/*
 * Start the board's cooling fan at full speed and leave it running, or, with
 * "Fan Mode" set to Off, hold it at 0%.
 *
 * Boards that leave PcdPwmFanSpeedDefault at 0 (the ROCK 4D) skip this
 * entirely, so their fan pins and PWM blocks are not touched.
 *
 * Always 100%: the pin is held at its on level and never switches.  A
 * partial duty made the TaishanPi 3M's fan whine (TaishanPi3M.dsc).  Which
 * level is "on" is each board's PwmFanSetSpeed: the TaishanPi 3M's pin is
 * high for on, the CM5-IO's is inverted, low for on (RockchipPlatformLib.c
 * of each board says why).  The old "Fan" option (variable CoolingFan) is
 * gone, and a value left in NV storage by an older build is deleted here so
 * it cannot come back; "Fan Mode" Off (ACPI_FAN_MODE_OFF, a value the old
 * option never stored) is the one way to keep the fan off.  Off still sets
 * the pin up and writes 0%, rather than leaving the pad alone, so that the
 * fan's level is the board's "off" level whatever it was before.  Off is
 * for a board with enough passive cooling; the 115 C _CRT (Thermal.asl)
 * and the 120 C TSHUT (Rk3576TsadcLib.c) are the same as in every mode.
 *
 * The fan is left as set after ExitBootServices on purpose.  "Fan Mode"
 * Performance, Balanced or Quiet (Fan.asl) lets Windows turn it off and on
 * again from the thermal zone; in Always on and Off nothing does.  Linux's
 * pwm-fan takes the channel over when it probes.
 */
STATIC
VOID
RK3576InitCoolingFan (
  VOID
  )
{
  if (FixedPcdGet32 (PcdPwmFanSpeedDefault) == 0) {
    return;
  }

  gRT->SetVariable (L"CoolingFan", &gRK3576DxeFormSetGuid, 0, 0, NULL);

  PwmFanIoSetup ();

  if (FixedPcdGetBool (PcdAcpiFanControlSupported) &&
      (PcdGet8 (PcdAcpiFanControl) == ACPI_FAN_MODE_OFF))
  {
    PwmFanSetSpeed (0);
    DEBUG ((DEBUG_ERROR, "RK3576Dxe: cooling fan held at 0%% (Fan Mode: Off)\n"));
    return;
  }

  PwmFanSetSpeed (100);
  DEBUG ((DEBUG_ERROR, "RK3576Dxe: cooling fan on, full speed\n"));
}

/*
 * Boot-time register snapshot, OFF by default.  Read this before turning it on.
 *
 * This driver used to open with a dozen MmioRead32() calls inside
 * DEBUG((DEBUG_INFO, ...)) argument lists, two of them against VOP2
 * (REG_CFG_DONE and HDMI0_IF_CTRL).  DEBUG() does *not* compile its arguments
 * away here: MDEPKG_NDEBUG is defined nowhere in the DSC tree, DebugLib is
 * BaseDebugLibSerialPort in both DEBUG and RELEASE, and PcdDebugPropertyMask
 * is 0x2F, so DebugPrintEnabled() is TRUE and every argument is evaluated.
 * Those reads therefore ran on *every* boot of *every* image, including the
 * ones built to measure the display with all instrumentation "compiled out".
 *
 * They land in a specific place: this driver installs
 * gRockchipPlatformConfigAppliedProtocolGuid at the end of its entry point,
 * and LcdGraphicsOutputDxe depexes on it.  So the reads happen after the SPL
 * has left VOP2 in whatever state it left it in, and before we touch it:
 * exactly the window the intermittent-HDMI work has never characterised.
 *
 * Keep this at 0 for any success-rate measurement, or the measurement is of
 * the firmware plus its instrumentation.  See the memory notes
 * project_rk3576_dump_breaks_hdmi and project_rk3576_hdmi_intermittent.
 */
#define RK3576_DXE_ENTRY_REG_DUMP  0

STATIC
VOID
RK3576DumpEntryState (
  VOID
  )
{
 #if RK3576_DXE_ENTRY_REG_DUMP
  DEBUG ((DEBUG_INFO, "================================================================\n"));
  DEBUG ((DEBUG_INFO, "  RK3576 SoC DXE Init: entry register snapshot\n"));
  DEBUG ((DEBUG_INFO, "    IOC_GRF     0x26040000  HDMI_HPD_STATUS@0xA440 = 0x%08x\n",
          MmioRead32 (0x26040000 + 0xA440)));
  DEBUG ((DEBUG_INFO, "    VO0_GRF     0x2601A000  SOC_CON14@0x0038       = 0x%08x\n",
          MmioRead32 (0x2601A000 + 0x0038)));
  DEBUG ((DEBUG_INFO, "    HDPTXPHYGRF 0x26032000  HDPTX_STATUS@0x80      = 0x%08x\n",
          MmioRead32 (0x26032000 + 0x80)));
  DEBUG ((DEBUG_INFO, "    PMU1CRU     0x27220000  SOFTRST_CON01@0xA04    = 0x%08x\n",
          MmioRead32 (0x27220000 + 0xA04)));
  DEBUG ((DEBUG_INFO, "    VOP2        0x27D00000  REG_CFG_DONE           = 0x%08x\n",
          MmioRead32 (0x27D00000 + 0x0)));
  DEBUG ((DEBUG_INFO, "    VOP2        0x27D00000  HDMI0_IF_CTRL@0x184    = 0x%08x\n",
          MmioRead32 (0x27D00000 + 0x184)));
  DEBUG ((DEBUG_INFO, "    IOC_GRF     0x26040000  GPIO4_PC_IOMUX@0xA390  = 0x%08x (want 0x9999 post-init)\n",
          MmioRead32 (0x26040000 + 0xA390)));
  DEBUG ((DEBUG_INFO, "    PMU1CRU     0x27220000  CLKGATE_CON0@0x800     = 0x%08x (bit1=PCLK_HDPTX_APB)\n",
          MmioRead32 (0x27220000 + 0x800)));
  DEBUG ((DEBUG_INFO, "    PMU1CRU     0x27220000  CLKGATE_CON5@0x814     = 0x%08x (bit0=PCLK_PMUPHY_ROOT)\n",
          MmioRead32 (0x27220000 + 0x814)));
  DEBUG ((DEBUG_INFO, "    CRU         0x27200000  CLKGATE_CON64@0x900    = 0x%08x (VOP/HDMI gates)\n",
          MmioRead32 (0x27200000 + 0x900)));
  DEBUG ((DEBUG_INFO, "================================================================\n"));
 #endif
}

/**
  Make sure the ScreenshotTarget variable exists (the setup form needs
  it), with the default when it is missing or holds no known value.
  ScreenshotDxe reads it through PcdScreenshotTarget.
**/
STATIC
VOID
SetupScreenshotVariables (
  VOID
  )
{
  EFI_STATUS  Status;
  UINTN       Size;
  UINT8       Var8;

  Size   = sizeof (Var8);
  Status = gRT->GetVariable (L"ScreenshotTarget", &gRK3576DxeFormSetGuid, NULL, &Size, &Var8);
  if (EFI_ERROR (Status) || (Var8 > SCREENSHOT_TARGET_INTERNAL)) {
    Status = PcdSet8S (PcdScreenshotTarget, FixedPcdGet8 (PcdScreenshotTargetDefault));
    ASSERT_EFI_ERROR (Status);
  }
}

/**
  The same for NetworkTimeSync (NetworkTimeSyncDxe reads it through
  PcdNetworkTimeSync): only 0 and 1 mean anything.
**/
STATIC
VOID
SetupNetworkTimeSyncVariables (
  VOID
  )
{
  EFI_STATUS  Status;
  UINTN       Size;
  UINT8       Var8;

  Size   = sizeof (Var8);
  Status = gRT->GetVariable (L"NetworkTimeSync", &gRK3576DxeFormSetGuid, NULL, &Size, &Var8);
  if (EFI_ERROR (Status) || (Var8 > 1)) {
    Status = PcdSet8S (PcdNetworkTimeSync, FixedPcdGet8 (PcdNetworkTimeSyncDefault));
    ASSERT_EFI_ERROR (Status);
  }
}

/**
  The same for DefaultBootOs (PlatformBootManagerLib's DefaultBoot.c reads
  it through PcdDefaultBootOs): 0 to 5 and 255 mean something.  And for
  OsPickerTimeout (OsPicker.c, PcdOsPickerTimeout): 0 to 30 seconds (the
  Boot Settings page sets 1 to 30; 0, from an older firmware, reads as
  "normal boot").  And for BootStyle (BootSettings.c): 0 quick start, 1
  normal boot.
  StartLast (DefaultBoot.c): 0 off, 1 on.
**/
STATIC
VOID
SetupDefaultBootOsVariables (
  VOID
  )
{
  EFI_STATUS  Status;
  UINTN       Size;
  UINT8       Var8;

  Size   = sizeof (Var8);
  Status = gRT->GetVariable (L"DefaultBootOs", &gRK3576DxeFormSetGuid, NULL, &Size, &Var8);
  if (EFI_ERROR (Status) || ((Var8 > 5) && (Var8 != 255))) {
    Status = PcdSet8S (PcdDefaultBootOs, FixedPcdGet8 (PcdDefaultBootOsDefault));
    ASSERT_EFI_ERROR (Status);
  }

  Size   = sizeof (Var8);
  Status = gRT->GetVariable (L"OsPickerTimeout", &gRK3576DxeFormSetGuid, NULL, &Size, &Var8);
  if (EFI_ERROR (Status) || (Var8 > 30)) {
    Status = PcdSet8S (PcdOsPickerTimeout, FixedPcdGet8 (PcdOsPickerTimeoutDefault));
    ASSERT_EFI_ERROR (Status);
  }

  Size   = sizeof (Var8);
  Status = gRT->GetVariable (BOOT_STYLE_VARIABLE, &gRK3576DxeFormSetGuid, NULL, &Size, &Var8);
  if (EFI_ERROR (Status) || (Var8 > BOOT_STYLE_NORMAL)) {
    Var8   = BOOT_STYLE_QUICK;
    Status = gRT->SetVariable (
                    BOOT_STYLE_VARIABLE,
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Var8),
                    &Var8
                    );
    ASSERT_EFI_ERROR (Status);
  }

  Size   = sizeof (Var8);
  Status = gRT->GetVariable (START_LAST_VARIABLE, &gRK3576DxeFormSetGuid, NULL, &Size, &Var8);
  if (EFI_ERROR (Status) || (Var8 > START_LAST_ON)) {
    Var8   = START_LAST_OFF;
    Status = gRT->SetVariable (
                    START_LAST_VARIABLE,
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Var8),
                    &Var8
                    );
    ASSERT_EFI_ERROR (Status);
  }
}

/**
  The same for RtVarEmmcCommit, which RkFvbDxe (RkFvbRt.c) reads at
  EndOfDxe.  It has no PCD, so it is written here directly, with the
  attributes of its efivarstore in RK3576DxeHii.vfr and the form's
  default (0, off).

  The setup browser saves an efivarstore only when the variable already
  exists (HiiDatabaseDxe RouteConfigRespForEfiVarStore).  Without this, a
  fresh variable store failed every F10 in the form with "The variable
  does not exist!", although the other variable stores were saved.
**/
STATIC
VOID
SetupRtVarEmmcCommitVariables (
  VOID
  )
{
  EFI_STATUS  Status;
  UINTN       Size;
  UINT8       Var8;

  Size   = sizeof (Var8);
  Status = gRT->GetVariable (L"RtVarEmmcCommit", &gRK3576DxeFormSetGuid, NULL, &Size, &Var8);
  if (EFI_ERROR (Status) || (Size != sizeof (Var8)) || (Var8 > 1)) {
    Var8   = 0;
    Status = gRT->SetVariable (
                    L"RtVarEmmcCommit",
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Var8),
                    &Var8
                    );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "RK3576Dxe: could not create RtVarEmmcCommit: %r\n", Status));
    }
  }
}

/**
  The NPU, at EndOfDxe: its rail is set over I2C, and the bus is set up by
  I2cDxe, whose entry point may run after this driver's.
**/
STATIC
VOID
EFIAPI
RK3576NpuEndOfDxe (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  gBS->CloseEvent (Event);
  RK3576NpuPowerOn ();
}

EFI_STATUS
EFIAPI
RK3576EntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;

  //
  // Build identity, unconditional and at DEBUG_ERROR so it survives any
  // PcdDebugPrintErrorLevel setting.
  //
  // Two rounds of hardware work have been lost to "is the board even running
  // the image we just flashed", answered by guessing from whether some new
  // field appeared in the log. That was circular, since that field was the thing in
  // question. The stamp that used to answer it lived inside
  // RK_DISPLAY_DIAG_VARIABLE, which is 0, so it has not actually been emitted.
  //
  // __DATE__/__TIME__ only move when THIS file is recompiled, so
  // build_rock4d_uefi.sh touches it before every build. Do not rely on the
  // "UEFI firmware (version ... built at ...)" banner: it comes from a module
  // that has not been recompiled in months and reads the same in every image.
  //
  DEBUG ((DEBUG_ERROR, "RK3576Dxe: build %a %a\n", __DATE__, __TIME__));

  RK3576DumpEntryState ();

  /* Register HII form (ACPI/DT mode switcher) in the UEFI setup browser */
  Status = RK3576InstallHiiPages ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "RK3576Dxe: HII install failed: %r (non-fatal)\n", Status));
  }

  /* Early board platform init (WiFi power, PCIe power) */
  PlatformEarlyInit ();

  /* Seed display PCDs from NVRAM variables (or factory defaults) */
  SetupDisplayVariables ();

  /* Seed ConfigTable/FDT mode PCDs from HII NVRAM variables (or defaults) */
  SetupConfigTableVariables ();

  /* Seed ComboPHY mode PCDs from NVRAM, then initialize hardware */
  SetupComboPhyVariables ();
  ApplyComboPhyVariables ();

  /* Where ScreenshotDxe saves */
  SetupScreenshotVariables ();

  /* Whether NetworkTimeSyncDxe sets the clock from NTP */
  SetupNetworkTimeSyncVariables ();

  /* Which boot entry PlatformBootManagerLib puts first */
  SetupDefaultBootOsVariables ();

  /* Whether RkFvbDxe saves OS variable changes to the eMMC at reset */
  SetupRtVarEmmcCommitVariables ();

  /* Seed the GPU 775 mV option (GpuRail.c) */
  RK3576GpuRailSetupVariables ();

  /* Read the cluster clocks we were handed, and apply the configured rates */
  RK3576SetupCpuPerf ();

  /* Power the Mali-G52 for OS drivers that cannot (Windows) */
  RK3576GpuPowerOn ();

  /*
   * The NPU, only if setup asks for it, the OS gets ACPI and the board can
   * set the NPU rail: the Windows driver (woa-rockchip-npu) is its only user.
   * On by default; a board that cannot set the rail does not show the
   * option, so the default being on says nothing there and is not logged
   * as an error.
   */
  if ((PcdGet8 (PcdAcpiNpu) != 0) &&
      ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_ACPI) != 0))
  {
    EFI_EVENT  NpuEvent;

    if (!RK3576NpuSupported ()) {
      DEBUG ((DEBUG_INFO, "RK3576Dxe: NPU: this board cannot set the NPU rail; left off\n"));
    } else {
      Status = gBS->CreateEventEx (
                      EVT_NOTIFY_SIGNAL,
                      TPL_CALLBACK,
                      RK3576NpuEndOfDxe,
                      NULL,
                      &gEfiEndOfDxeEventGroupGuid,
                      &NpuEvent
                      );
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "RK3576Dxe: NPU: EndOfDxe event failed: %r, NPU left off\n", Status));
      }
    }
  }

  /*
   * The video decoder, only if setup asks for it and the OS gets ACPI: the
   * Windows driver (woa-rk3576 vdpu383) is its only user.  On by default.
   */
  if ((PcdGet8 (PcdAcpiVdec) != 0) &&
      ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_ACPI) != 0))
  {
    RK3576VdecPowerOn ();
  }

  /*
   * SDIO Wi-Fi, only if setup asks for it, the OS gets ACPI and the board has
   * a module the firmware knows (PcdAcpiSdioWifiSupported).  The board
   * library sets the pins and clocks, raises WL_REG_ON and probes the card;
   * RK3576AcpiPlatformDxe installs the Wi-Fi SSDT under the same option.
   * Off by default, and with it off nothing here touches the module.
   */
  if (FixedPcdGetBool (PcdAcpiSdioWifiSupported) &&
      (PcdGet8 (PcdAcpiSdioWifi) != 0) &&
      ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_ACPI) != 0))
  {
    Status = PlatformSdioWifiInit ();
    DEBUG ((DEBUG_ERROR, "RK3576Dxe: SDIO Wi-Fi on in setup, board init %r\n", Status));
  }

  /*
   * The 40-pin header's UARTs and its GPIO/I2C/SPI for Windows
   * applications: pins and clocks, only for the setup options that ask for
   * them, in ACPI mode, on a board that describes its header.  Off by
   * default, and with both off nothing here touches a pin.  See Pin40.c.
   */
  RK3576Pin40Init ();

  /* Initialize status LED */
  RK3576InitStatusLed ();

  /*
   * Temperature sensors and the hardware thermal shutdown (CRU reset at
   * PcdTsadcTshutTemp), if the board asks for it (PcdTsadcEnable).  Before
   * the fan, so the log shows the temperature the fan starts at.
   */
  Rk3576TsadcInit ();

  /*
   * SARADC converter clock at 1 MHz, for the OS driver of \_SB.ADC0, on a
   * board that declares it (PcdRk3576SaradcClockInit).  Clocks only.
   */
  RK3576SaradcClockInit ();

  /*
   * vdd_gpu_s0 and the GPU OTP bytes (PcdGpuRailReport), and where a
   * board offers it the setup option for 775 mV (PcdGpuRail775).  After the
   * TSADC, because the raise requires TSHUT armed.
   */
  RK3576GpuRailStart ();

  /* Board fan, if the board has one the firmware knows how to drive */
  RK3576InitCoolingFan ();

  /* Install protocol to signal platform config is applied */
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mRK3576DxeHandle,
                  &gRockchipPlatformConfigAppliedProtocolGuid, NULL,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "RK3576Dxe: Failed to install protocol: %r\n", Status));
  }

  /*
   * NOTE: A ReadyToBoot callback (RK3576HdmiRouteDump) used to be registered
   * here to dump VOP2/HDMI route registers post-display-init.  Those VOP2
   * register READS after Vop2Enable are NOT side-effect-free on RK3576: they
   * corrupt the live video stream feeding the HDMI TX (VID_MON timing goes
   * garbage) and the sink loses signal.  The dump is removed; do not re-add
   * VOP2 reads on a post-enable path.  See memory project_rk3576_dump_breaks_hdmi.
   */

  DEBUG ((DEBUG_INFO, "RK3576Dxe: Init complete\n"));
  return EFI_SUCCESS;
}
