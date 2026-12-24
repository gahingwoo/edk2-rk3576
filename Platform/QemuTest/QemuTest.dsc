## @file
#  The firmware's board independent parts in QEMU's "virt" machine: the
#  display driver with its mode choice and rotation, the touch driver, the
#  on-screen keyboard, the Chinese font, the system picker, the setup pages
#  and the patches to EDK2.  The settings are the TaishanPi 3M's.  For
#  scripts/tests/qemu-boot; never for a board.
#
#  QemuTestPkg is in edk2-extras: scripts/tests/qemu-boot/run.sh fetches it.
#
#  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME                  = QemuTest
  PLATFORM_GUID                  = 5a1b8f5c-3c4e-4d0b-9b1e-0f5e2c7d8a63
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/QemuTest
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE|NOOPT
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = Platform/QemuTest/QemuTest.fdf

!include ArmVirtPkg/ArmVirtQemu.dsc
!include QemuTestPkg/QemuTest.dsc.inc

[Defines]
  PLATFORM_NAME                  = QemuTest
  PLATFORM_GUID                  = 5a1b8f5c-3c4e-4d0b-9b1e-0f5e2c7d8a63
  OUTPUT_DIRECTORY               = Build/QemuTest
  FLASH_DEFINITION               = Platform/QemuTest/QemuTest.fdf

# As RK3576Base.dsc.inc
[BuildOptions]
  GCC:*_*_*_PLATFORM_FLAGS = -I$(WORKSPACE)/Silicon/Rockchip/RK3576/Include -I$(WORKSPACE)/Silicon/Rockchip/Include
  GCC:*_*_AARCH64_CC_FLAGS = -DSOC_RK3576 -Wno-error=unused-function

[LibraryClasses.common]
  AcpiLib|EmbeddedPkg/Library/AcpiLib/AcpiLib.inf
  ArmbianOnceLib|Silicon/Rockchip/Library/ArmbianOnceLib/ArmbianOnceLib.inf
  BootEntryLib|ExtrasPkg/Library/BootEntryLib/BootEntryLib.inf
  SystemPickerLib|ExtrasPkg/Library/SystemPickerLib/SystemPickerLib.inf
  SystemListLib|ExtrasPkg/Library/SystemListLib/SystemListLib.inf
  GpioLib|Platform/QemuTest/Library/GpioLibNull/GpioLibNull.inf
  PlatformBootManagerLib|Silicon/Rockchip/Library/PlatformBootManagerLib/PlatformBootManagerLib.inf
  RockchipDisplayLib|Silicon/Rockchip/Library/DisplayLib/RockchipDisplayLib.inf

#
# The values are those of Rockchip.dsc.inc, RK3576Base.dsc.inc and
# TaishanPi3M.dsc.
#
[PcdsFixedAtBuild.common]
  # QemuBoardDxe calls the "mmio" disk of a test the controller at the first
  gRockchipTokenSpaceGuid.PcdDwcSdhciBaseAddress|0x2A330000
  gRockchipTokenSpaceGuid.PcdRkSdmmcBaseAddress|0x2A310000
  gRockchipTokenSpaceGuid.PcdPlatformName|"QEMU test"
  gRockchipTokenSpaceGuid.PcdPlatformVendorName|"edk2-rk3576"
  gRK3576TokenSpaceGuid.PcdCpuMaxFreqSupported|TRUE
  gRK3576TokenSpaceGuid.PcdCpuMaxFreqDefault|0
  gRK3576TokenSpaceGuid.PcdDisplayBrightnessDefault|60
  gRockchipTokenSpaceGuid.PcdDefaultBootOsDefault|0
  gRockchipTokenSpaceGuid.PcdOsPickerTimeoutDefault|3
  gRK3588TokenSpaceGuid.PcdScreenshotTargetDefault|0
  gRK3588TokenSpaceGuid.PcdDisplayModePresetDefault|{ 0x00, 0x00, 0x00, 0x80 }
  gRK3588TokenSpaceGuid.PcdDisplayConnectors|{CODE({
    VOP_OUTPUT_IF_MIPI0,
    VOP_OUTPUT_IF_HDMI0
  })}
  gRK3588TokenSpaceGuid.PcdDisplayModeCustomDefault|{CODE({
    .OscFreq     = 25175,
    .HActive     = 640,
    .HFrontPorch = 16,
    .HSync       = 96,
    .HBackPorch  = 48,
    .HSyncActive = 0,
    .VActive     = 480,
    .VFrontPorch = 10,
    .VSync       = 2,
    .VBackPorch  = 33,
    .VSyncActive = 0,
  })}
  gRK3588TokenSpaceGuid.PcdDisplayForceOutputDefault|TRUE
  gRK3588TokenSpaceGuid.PcdDisplayDuplicateOutputDefault|FALSE
  gRK3588TokenSpaceGuid.PcdDisplayRotationDefault|0
  gRK3588TokenSpaceGuid.PcdHdmiSignalingModeDefault|0

[PcdsDynamicDefault.common]
  gEfiMdeModulePkgTokenSpaceGuid.PcdVideoHorizontalResolution|0
  gEfiMdeModulePkgTokenSpaceGuid.PcdVideoVerticalResolution|0
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutColumn|100
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutRow|31
  gEfiMdeModulePkgTokenSpaceGuid.PcdSetupConOutColumn|100
  gEfiMdeModulePkgTokenSpaceGuid.PcdSetupConOutRow|31

[PcdsDynamicHii.common.DEFAULT]
  gEfiMdeModulePkgTokenSpaceGuid.PcdBootDiscoveryPolicy|L"BootDiscoveryPolicy"|gBootDiscoveryPolicyMgrFormsetGuid|0x0|2
  gRK3576TokenSpaceGuid.PcdCpuMaxFreq|L"CpuMaxFreq"|gRK3576DxeFormSetGuid|0x0|gRK3576TokenSpaceGuid.PcdCpuMaxFreqDefault
  gRK3576TokenSpaceGuid.PcdConfigTableMode|L"ConfigTableMode"|gRK3576DxeFormSetGuid|0x0|3
  gRK3576TokenSpaceGuid.PcdAcpiGpu|L"AcpiGpu"|gRK3576DxeFormSetGuid|0x0|1
  gRK3576TokenSpaceGuid.PcdDisplayBrightness|L"DisplayBrightness"|gRK3576DxeFormSetGuid|0x0|gRK3576TokenSpaceGuid.PcdDisplayBrightnessDefault
  gRK3588TokenSpaceGuid.PcdDisplayConnectorsMask|L"DisplayConnectorsMask"|gRK3576DxeFormSetGuid|0x0|0|BS
  gRK3588TokenSpaceGuid.PcdDisplayModePreset|L"DisplayModePreset"|gRK3576DxeFormSetGuid|0x0|{0x13, 0x00, 0x00, 0x00}
  gRK3588TokenSpaceGuid.PcdDisplayModeCustom|L"DisplayModeCustom"|gRK3576DxeFormSetGuid|0x0|{0x0}
  gRK3588TokenSpaceGuid.PcdDisplayConnectorsPriority|L"DisplayConnectorsPriority"|gRK3576DxeFormSetGuid|0x0|{0x0}
  gRK3588TokenSpaceGuid.PcdDisplayForceOutput|L"DisplayForceOutput"|gRK3576DxeFormSetGuid|0x0|TRUE
  gRK3588TokenSpaceGuid.PcdDisplayDuplicateOutput|L"DisplayDuplicateOutput"|gRK3576DxeFormSetGuid|0x0|FALSE
  gRK3588TokenSpaceGuid.PcdDisplayRotation|L"DisplayRotation"|gRK3576DxeFormSetGuid|0x0|0
  gRK3588TokenSpaceGuid.PcdHdmiSignalingMode|L"HdmiSignalingMode"|gRK3576DxeFormSetGuid|0x0|0
  gRK3588TokenSpaceGuid.PcdScreenshotTarget|L"ScreenshotTarget"|gRK3576DxeFormSetGuid|0x0|gRK3588TokenSpaceGuid.PcdScreenshotTargetDefault
  gRockchipTokenSpaceGuid.PcdDefaultBootOs|L"DefaultBootOs"|gRK3576DxeFormSetGuid|0x0|gRockchipTokenSpaceGuid.PcdDefaultBootOsDefault
  gRockchipTokenSpaceGuid.PcdOsPickerTimeout|L"OsPickerTimeout"|gRK3576DxeFormSetGuid|0x0|gRockchipTokenSpaceGuid.PcdOsPickerTimeoutDefault

[Components.common]
  Platform/QemuTest/Drivers/QemuBoardDxe/QemuBoardDxe.inf
  Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/LcdGraphicsOutputDxe.inf
  Platform/LCKFB/Drivers/TouchKeysDxe/TouchKeysDxe.inf
  Platform/LCKFB/Drivers/TouchKeysDxe/TouchTest.inf
  Silicon/Rockchip/Drivers/OnScreenKeyboardDxe/OnScreenKeyboardDxe.inf
  Silicon/Rockchip/Drivers/ZhHansFontDxe/ZhHansFontDxe.inf
  Silicon/Rockchip/Drivers/ScreenshotDxe/ScreenshotDxe.inf
  Silicon/Rockchip/Drivers/DebugReportDxe/DebugReportDxe.inf {
    <LibraryClasses>
      # Its log is only there on a board; this says so instead of not linking.
      MemDebugLogLib|OvmfPkg/Library/MemDebugLogLib/MemDebugLogDxeLib.inf
  }
  ExtrasPkg/Drivers/UsbDiskModeDxe/UsbDiskModeDxe.inf

  # What connects the disks before the picker looks at them
  MdeModulePkg/Universal/BootManagerPolicyDxe/BootManagerPolicyDxe.inf

  Silicon/Rockchip/Applications/ArmbianOnce/ArmbianOnce.inf
  Silicon/Rockchip/Applications/FullReset/FullReset.inf
  Silicon/Rockchip/Applications/MaskromReset/MaskromReset.inf

  #
  # A component listed again replaces the one of ArmVirtQemu.dsc.
  #
  # QemuBoardDxe has ramfb: with no fw_cfg this driver finds no screen.
  OvmfPkg/QemuRamfbDxe/QemuRamfbDxe.inf {
    <LibraryClasses>
      QemuFwCfgLib|OvmfPkg/Library/QemuFwCfgLib/QemuFwCfgLibNull.inf
  }
  # Without VarCheckUefiLib, as on the boards: they take any BootOrder.
  MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf {
    <LibraryClasses>
      NULL|EmbeddedPkg/Library/NvVarStoreFormattedLib/NvVarStoreFormattedLib.inf
      BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  }
  MdeModulePkg/Application/UiApp/UiApp.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/BootDiscoveryPolicyUiLib/BootDiscoveryPolicyUiLib.inf
      NULL|MdeModulePkg/Library/DeviceManagerUiLib/DeviceManagerUiLib.inf
      NULL|MdeModulePkg/Library/BootManagerUiLib/BootManagerUiLib.inf
      NULL|MdeModulePkg/Library/BootMaintenanceManagerUiLib/BootMaintenanceManagerUiLib.inf
      NULL|Silicon/Rockchip/RK3576/Library/AboutUiLib/AboutUiLib.inf
  }
