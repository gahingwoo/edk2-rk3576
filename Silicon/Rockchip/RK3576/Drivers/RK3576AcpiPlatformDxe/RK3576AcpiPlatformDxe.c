/** @file
 *
 *  ACPI platform driver for RK3576
 *
 *  Derived from Silicon/Rockchip/RK3588/Drivers/AcpiPlatformDxe/AcpiPlatformDxe.c
 *  Adapted for RK3576: uses RK3576_MCFG_TABLE, RK3576 PCIe addresses, and
 *  RK3576-specific DSDT device status fixups.
 *
 *  Copyright (c) 2020, Jeremy Linton
 *  Copyright (c) 2024, Mario Bălănică <mariobalanica02@gmail.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <IndustryStandard/AcpiAml.h>
#include <Protocol/EdidActive.h>
#include <Protocol/ExitBootServicesOsNotify.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/RockchipDsiPanel.h>
#include <Library/AcpiLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/Rk3576TsadcLib.h>
#include <AcpiTables.h>
#include <VarStoreData.h>

#include "AcpiHideDevice.h"
#include "Watchdog.h"

STATIC CONST EFI_GUID  mAcpiTableFile = {
  0x7E374E25, 0x8E01, 0x4FEE, { 0x87, 0xf2, 0x39, 0x0C, 0x23, 0xC6, 0x06, 0xCD }
};

STATIC EFI_ACPI_SDT_PROTOCOL        *mAcpiSdtProtocol;
STATIC EFI_ACPI_DESCRIPTION_HEADER  *mDsdtTable;

STATIC BOOLEAN  mIsSdmmcBoot = FALSE;
STATIC BOOLEAN  mGpuOff      = FALSE;   // "Windows graphics driver" is off for this start

#define SDT_PATTERN_LEN  (AML_NAME_SEG_SIZE + 1)

//
// Simple NameOp integer patcher.
// Does not allocate memory and can be safely used at ExitBootServices.
//
STATIC
EFI_STATUS
AcpiUpdateSdtNameInteger (
  IN  EFI_ACPI_DESCRIPTION_HEADER  *AcpiTable,
  IN  CHAR8                        Name[AML_NAME_SEG_SIZE],
  IN  UINTN                        Value
  )
{
  UINTN   Index;
  CHAR8   Pattern[SDT_PATTERN_LEN];
  UINT8   *SdtPtr;
  UINT32  DataSize;
  UINT32  ValueOffset;

  if (AcpiTable->Length <= SDT_PATTERN_LEN) {
    return EFI_INVALID_PARAMETER;
  }

  SdtPtr = (UINT8 *)AcpiTable;
  //
  // Do a single NameOp variable replacement. These are of the
  // form "08 XXXX SIZE VAL", where SIZE is: 0A=byte, 0B=word, 0C=dword,
  // XXXX is the name and VAL is the value.
  //
  Pattern[0] = AML_NAME_OP;
  CopyMem (Pattern + 1, Name, AML_NAME_SEG_SIZE);

  ValueOffset = SDT_PATTERN_LEN + 1;

  for (Index = 0; Index < (AcpiTable->Length - SDT_PATTERN_LEN); Index++) {
    if (CompareMem (SdtPtr + Index, Pattern, SDT_PATTERN_LEN) == 0) {
      switch (SdtPtr[Index + SDT_PATTERN_LEN]) {
        case AML_QWORD_PREFIX:
          DataSize = sizeof (UINT64);
          break;
        case AML_DWORD_PREFIX:
          DataSize = sizeof (UINT32);
          break;
        case AML_WORD_PREFIX:
          DataSize = sizeof (UINT16);
          break;
        case AML_ONE_OP:
        case AML_ZERO_OP:
          ValueOffset--;
        // Fallthrough
        case AML_BYTE_PREFIX:
          DataSize = sizeof (UINT8);
          break;
        default:
          return EFI_UNSUPPORTED;
      }

      CopyMem (SdtPtr + Index + ValueOffset, &Value, DataSize);
      return EFI_SUCCESS;
    }
  }

  return EFI_NOT_FOUND;
}

//
// Fill a NameOp buffer in place: "08 XXXX 11 PkgLength BufferSize bytes".
// The buffer keeps its size; Data goes at its start and the rest is zeroed.
// Only a buffer whose every byte is in the AML can be filled, which is why
// the ASL writes out its initialiser.
//
STATIC
EFI_STATUS
AcpiUpdateSdtNameBuffer (
  IN  EFI_ACPI_DESCRIPTION_HEADER  *AcpiTable,
  IN  CHAR8                        Name[AML_NAME_SEG_SIZE],
  IN  CONST UINT8                  *Data,
  IN  UINT32                       DataSize
  )
{
  UINT8   *Sdt;
  UINT8   *End;
  UINT8   *Pkg;
  UINT8   *Bytes;
  UINT32  PkgLength;
  UINT32  LengthBytes;
  UINT32  BufferSize;
  UINT32  Index;

  Sdt = (UINT8 *)AcpiTable;
  End = Sdt + AcpiTable->Length;

  for (Pkg = Sdt + sizeof (EFI_ACPI_DESCRIPTION_HEADER); Pkg + SDT_PATTERN_LEN + 1 < End; Pkg++) {
    if ((Pkg[0] != AML_NAME_OP) ||
        (CompareMem (Pkg + 1, Name, AML_NAME_SEG_SIZE) != 0) ||
        (Pkg[SDT_PATTERN_LEN] != AML_BUFFER_OP))
    {
      continue;
    }

    //
    // PkgLength: bits 7:6 of the lead byte count the bytes that follow it.
    // It covers itself, the BufferSize term and the byte list.
    //
    Pkg        += SDT_PATTERN_LEN + 1;
    LengthBytes = Pkg[0] >> 6;
    if (Pkg + 1 + LengthBytes > End) {
      return EFI_UNSUPPORTED;
    }

    if (LengthBytes == 0) {
      PkgLength = Pkg[0] & 0x3F;
    } else {
      PkgLength = Pkg[0] & 0x0F;
      for (Index = 0; Index < LengthBytes; Index++) {
        PkgLength |= (UINT32)Pkg[1 + Index] << (4 + 8 * Index);
      }
    }

    Bytes = Pkg + 1 + LengthBytes;
    switch (Bytes[0]) {
      case AML_BYTE_PREFIX:
        BufferSize = Bytes[1];
        Bytes     += 1 + sizeof (UINT8);
        break;
      case AML_WORD_PREFIX:
        BufferSize = ReadUnaligned16 ((UINT16 *)(Bytes + 1));
        Bytes     += 1 + sizeof (UINT16);
        break;
      case AML_DWORD_PREFIX:
        BufferSize = ReadUnaligned32 ((UINT32 *)(Bytes + 1));
        Bytes     += 1 + sizeof (UINT32);
        break;
      default:
        return EFI_UNSUPPORTED;
    }

    if ((Pkg + PkgLength > End) ||
        (Bytes + BufferSize != Pkg + PkgLength) ||
        (DataSize > BufferSize))
    {
      return EFI_BAD_BUFFER_SIZE;
    }

    if (DataSize != 0) {
      CopyMem (Bytes, Data, DataSize);
    }

    ZeroMem (Bytes + DataSize, BufferSize - DataSize);
    return EFI_SUCCESS;
  }

  return EFI_NOT_FOUND;
}

//
// Hand the monitor's EDID to the OS: \_SB.GPU0.EDBF (Gpu.asl), read by the
// display driver through GPU0.EDID. LcdGraphicsOutputDxe publishes only an
// EDID that checks out, so what is copied here is the monitor's own.
//
// At ReadyToBoot: the DSDT and the GOP are both installed at EndOfDxe, in
// an order nothing fixes. A board whose DSDT has no GPU0 (ROCK 4D) has no
// EDBF, and nothing is changed.
//
STATIC
VOID
AcpiPublishEdid (
  VOID
  )
{
  EFI_STATUS                Status;
  EFI_EDID_ACTIVE_PROTOCOL  *EdidActive;
  CONST UINT8               *Edid;
  UINT32                    Size;

  if (mDsdtTable == NULL) {
    return;
  }

  Edid   = NULL;
  Size   = 0;
  Status = gBS->LocateProtocol (&gEfiEdidActiveProtocolGuid, NULL, (VOID **)&EdidActive);
  if (!EFI_ERROR (Status) && (EdidActive->Edid != NULL)) {
    Edid = EdidActive->Edid;
    Size = EdidActive->SizeOfEdid;
  }

  Status = AcpiUpdateSdtNameBuffer (mDsdtTable, "EDBF", Edid, MIN (Size, 512));
  if (Status == EFI_NOT_FOUND) {
    return;
  }

  DEBUG ((
    EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
    "AcpiPlatform: EDID %u of %u bytes to GPU0.EDBF. Status=%r\n",
    MIN (Size, 512),
    Size,
    Status
    ));

  if (!EFI_ERROR (Status)) {
    AcpiUpdateChecksum ((UINT8 *)mDsdtTable, mDsdtTable->Length);
  }
}

//
// Tell the OS that the screen it is handed is a MIPI DSI panel whose
// backlight it may drive: \_SB.GPU0.BLPR = 1 (Gpu.asl), which adds the
// backlight PWM channel's registers to GPU0's _CRS.  The display driver
// (wddm-mali-g52) then reports the screen as an internal panel and offers
// Windows its brightness control; with BLPR 0 it reports HDMI, as before.
//
// Only when the panel is the GOP's primary output and its Prepare lit the
// backlight: a DSI screen lit as a duplicate of HDMI is not the screen the OS
// gets, and a backlight that is off has no level to start from.
//
// At ReadyToBoot, for the same reason as the EDID.  A DSDT without BLPR (the
// CM5-IO's, the ROCK 4D's) is left alone.
//
STATIC
VOID
AcpiPublishBacklight (
  VOID
  )
{
  EFI_STATUS                   Status;
  ROCKCHIP_DSI_PANEL_PROTOCOL  *Panel;

  if (mDsdtTable == NULL) {
    return;
  }

  Status = gBS->LocateProtocol (&gRockchipDsiPanelProtocolGuid, NULL, (VOID **)&Panel);
  if (EFI_ERROR (Status)) {
    return;
  }

  if (!Panel->GopPrimary || (Panel->BacklightPercent == 0)) {
    DEBUG ((
      DEBUG_INFO,
      "AcpiPlatform: DSI panel %a, backlight %u%%: not described to the OS\n",
      Panel->GopPrimary ? "is the primary output" : "is not the primary output",
      Panel->BacklightPercent
      ));
    return;
  }

  Status = AcpiUpdateSdtNameInteger (mDsdtTable, "BLPR", 1);
  if (Status == EFI_NOT_FOUND) {
    return;
  }

  DEBUG ((
    EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
    "AcpiPlatform: GPU0.BLPR = 1, DSI panel backlight at %u%% handed to the OS. Status=%r\n",
    Panel->BacklightPercent,
    Status
    ));

  if (!EFI_ERROR (Status)) {
    AcpiUpdateChecksum ((UINT8 *)mDsdtTable, mDsdtTable->Length);
  }
}

//
// The GPU clock limit for the OS: \_SB.GPU0.GCLM (MHz) and GSUV (microvolts),
// which the _DSD of GPU0 returns as "gpu-clock-limit-mhz" and
// "gpu-supply-microvolt" (Gpu.asl).  Both come from the GpuRail variable
// RK3576Dxe published after it set the rail and read it back (GpuRail.c);
// the eight bytes read here are the head of GPU_RAIL_REPORT and its
// ClockLimitMhz.  Without the variable, with a rail that was not read or a
// limit outside 600 to 800 MHz, the DSDT keeps 0xFFFFFFFF: not said.
//
#pragma pack(1)
typedef struct {
  UINT32    Signature;
  UINT16    Version;
  UINT16    Size;
  UINT32    RailUv;
  UINT8     Other[6];
  UINT8     Flags;
  UINT8     Reserved0;
  UINT8     OppInfo[6];
  UINT16    ClockLimitMhz;
  UINT32    ClkSel165;
} ACPI_GPU_RAIL_REPORT;
#pragma pack()

STATIC_ASSERT (sizeof (ACPI_GPU_RAIL_REPORT) == 32, "GPU_RAIL_REPORT (RK3576Dxe GpuRail.h)");
STATIC_ASSERT (OFFSET_OF (ACPI_GPU_RAIL_REPORT, ClockLimitMhz) == 26, "GPU_RAIL_REPORT.ClockLimitMhz");

STATIC EFI_GUID  mGpuRailVariableGuid = {
  0x7701c75f, 0xf454, 0x4aab, { 0x94, 0x45, 0x11, 0x7f, 0x09, 0xfb, 0x87, 0xcf }
};

STATIC
VOID
AcpiPublishGpuClockLimit (
  VOID
  )
{
  EFI_STATUS            Status;
  ACPI_GPU_RAIL_REPORT  Report;
  UINTN                 Size;

  if (mDsdtTable == NULL) {
    return;
  }

  Size   = sizeof (Report);
  Status = gRT->GetVariable (L"GpuRail", &mGpuRailVariableGuid, NULL, &Size, &Report);
  if (EFI_ERROR (Status) || (Size != sizeof (Report)) ||
      (Report.Signature != SIGNATURE_32 ('G', 'P', 'U', 'R')) || (Report.Version != 1) ||
      ((Report.Flags & BIT0) == 0) ||
      (Report.ClockLimitMhz < 600) || (Report.ClockLimitMhz > 800) ||
      (Report.RailUv < 550000) || (Report.RailUv > 775000))
  {
    return;
  }

  Status = AcpiUpdateSdtNameInteger (mDsdtTable, "GCLM", Report.ClockLimitMhz);
  if (!EFI_ERROR (Status)) {
    Status = AcpiUpdateSdtNameInteger (mDsdtTable, "GSUV", Report.RailUv);
  }

  DEBUG ((
    EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
    "AcpiPlatform: GPU0 clock limit %u MHz at %u uV. Status=%r\n",
    Report.ClockLimitMhz,
    Report.RailUv,
    Status
    ));
  if (!EFI_ERROR (Status)) {
    AcpiUpdateChecksum ((UINT8 *)mDsdtTable, mDsdtTable->Length);
  }
}

//
// Whether UEFI produced a PCI root bridge for this segment.
//
// Rk3576PciHostBridgeLib only returns a root bridge whose link trained.  When
// it does not train, PciHostBridgeInit.c asserts the controller's APB and
// power-up resets and leaves them asserted, so the DBI that \_SB.PCIn's
// RES0, its _CRS windows and the MCFG all point at belongs to a block held in
// reset.  This asks the PCI stack rather than reading the controller, so it
// never touches a register of a block that may be in reset.
//
// Runs at EndOfDxe.  PciHostBridgeDxe installs its root bridge protocols from
// its entry point, which the DXE dispatcher has run before BDS signals
// EndOfDxe; its depex (gRockchipPlatformConfigAppliedProtocolGuid) is the same
// as this driver's.
//
STATIC
BOOLEAN
PcieSegmentHasRootBridge (
  IN UINT32  Segment
  )
{
  EFI_STATUS                       Status;
  EFI_HANDLE                       *Handles;
  UINTN                            HandleCount;
  UINTN                            Index;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *RootBridgeIo;
  BOOLEAN                          Found;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiPciRootBridgeIoProtocolGuid,
                  NULL,
                  &HandleCount,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Found = FALSE;
  for (Index = 0; Index < HandleCount; Index++) {
    Status = gBS->HandleProtocol (
                    Handles[Index],
                    &gEfiPciRootBridgeIoProtocolGuid,
                    (VOID **)&RootBridgeIo
                    );
    if (!EFI_ERROR (Status) && (RootBridgeIo->SegmentNumber == Segment)) {
      Found = TRUE;
      break;
    }
  }

  FreePool (Handles);
  return Found;
}

STATIC
VOID
EFIAPI
AcpiDsdtFixupStatus (
  IN EFI_ACPI_SDT_PROTOCOL  *AcpiSdtProtocol,
  IN EFI_ACPI_HANDLE        TableHandle
  )
{
  EFI_STATUS  Status;
  UINTN       Index;

  //
  // RK3576 has 2 PCIe segments; each is active only when its ComboPHY is in
  // PCIe mode.  Disable the ACPI Device for any segment whose PHY is not PCIe.
  //
  struct {
    CHAR8      *ObjectPath;
    BOOLEAN    Enabled;
  } DevStatus[] = {
    { "\\_SB.PCI0._STA", PcdGet32 (PcdComboPhy0Mode) == COMBO_PHY_MODE_PCIE },
    { "\\_SB.PCI1._STA", PcdGet32 (PcdComboPhy1Mode) == COMBO_PHY_MODE_PCIE },
  };

  //
  // On boards that ask for it, a segment whose link did not train in UEFI is
  // hidden as well (see PcieSegmentHasRootBridge).  DevStatus[n] is segment n.
  //
  if (FixedPcdGetBool (PcdAcpiPcieRequireRootBridge)) {
    for (Index = 0; Index < ARRAY_SIZE (DevStatus); Index++) {
      if (DevStatus[Index].Enabled && !PcieSegmentHasRootBridge ((UINT32)Index)) {
        DEBUG ((
          DEBUG_WARN,
          "AcpiPlatform: no PCI root bridge for segment %u, hiding %a\n",
          (UINT32)Index,
          DevStatus[Index].ObjectPath
          ));
        DevStatus[Index].Enabled = FALSE;
      }
    }
  }

  for (Index = 0; Index < ARRAY_SIZE (DevStatus); Index++) {
    if (DevStatus[Index].Enabled == FALSE) {
      Status = AcpiAmlObjectUpdateInteger (
                 AcpiSdtProtocol,
                 TableHandle,
                 DevStatus[Index].ObjectPath,
                 0x0
                 );
      if (EFI_ERROR (Status)) {
        DEBUG ((
          DEBUG_ERROR,
          "AcpiPlatform: Failed to patch %a. Status=%r\n",
          DevStatus[Index].ObjectPath,
          Status
          ));
      }
    }
  }
}

//
// The board's fan SSDT (OEM table ID "RKFAN") is installed only when "Fan
// Mode" in setup (PcdAcpiFanControl) is Performance, Balanced or Quiet, not
// Always on or Off.  Without it the DSDT's
// thermal zones still report the temperature, but have no trip points and no
// cooling device, so the OS changes nothing.  With it, \_SB.FTON is the
// mode's on-point in tenths of a kelvin; Fan.asl derives every trip point
// and its hysteresis from it.
//
#define FAN_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'F', 'A', 'N', ' ', ' ', ' ')

STATIC
UINTN
FanModeOnPoint (
  IN UINT8  Mode
  )
{
  switch (Mode) {
    case ACPI_FAN_MODE_PERFORMANCE:
      return 2732 + 500;  // 50.0 C
    case ACPI_FAN_MODE_QUIET:
      return 2732 + 700;  // 70.0 C
    default:
      return 2732 + 600;  // 60.0 C, Balanced
  }
}

//
// Exactly one CPU idle SSDT is installed, chosen by "CPU Idle States" in
// setup (PcdAcpiCpuIdleStates):
//
//   enabled   AcpiTables/CpuIdle.asl,    OEM table ID "RKLPI": WFI and core
//             power-down.
//   disabled  AcpiTables/CpuIdleWfi.asl, OEM table ID "RKWFI": WFI only.
//
// Both define _LPI on the same eight processors and the same \_SB._OSC, so
// installing both would be a duplicate-object error.  The WFI-only table is
// not a no-op even though the cores idle with WFI without it: Windows keeps
// idle time out of "% Processor Utility" (Task Manager's CPU graph) only
// when the processor driver registered an idle state, and fxppm.sys
// registers one only from _LPI.  With none, that counter reads 100 % at any
// load.  CpuIdleWfi.asl has the details.
//
#define CPU_IDLE_SSDT_OEM_TABLE_ID      SIGNATURE_64 ('R', 'K', 'L', 'P', 'I', ' ', ' ', ' ')
#define CPU_IDLE_WFI_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'W', 'F', 'I', ' ', ' ', ' ')

//
// The NPU SSDT (Npu.asl, OEM table ID "RKNPU") is installed only when the NPU
// is enabled in setup (PcdAcpiNpu) on a board that can set its rail
// (PcdRk806I2cBase); RK3576Dxe powers the NPU under the same condition.  Its
// _STA also reads the power domains and gates, so a table installed with the
// NPU off would still report no device.
//
#define NPU_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'N', 'P', 'U', ' ', ' ', ' ')
// The video decoder SSDT (Vdec.asl, OEM table ID "RKVDEC") is installed only
// when the decoder is enabled in setup (PcdAcpiVdec); RK3576Dxe powers the
// decoder under the same condition.  Its _STA also reads the power domain, so
// a table installed with the domain off would still report no device.
//
#define VDEC_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'V', 'D', 'E', 'C', ' ', ' ')

//
// The board's Wi-Fi SSDT (OEM table ID "RKWIFI", the SDIO controller the
// Wi-Fi module is on) is installed only when "SDIO Wi-Fi" is on in setup
// (PcdAcpiSdioWifi) on a board that has one (PcdAcpiSdioWifiSupported).
// RK3576Dxe powers and probes the module under the same condition.
//
#define WIFI_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'W', 'I', 'F', 'I', ' ', ' ')

//
// The board's 40-pin header SSDTs: the UARTs (OEM table ID "RKUART40",
// RKCP3006 devices for woa-rk3576 rk3xuart) and the RhProxy device (OEM
// table ID "RKRHPX", \_SB.RHPX) that hands its GPIO, I2C and SPI to
// Windows applications.  Each is installed only with its setup option on,
// on a board that describes its header (PcdPin40Supported); RK3576Dxe sets
// the pins and clocks under the same conditions (Pin40.c).
//
#define PIN40_UART_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'U', 'A', 'R', 'T', '4', '0')
#define PIN40_RHPX_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'R', 'H', 'P', 'X', ' ', ' ')

//
// The RK806 power key SSDT (AcpiTables/PwrKey.asl, OEM table ID "RKPWRKEY",
// \_SB.I2C1.PWRK, RKCP806B for woa-rk3576 rk806pwrkey) is installed only
// with "Power button" on in setup (PcdAcpiPwrKey) on a board with a
// button on the RK806's PWRON pin (PcdAcpiPwrKeySupported) whose RK806 the
// firmware reaches (PcdRk806I2cBase).  Rk806I2cPowerOffDxe sets
// up the PMIC interrupt pin and the PMIC's interrupt masks under the same
// condition.
//
#define PWRKEY_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'P', 'W', 'R', 'K', 'E', 'Y')

//
// The board's LED SSDT (OEM table ID "RKLED", \_SB.LEDS, RKCP1ED0 for
// woa-rk3576 rkled) is installed only with "Status LEDs for the OS" on in
// setup (PcdAcpiLeds) on a board that has one (PcdAcpiLedsSupported).
//
#define LEDS_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'L', 'E', 'D', ' ', ' ', ' ')

//
// The board's SARADC SSDT (OEM table ID "RKSARADC", \_SB.ADC0, RKCP0ADC
// for woa-rk3576 rk3xsaradc, the body is AcpiTables/Saradc.asl) is
// installed only with "ADC keys" on in setup (PcdAcpiSaradc) on
// a board that has one (PcdAcpiSaradcSupported).
//
#define SARADC_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'S', 'A', 'R', 'A', 'D', 'C')

//
// The video encoder (Venc.asl, \_SB.VENC) and the USB-C port chip (the
// board's UsbC.asl, \_SB.I2C2.PDC0), each with its option on, on a board that
// has the table.
//
#define VENC_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'V', 'E', 'N', 'C', ' ', ' ')
#define USBC_SSDT_OEM_TABLE_ID  SIGNATURE_64 ('R', 'K', 'U', 'S', 'B', 'C', ' ', ' ')

//
// UNTESTED EXPERIMENT for the 0x5C bugcheck with CpuIdle.asl ("RKLPI"; see
// its "Windows: bugcheck 0x5C").  Hypothesis: the HAL refuses an idle state
// that loses core context because the GTDT names no timer that keeps
// running through it.  With "CPU Idle States" on, and only then, the
// per-core timers' Always-On capability flag is set in the GTDT, so the
// HAL's check (if that is the check) passes.
//
// The flag is not true on RK3576: a powered-down core's comparator stops
// (mainline's local-timer-stop).  So this only tests the hypothesis.  If
// Windows then boots, expect timers on idle cores to fire late (a slow
// clock, stalls until some other interrupt), and do not ship it as a fix.
//
STATIC
VOID
CpuIdleGtdtAlwaysOn (
  IN EFI_ACPI_DESCRIPTION_HEADER  *AcpiHeader
  )
{
  EFI_ACPI_5_1_GENERIC_TIMER_DESCRIPTION_TABLE  *Gtdt;

  if (AcpiHeader->Length < sizeof (EFI_ACPI_5_1_GENERIC_TIMER_DESCRIPTION_TABLE)) {
    return;
  }

  Gtdt                          = (EFI_ACPI_5_1_GENERIC_TIMER_DESCRIPTION_TABLE *)AcpiHeader;
  Gtdt->NonSecurePL1TimerFlags |= EFI_ACPI_5_1_GTDT_TIMER_FLAG_ALWAYS_ON_CAPABILITY;
  Gtdt->VirtualTimerFlags      |= EFI_ACPI_5_1_GTDT_TIMER_FLAG_ALWAYS_ON_CAPABILITY;
  Gtdt->NonSecurePL2TimerFlags |= EFI_ACPI_5_1_GTDT_TIMER_FLAG_ALWAYS_ON_CAPABILITY;
  Gtdt->SecurePL1TimerFlags    |= EFI_ACPI_5_1_GTDT_TIMER_FLAG_ALWAYS_ON_CAPABILITY;

  DEBUG ((
    DEBUG_ERROR,
    "AcpiPlatform: CPU idle states on: GTDT timers marked Always-On (untested 0x5C experiment)\n"
    ));
}

STATIC
BOOLEAN
EFIAPI
AcpiTableCheck (
  IN EFI_ACPI_DESCRIPTION_HEADER  *AcpiHeader
  )
{
  EFI_STATUS  Status;
  BOOLEAN     Uart;
  UINT8       FanMode;

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == CPU_IDLE_SSDT_OEM_TABLE_ID))
  {
    if (PcdGet8 (PcdAcpiCpuIdleStates) == 0) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: CPU idle states off in setup, power-down _LPI SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_INFO, "AcpiPlatform: CPU idle states on, installing the _LPI SSDT\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == CPU_IDLE_WFI_SSDT_OEM_TABLE_ID))
  {
    if (PcdGet8 (PcdAcpiCpuIdleStates) != 0) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: CPU idle states on, WFI-only _LPI SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_INFO, "AcpiPlatform: CPU idle states off, installing the WFI-only _LPI SSDT\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == FAN_SSDT_OEM_TABLE_ID))
  {
    FanMode = PcdGet8 (PcdAcpiFanControl);
    if ((FanMode == ACPI_FAN_MODE_ALWAYS_ON) || (FanMode > ACPI_FAN_MODE_MAX)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: fan mode Always on, fan SSDT not installed\n"));
      return FALSE;
    }

    if (FanMode == ACPI_FAN_MODE_OFF) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: fan mode Off, fan SSDT not installed\n"));
      return FALSE;
    }

    Status = AcpiUpdateSdtNameInteger (AcpiHeader, "FTON", FanModeOnPoint (FanMode));
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "AcpiPlatform: fan SSDT has no FTON to patch (%r), not installed\n", Status));
      return FALSE;
    }

    DEBUG ((
      DEBUG_ERROR,
      "AcpiPlatform: fan mode %u, installing the fan SSDT (on at %u.0 C)\n",
      FanMode,
      (UINT32)(FanModeOnPoint (FanMode) - 2732) / 10
      ));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == NPU_SSDT_OEM_TABLE_ID))
  {
    if ((PcdGet8 (PcdAcpiNpu) == 0) || (FixedPcdGet32 (PcdRk806I2cBase) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: NPU off in setup or unsupported here, its SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_INFO, "AcpiPlatform: NPU on, installing its SSDT\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == VDEC_SSDT_OEM_TABLE_ID))
  {
    if (PcdGet8 (PcdAcpiVdec) == 0) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: video decoder off in setup, its SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_INFO, "AcpiPlatform: video decoder on, installing its SSDT\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == WIFI_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdAcpiSdioWifiSupported) || (PcdGet8 (PcdAcpiSdioWifi) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: SDIO Wi-Fi off in setup, Wi-Fi SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_ERROR, "AcpiPlatform: SDIO Wi-Fi on, installing the Wi-Fi SSDT (\\_SB.SDIO, RKCPFE2D)\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == PIN40_UART_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdPin40Supported) || (PcdGet8 (PcdPin40Uart) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: 40-pin UART off in setup, its SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_ERROR, "AcpiPlatform: 40-pin UART on, installing its SSDT (RKCP3006)\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == PIN40_RHPX_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdPin40Supported) || (PcdGet8 (PcdPin40RhProxy) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: 40-pin GPIO/I2C/SPI off in setup, RhProxy SSDT not installed\n"));
      return FALSE;
    }

    //
    // \_SB.RHPX.UAON: 1 when the UART SSDT goes in too, so _CRS leaves the
    // UART pins out.  The table itself must not look for the UART devices
    // (RhProxy.asl): it is installed before the UART SSDT.
    //
    Uart   = (PcdGet8 (PcdPin40Uart) != 0);
    Status = AcpiUpdateSdtNameInteger (AcpiHeader, "UAON", Uart ? 1 : 0);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "AcpiPlatform: RhProxy SSDT has no UAON to patch (%r), not installed\n", Status));
      return FALSE;
    }

    DEBUG ((
      DEBUG_ERROR,
      "AcpiPlatform: 40-pin GPIO/I2C/SPI on, installing the RhProxy SSDT (\\_SB.RHPX, UART pins %a)\n",
      Uart ? "left out" : "listed as GPIOs"
      ));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == PWRKEY_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdAcpiPwrKeySupported) || (FixedPcdGet32 (PcdRk806I2cBase) == 0) ||
        (PcdGet8 (PcdAcpiPwrKey) == 0))
    {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: RK806 power button off in setup, PwrKey SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_ERROR, "AcpiPlatform: RK806 power button on, installing the PwrKey SSDT (\\_SB.I2C1.PWRK)\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == LEDS_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdAcpiLedsSupported) || (PcdGet8 (PcdAcpiLeds) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: OS LEDs off in setup, LED SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_ERROR, "AcpiPlatform: OS LEDs on, installing the LED SSDT (\\_SB.LEDS)\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == SARADC_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdAcpiSaradcSupported) || (PcdGet8 (PcdAcpiSaradc) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: ADC keys off in setup, SARADC SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_ERROR, "AcpiPlatform: ADC keys on, installing the SARADC SSDT (\\_SB.ADC0)\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == VENC_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdAcpiVencSupported) || (PcdGet8 (PcdAcpiVenc) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: video encoder off in setup, its SSDT not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_INFO, "AcpiPlatform: video encoder on, installing its SSDT (RKCP0510)\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_6_3_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) &&
      (AcpiHeader->OemTableId == USBC_SSDT_OEM_TABLE_ID))
  {
    if (!FixedPcdGetBool (PcdAcpiUsbcPortSupported) || (PcdGet8 (PcdAcpiUsbcPort) == 0)) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: USB-C port driver off in setup, its SSDT not installed\n"));
      return FALSE;
    }

    //
    // The RTC is on that I2C bus (Hym8563RealTimeClockLib).
    //
    PcdSetBoolS (PcdRtcBusUsedByOs, TRUE);
    DEBUG ((DEBUG_INFO, "AcpiPlatform: USB-C port driver on, installing its SSDT (RKCP7302)\n"));
  }

  if ((AcpiHeader->Signature == EFI_ACPI_5_1_GENERIC_TIMER_DESCRIPTION_TABLE_SIGNATURE) &&
      (PcdGet8 (PcdAcpiCpuIdleStates) != 0))
  {
    CpuIdleGtdtAlwaysOn (AcpiHeader);
  }

  if (AcpiHeader->Signature == EFI_ACPI_6_3_FIRMWARE_ACPI_CONTROL_STRUCTURE_SIGNATURE) {
    if (PcdGet8 (PcdAcpiHibernate) == 0) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: hibernation off in setup, FACS not installed\n"));
      return FALSE;
    }

    DEBUG ((DEBUG_INFO, "AcpiPlatform: hibernation on, installing the FACS\n"));
    return TRUE;
  }

  if (AcpiHeader->Signature == EFI_ACPI_3_0_WATCHDOG_ACTION_TABLE_SIGNATURE) {
    if (PcdGet8 (PcdHwWatchdog) == 0) {
      DEBUG ((DEBUG_INFO, "AcpiPlatform: hardware watchdog off in setup, WDAT not installed\n"));
      return FALSE;
    }

    return WatchdogPrepareWdat (AcpiHeader);
  }

  return TRUE;
}

//
// Thermal.asl's zones read the TSADC only when \_SB.TSEN is 1, so an OS never
// reads a block the firmware left in reset or unclocked; they return 300.0 K
// otherwise.  \_SB.TSBn is the channel's code-table origin in millikelvin,
// RK3576_TSADC_BIAS_MK minus the channel's OTP trim (Rk3576TsadcLib.c).
//
// Absent from a DSDT that does not include Thermal.asl: FindPath then fails
// and nothing is patched.
//
STATIC
VOID
AcpiDsdtFixupThermal (
  IN EFI_ACPI_SDT_PROTOCOL  *AcpiSdtProtocol,
  IN EFI_ACPI_HANDLE        TableHandle
  )
{
  EFI_STATUS  Status;
  UINTN       Index;
  INT32       TrimMc;
  CHAR8       *BiasPath[] = { "\\_SB.TSB0", "\\_SB.TSB1", "\\_SB.TSB2" };

  if (!FixedPcdGetBool (PcdTsadcEnable)) {
    return;
  }

  if (!Rk3576TsadcIsRunning ()) {
    DEBUG ((DEBUG_WARN, "AcpiPlatform: TSADC not running, thermal zones will report a fixed 300.0 K\n"));
    return;
  }

  for (Index = 0; Index < ARRAY_SIZE (BiasPath); Index++) {
    TrimMc = Rk3576TsadcGetTrimMilliCelsius ((UINT32)Index);
    Status = AcpiAmlObjectUpdateInteger (
               AcpiSdtProtocol,
               TableHandle,
               BiasPath[Index],
               (UINTN)(RK3576_TSADC_BIAS_MK - TrimMc)
               );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "AcpiPlatform: Failed to patch %a. Status=%r\n", BiasPath[Index], Status));
      return;
    }
  }

  Status = AcpiAmlObjectUpdateInteger (AcpiSdtProtocol, TableHandle, "\\_SB.TSEN", 1);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AcpiPlatform: Failed to patch \\_SB.TSEN. Status=%r\n", Status));
  }
}

STATIC
VOID
EFIAPI
NotifyEndOfDxeEvent (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS       Status;
  UINTN            TableKey;
  UINTN            TableIndex;
  EFI_ACPI_HANDLE  TableHandle;

  Status = gBS->LocateProtocol (
                  &gEfiAcpiSdtProtocolGuid,
                  NULL,
                  (VOID **)&mAcpiSdtProtocol
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AcpiPlatform: Couldn't locate gEfiAcpiSdtProtocolGuid! Status=%r\n", Status));
    return;
  }

  Status = LocateAndInstallAcpiFromFvConditional (&mAcpiTableFile, AcpiTableCheck);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_WARN,
      "AcpiPlatform: Failed to install firmware ACPI as config table. Status=%r\n",
      Status
      ));
  }

  TableIndex = 0;
  Status     = AcpiLocateTableBySignature (
                 mAcpiSdtProtocol,
                 EFI_ACPI_6_3_DIFFERENTIATED_SYSTEM_DESCRIPTION_TABLE_SIGNATURE,
                 &TableIndex,
                 &mDsdtTable,
                 &TableKey
                 );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AcpiPlatform: Couldn't locate ACPI DSDT table!\n", __func__));
    return;
  }

  Status = mAcpiSdtProtocol->OpenSdt (TableKey, &TableHandle);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AcpiPlatform: Couldn't open ACPI DSDT table!\n", __func__));
    mAcpiSdtProtocol->Close (TableHandle);
    return;
  }

  AcpiDsdtFixupStatus (mAcpiSdtProtocol, TableHandle);
  AcpiDsdtFixupThermal (mAcpiSdtProtocol, TableHandle);

  mAcpiSdtProtocol->Close (TableHandle);
}

STATIC
EFI_STATUS
EFIAPI
AcpiFixupPcieEcam (
  IN EXIT_BOOT_SERVICES_OS_TYPE  OsType
  )
{
  EFI_STATUS                   Status;
  UINTN                        Index;
  RK3576_MCFG_TABLE            *McfgTable;
  EFI_ACPI_DESCRIPTION_HEADER  *FadtTable;
  UINTN                        TableKey;
  UINT32                       PcieEcamMode;
  UINT8                        PcieBusMin;
  UINT8                        PcieBusMax;
  BOOLEAN                      PcieBusOffset;
  BOOLEAN                      McfgDeviceFiltering;
  BOOLEAN                      McfgSplitConfigSpaces;
  UINT8                        PcieBusSpan;

  Index  = 0;
  Status = AcpiLocateTableBySignature (
             mAcpiSdtProtocol,
             EFI_ACPI_6_4_PCI_EXPRESS_MEMORY_MAPPED_CONFIGURATION_SPACE_BASE_ADDRESS_DESCRIPTION_TABLE_SIGNATURE,
             &Index,
             (EFI_ACPI_DESCRIPTION_HEADER **)&McfgTable,
             &TableKey
             );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "AcpiPlatform: Couldn't locate ACPI MCFG table! Status=%r\n",
      Status
      ));
    return Status;
  }

  PcieEcamMode = PcdGet32 (PcdAcpiPcieEcamCompatMode);

  if (PcieEcamMode == ACPI_PCIE_ECAM_COMPAT_MODE_AUTO) {
    switch (OsType) {
      case ExitBootServicesOsWindows:
        PcieEcamMode = ACPI_PCIE_ECAM_COMPAT_MODE_NXPMX6;
        break;
      case ExitBootServicesOsLinux:
        PcieEcamMode = ACPI_PCIE_ECAM_COMPAT_MODE_GRAVITON;
        break;
      default:
        PcieEcamMode = ACPI_PCIE_ECAM_COMPAT_MODE_SINGLE_DEV;
        break;
    }
  }

  switch (PcieEcamMode) {
    case ACPI_PCIE_ECAM_COMPAT_MODE_NXPMX6:
      //
      // This workaround ought to filter duplicate devices on the primary
      // and secondary buses, but it appears that recent Windows versions
      // only do so for bus numbers 0 and 1.
      // Not all segments start at bus 0 anymore, since they need to be made
      // distinct to the SMMU & ITS (see Rk3576Pcie.h). However, these features
      // can't be enabled in Windows anyway, so we'll disable the bus offset and
      // let it reassign bus numbers from 0.
      // It's possible to enable PcieBusOffset by disabling McfgDeviceFiltering,
      // but this will hide the root port and may cause the system to lock-up
      // with certain endpoints that have broken CFG0 filtering.
      //
      PcieBusOffset         = FALSE;
      McfgDeviceFiltering   = !PcieBusOffset;
      McfgSplitConfigSpaces = TRUE;

      Index  = 0;
      Status = AcpiLocateTableBySignature (
                 mAcpiSdtProtocol,
                 EFI_ACPI_6_3_FIXED_ACPI_DESCRIPTION_TABLE_SIGNATURE,
                 &Index,
                 &FadtTable,
                 &TableKey
                 );
      if (EFI_ERROR (Status)) {
        DEBUG ((
          DEBUG_ERROR,
          "AcpiPlatform: Couldn't locate ACPI FADT table! Status=%r\n",
          Status
          ));
        return Status;
      }

      CopyMem (FadtTable->OemId, "NXPMX6", sizeof (FadtTable->OemId));
      AcpiUpdateChecksum ((UINT8 *)FadtTable, FadtTable->Length);
      break;

    case ACPI_PCIE_ECAM_COMPAT_MODE_GRAVITON:
      PcieBusOffset         = TRUE;
      McfgDeviceFiltering   = TRUE;
      McfgSplitConfigSpaces = FALSE;

      CopyMem (McfgTable->Header.Header.OemId, "AMAZON", sizeof (McfgTable->Header.Header.OemId));
      McfgTable->Header.Header.OemTableId = SIGNATURE_64 ('G', 'R', 'A', 'V', 'I', 'T', 'O', 'N');
      break;

    default: // ACPI_PCIE_ECAM_COMPAT_MODE_SINGLE_DEV
      PcieBusOffset         = TRUE;
      McfgDeviceFiltering   = FALSE;
      McfgSplitConfigSpaces = FALSE;
      break;
  }

  PcieBusMin = 0;
  PcieBusMax = PCIE_BUS_COUNT - 1;

  if (!McfgDeviceFiltering) {
    //
    // Skip the primary bus as it only spans a single function (root port)
    // and the remaining DBI region has to be filtered out.
    //
    PcieBusMin = 1;

    if (!McfgSplitConfigSpaces) {
      //
      // It's not possible to have more than a single bus due to the
      // the device offset workaround below.
      //
      PcieBusMax = PcieBusMin;
    }
  }

  for (Index = 0; Index < NUM_PCIE_CONTROLLER; Index++) {
    McfgTable->ConfigSpaces[0][Index].PciSegmentGroupNumber = Index;
    //
    // The ECAM address of a bus is BaseAddress + ((Bus - StartBusNumber) << 20),
    // so the segment's bus-number allocation is already expressed by
    // StartBusNumber and must not be folded into the base as well.  This used
    // to add PCIE_BUS_BASE_OFFSET here and subtract it again only when
    // PcieBusOffset was set, which left the base 32 MB high for segment 1
    // whenever it was not.
    //
    // Measured on CM5-IO 2026-09-18 on the Windows (NXPMX6) path:
    //
    //   AcpiPlatform:   seg1 [0] base=0x23000000 bus 1..15
    //
    // 0x23000000 is not PCIe config space on this SoC; it is the first DWC3
    // USB controller, which XHC0 claims in the DSDT.  MCFG reserving it as
    // ECAM is why `ACPI\PNP0D10\0` came up CM_PROB_FAILED_START with no
    // resources granted at all, while XHC1 next to it started fine.
    //
    McfgTable->ConfigSpaces[0][Index].BaseAddress           = PCIE_CFG_BASE (Index);
    McfgTable->ConfigSpaces[0][Index].StartBusNumber        = PcieBusMin;
    McfgTable->ConfigSpaces[0][Index].EndBusNumber          = PcieBusMax;

    if (PcieBusOffset) {
      McfgTable->ConfigSpaces[0][Index].StartBusNumber += PCIE_BUS_BASE (Index);
      McfgTable->ConfigSpaces[0][Index].EndBusNumber   += PCIE_BUS_BASE (Index);
    }

    if (McfgSplitConfigSpaces) {
      McfgTable->ConfigSpaces[1][Index].PciSegmentGroupNumber = McfgTable->ConfigSpaces[0][Index].PciSegmentGroupNumber;
      McfgTable->ConfigSpaces[1][Index].StartBusNumber        = McfgTable->ConfigSpaces[0][Index].StartBusNumber;

      if (McfgDeviceFiltering) {
        //
        // The OS is expected to filter devices on the primary and secondary
        // buses, so we can expose the root port in this entry (primary bus)
        // and remaining buses in the first entry.
        //
        McfgTable->ConfigSpaces[1][Index].BaseAddress  = PCIE_DBI_BASE (Index);
        McfgTable->ConfigSpaces[1][Index].EndBusNumber = McfgTable->ConfigSpaces[1][Index].StartBusNumber;

        McfgTable->ConfigSpaces[0][Index].StartBusNumber += 1;
      } else {
        //
        // The OS will not filter devices on any bus, so we can't expose
        // the root port. Use this entry for buses following secondary and
        // limit the first entry to the secondary bus only, so the device
        // offset workaround below can work.
        //
        McfgTable->ConfigSpaces[1][Index].BaseAddress     = McfgTable->ConfigSpaces[0][Index].BaseAddress;
        McfgTable->ConfigSpaces[1][Index].StartBusNumber += 1;
        McfgTable->ConfigSpaces[1][Index].EndBusNumber    = McfgTable->ConfigSpaces[0][Index].EndBusNumber;

        McfgTable->ConfigSpaces[0][Index].EndBusNumber = McfgTable->ConfigSpaces[0][Index].StartBusNumber;
      }
    }

    //
    // Clamp the entry to the config aperture that actually exists.  Each
    // controller's is PCIE_CFG_SIZE, and mainline's rk3576.dtsi agrees:
    //
    //   pcie0: reg = <...>, <...>, <0x0 0x20000000 0x0 0x00100000>;
    //   pcie1: reg = <...>, <...>, <0x0 0x21000000 0x0 0x00100000>;
    //
    // 1 MB is one bus.  Everything past the first bus is not config space at
    // all. For segment 0, bus+1 lands on PCIE0_IO_BASE (0x20100000) and the
    // buses after it on PCIE0_MEM32_BASE (0x20200000), which are the very
    // windows _CRS hands the root bridge.  An OS is entitled to treat an MCFG
    // range as reserved, so advertising 15 buses here claimed 0x20000000..
    // 0x20F00000 and took 13 of the root bridge's 14 MB of MEM32 away before
    // it could allocate a single BAR.
    //
    // The in-tree comment above already says a segment cannot span more than
    // one bus, but it only applied that clamp when device filtering and split
    // config spaces were both off.  The aperture is 1 MB regardless.
    //
    PcieBusSpan = PCIE_CFG_SIZE / SIZE_1MB;
    if (McfgTable->ConfigSpaces[0][Index].EndBusNumber >
        McfgTable->ConfigSpaces[0][Index].StartBusNumber + (PcieBusSpan - 1))
    {
      McfgTable->ConfigSpaces[0][Index].EndBusNumber =
        McfgTable->ConfigSpaces[0][Index].StartBusNumber + (PcieBusSpan - 1);
    }

    if (!McfgDeviceFiltering &&
        ((PcdGet32 (PcdPcieEcamCompliantSegmentsMask) & (1 << Index)) == 0))
    {
      McfgTable->ConfigSpaces[0][Index].BaseAddress += 0x8000;
    }

  }

  if (!McfgSplitConfigSpaces) {
    McfgTable->Header.Header.Length = OFFSET_OF (RK3576_MCFG_TABLE, ConfigSpaces[1]);
  }

  AcpiUpdateChecksum ((UINT8 *)McfgTable, McfgTable->Header.Header.Length);

  //
  // Print what was actually handed to the OS.  Reading this code got the
  // severity of the ECAM/_CRS overlap wrong twice in one session, so the
  // tables say what they contain rather than being inferred from the source.
  //
  DEBUG ((
    DEBUG_ERROR,
    "AcpiPlatform: ECAM mode=%u filter=%u split=%u offset=%u bus=%u..%u\n",
    PcieEcamMode,
    McfgDeviceFiltering,
    McfgSplitConfigSpaces,
    PcieBusOffset,
    PcieBusMin,
    PcieBusMax
    ));
  for (Index = 0; Index < NUM_PCIE_CONTROLLER; Index++) {
    DEBUG ((
      DEBUG_ERROR,
      "AcpiPlatform:   seg%u [0] base=0x%lx bus %u..%u\n",
      Index,
      McfgTable->ConfigSpaces[0][Index].BaseAddress,
      McfgTable->ConfigSpaces[0][Index].StartBusNumber,
      McfgTable->ConfigSpaces[0][Index].EndBusNumber
      ));
    if (McfgSplitConfigSpaces) {
      DEBUG ((
        DEBUG_ERROR,
        "AcpiPlatform:   seg%u [1] base=0x%lx bus %u..%u\n",
        Index,
        McfgTable->ConfigSpaces[1][Index].BaseAddress,
        McfgTable->ConfigSpaces[1][Index].StartBusNumber,
        McfgTable->ConfigSpaces[1][Index].EndBusNumber
        ));
    }
  }

  AcpiUpdateSdtNameInteger (mDsdtTable, "PBMI", PcieBusMin);
  AcpiUpdateSdtNameInteger (mDsdtTable, "PBMA", PcieBusMax);
  AcpiUpdateSdtNameInteger (mDsdtTable, "PBOF", PcieBusOffset);

  return EFI_SUCCESS;
}

/**
  "Windows graphics driver" off, in setup or for this start in the list of
  systems (PcdAcpiGpuHideOnce): hide the display and the GPU, both, or
  Windows would take a GPU alone for the screen's adapter (Display.asl).
  Windows then keeps the firmware's picture with its basic display driver:
  the framebuffer is EfiRuntimeServicesData, and the VOP2, its clocks and
  the output are left running for every OS but Linux.
**/
STATIC
VOID
AcpiHideGpu (
  VOID
  )
{
  BOOLEAN  Display;
  BOOLEAN  Gpu;

  if (!mGpuOff && !PcdGetBool (PcdAcpiGpuHideOnce)) {
    return;
  }

  Display = AcpiHideDevice ((UINT8 *)mDsdtTable, mDsdtTable->Length, "DSP0");
  Gpu     = AcpiHideDevice ((UINT8 *)mDsdtTable, mDsdtTable->Length, "GPU0");
  DEBUG ((DEBUG_INFO, "AcpiPlatform: Windows graphics driver off: DSP0 %a, GPU0 %a\n", Display ? "hidden" : "not found", Gpu ? "hidden" : "not found"));
}

STATIC
VOID
EFIAPI
AcpiPlatformExitBootServicesOsHandler (
  IN EXIT_BOOT_SERVICES_OS_CONTEXT  *Context
  )
{
  EXIT_BOOT_SERVICES_OS_TYPE  OsType = Context->OsType;

  if ((mAcpiSdtProtocol == NULL) || (mDsdtTable == NULL)) {
    return;
  }

  //
  // Hide EHCI PNP ID for Windows to avoid binding to the inbox driver,
  // which by default uses atomics on uncached memory and would crash
  // the system.
  //
  if (OsType == ExitBootServicesOsWindows) {
    AcpiUpdateSdtNameInteger (mDsdtTable, "EHID", 0);
    AcpiHideGpu ();
  }

  //
  // If the boot device is SDMMC, mark the slot as non-removable.
  // This allows Windows to create a page file on it.
  //
  if (mIsSdmmcBoot) {
    AcpiUpdateSdtNameInteger (mDsdtTable, "SDRM", 0);
  }

  AcpiFixupPcieEcam (OsType);

  AcpiUpdateChecksum ((UINT8 *)mDsdtTable, mDsdtTable->Length);
}

STATIC
BOOLEAN
IsDeviceSdmmc (
  IN EFI_HANDLE  Handle
  )
{
  EFI_STATUS                         Status;
  EFI_DEVICE_PATH_PROTOCOL           *DevicePath;
  EFI_HANDLE                         DeviceHandle;
  NON_DISCOVERABLE_DEVICE            *Device;
  EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR  *Descriptor;

  DevicePath = DevicePathFromHandle (Handle);

  if (  (DevicePath == NULL)
     || (DevicePath->Type != HARDWARE_DEVICE_PATH)
     || (DevicePath->SubType != HW_VENDOR_DP))
  {
    return FALSE;
  }

  Status = gBS->LocateDevicePath (
                  &gEdkiiNonDiscoverableDeviceProtocolGuid,
                  &DevicePath,
                  &DeviceHandle
                  );
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Status = gBS->HandleProtocol (
                  DeviceHandle,
                  &gEdkiiNonDiscoverableDeviceProtocolGuid,
                  (VOID **)&Device
                  );
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Descriptor = &Device->Resources[0];

  if ((Descriptor->Desc != ACPI_ADDRESS_SPACE_DESCRIPTOR) ||
      (Descriptor->ResType != ACPI_ADDRESS_SPACE_TYPE_MEM))
  {
    return FALSE;
  }

  return Descriptor->AddrRangeMin == PcdGet32 (PcdRkSdmmcBaseAddress);
}

STATIC  VOID  *mLoadedImageEventRegistration;

STATIC
VOID
EFIAPI
NotifyLoadedImage (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS                 Status;
  EFI_HANDLE                 *Handles;
  UINTN                      HandleCount;
  EFI_LOADED_IMAGE_PROTOCOL  *LoadedImage;

  while (TRUE) {
    Status = gBS->LocateHandleBuffer (
                    ByRegisterNotify,
                    NULL,
                    mLoadedImageEventRegistration,
                    &HandleCount,
                    &Handles
                    );
    if (EFI_ERROR (Status)) {
      if (Status != EFI_NOT_FOUND) {
        DEBUG ((
          DEBUG_ERROR,
          "AcpiPlatform: Failed to locate gEfiLoadedImageProtocolGuid. Status=%r\n",
          Status
          ));
      }

      break;
    }

    ASSERT (HandleCount == 1);

    Status = gBS->HandleProtocol (
                    Handles[0],
                    &gEfiLoadedImageProtocolGuid,
                    (VOID **)&LoadedImage
                    );
    FreePool (Handles);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "AcpiPlatform: Failed to get gEfiLoadedImageProtocolGuid. Status=%r\n",
        Status
        ));
      break;
    }

    if (LoadedImage->DeviceHandle == NULL) {
      continue;
    }

    //
    // If the last image was loaded from SDMMC, then assume that's
    // the boot device.
    //
    mIsSdmmcBoot = IsDeviceSdmmc (LoadedImage->DeviceHandle);
  }
}

STATIC
VOID
EFIAPI
NotifyReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINT8  Gpu;

  gBS->CloseEvent (Event);

  Gpu     = PcdGet8 (PcdAcpiGpu);
  mGpuOff = (BOOLEAN)((Gpu == ACPI_GPU_OFF) || (Gpu == ACPI_GPU_ONCE));
  if (Gpu == ACPI_GPU_ONCE) {
    PcdSet8S (PcdAcpiGpu, ACPI_GPU_ON);
  }

  AcpiPublishEdid ();
  AcpiPublishBacklight ();
  AcpiPublishGpuClockLimit ();

  EfiCreateProtocolNotifyEvent (
    &gEfiLoadedImageProtocolGuid,
    TPL_CALLBACK,
    NotifyLoadedImage,
    NULL,
    &mLoadedImageEventRegistration
    );
}

EFI_STATUS
EFIAPI
RK3576AcpiPlatformDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                             Status;
  EFI_EVENT                              Event;
  EXIT_BOOT_SERVICES_OS_NOTIFY_PROTOCOL  *ExitBootServicesOsNotify;

  if ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_ACPI) == 0) {
    DEBUG ((DEBUG_WARN, "AcpiPlatform: ACPI support is disabled by the settings.\n"));
    return EFI_UNSUPPORTED;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,                  // Type
                  TPL_CALLBACK,                       // NotifyTpl
                  NotifyEndOfDxeEvent,                // NotifyFunction
                  NULL,                               // NotifyContext
                  &gEfiEndOfDxeEventGroupGuid,        // EventGroup
                  &Event                              // Event
                  );
  ASSERT_EFI_ERROR (Status);

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,                  // Type
                  TPL_CALLBACK,                       // NotifyTpl
                  NotifyReadyToBoot,                  // NotifyFunction
                  NULL,                               // NotifyContext
                  &gEfiEventReadyToBootGuid,          // EventGroup
                  &Event                              // Event
                  );
  ASSERT_EFI_ERROR (Status);

  Status = gBS->LocateProtocol (
                  &gExitBootServicesOsNotifyProtocolGuid,
                  NULL,
                  (VOID **)&ExitBootServicesOsNotify
                  );
  ASSERT_EFI_ERROR (Status);
  if (!EFI_ERROR (Status)) {
    Status = ExitBootServicesOsNotify->RegisterHandler (
                                         ExitBootServicesOsNotify,
                                         AcpiPlatformExitBootServicesOsHandler
                                         );
    ASSERT_EFI_ERROR (Status);
  }

  return EFI_SUCCESS;
}
