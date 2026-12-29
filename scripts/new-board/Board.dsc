## @file
#
#  UEFI platform description for the %VENDORNAME% %NAME% (RK3576)
#
#  Made by scripts/new-board.py.  Only what the board's circuit decides is
#  here; the rest is in Silicon/Rockchip/RK3576/RK3576Base.dsc.inc.
#
#  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>
#  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
#
##

[Defines]
  PLATFORM_NAME                  = %PLAT%
  PLATFORM_VENDOR                = %VENDOR%
  PLATFORM_GUID                  = %GUID_PLATFORM%
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010019
  OUTPUT_DIRECTORY               = Build/$(PLATFORM_NAME)
  VENDOR_DIRECTORY               = Platform/$(PLATFORM_VENDOR)
  PLATFORM_DIRECTORY             = $(VENDOR_DIRECTORY)/$(PLATFORM_NAME)
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = Silicon/Rockchip/RK3576/RK3576.fdf
  RK_PLATFORM_FVMAIN_MODULES     = $(PLATFORM_DIRECTORY)/%PLAT%.Modules.fdf.inc
  FIRMWARE_VER                   = "0.1"

  # NEW-BOARD[storage]: SD slot and eMMC: TRUE only for what is soldered on (device tree: &sdmmc, &sdhci "okay")
  # The eMMC shares its pins with the SPI NOR: never TRUE on a board that
  # starts from SPI NOR.  TRUE without an eMMC costs minutes at every start.
  DEFINE RK_SD_ENABLE            = TRUE
  DEFINE RK_EMMC_ENABLE          = %EMMC%
  DEFINE RK_NOR_FLASH_ENABLE     = TRUE
  DEFINE RK_FVB_ENABLE           = TRUE

  # NEW-BOARD[ethernet]: Ethernet is off: TRUE once GmacIomux and mPhyReset in RockchipPlatformLib.c are right
  DEFINE RK3576_GMAC_ENABLE      = FALSE

  # NEW-BOARD[extras]: PCIe is off: TRUE once mPciePower and mPcieReset in RockchipPlatformLib.c are right
  DEFINE RK3576_PCIE_ENABLE      = FALSE

  # NEW-BOARD[extras]: clock chip is off: both TRUE if &i2c2 has an rtc@51 (HYM8563 family) and uses i2c2m0_xfer
  DEFINE RK_RTC8563_ENABLE       = FALSE
  DEFINE RK_I2C_ENABLE           = FALSE

  DEFINE RK_STATUS_LED_ENABLE    = FALSE
  DEFINE RK_AHCI_ENABLE          = FALSE
  DEFINE RK_860X_REGULATOR_ENABLE = FALSE
  DEFINE RK_DW_HDMI_QP_ENABLE    = TRUE
  DEFINE RK_DISPLAY_ENABLE       = TRUE
  DEFINE RK_AMD_GOP_ENABLE       = FALSE
  DEFINE RK_USB_ENABLE           = TRUE
  DEFINE RK_PLATFORM_SMBIOS_ENABLE = TRUE
  DEFINE SECURE_BOOT_ENABLE      = TRUE

  DEFINE NETWORK_ENABLE          = TRUE
  DEFINE NETWORK_SNP_ENABLE      = TRUE
  DEFINE NETWORK_IP4_ENABLE      = TRUE
  DEFINE NETWORK_IP6_ENABLE      = TRUE
  DEFINE NETWORK_PXE_BOOT_ENABLE = TRUE
  DEFINE NETWORK_HTTP_BOOT_ENABLE = TRUE
  DEFINE NETWORK_TLS_ENABLE      = TRUE
  DEFINE RK_REALTEK_UNDI_ENABLE  = FALSE
  DEFINE RK_X86_EMULATOR_ENABLE  = FALSE

!include Silicon/Rockchip/RK3576/RK3576Base.dsc.inc

[LibraryClasses.common]
  RockchipPlatformLib|$(PLATFORM_DIRECTORY)/Library/RockchipPlatformLib/RockchipPlatformLib.inf

[PcdsFixedAtBuild.common]
  # What the menu and an operating system call the board
  gRockchipTokenSpaceGuid.PcdPlatformName|"%NAME%"
  gRockchipTokenSpaceGuid.PcdPlatformVendorName|"%VENDORNAME%"
  gRockchipTokenSpaceGuid.PcdFamilyName|"%NAME%"
  gRockchipTokenSpaceGuid.PcdDeviceTreeName|"%DT%"

  # Where the settings are kept; follows from the image layout
  gRockchipTokenSpaceGuid.PcdNvStoragePreferSpiFlash|%NV_SPI%
  gRockchipTokenSpaceGuid.PcdRkFvbNvStorageSpiOffset|%NV_OFFSET%
%FIT_ADDRESS%
  # NEW-BOARD[storage]: the card-detect pin is not trusted: FALSE if &sdmmc has cd-gpios GPIO0 RK_PA7 or sdmmc0_det
  gRockchipTokenSpaceGuid.PcdRkSdmmcCardDetectBroken|TRUE

  # eMMC at 52 MHz: the speed the boards in this repository run at
  gRockchipTokenSpaceGuid.PcdDwcSdhciForceDefaultSpeed|FALSE
  gRockchipTokenSpaceGuid.PcdDwcSdhciForceHighSpeed|TRUE
  gRockchipTokenSpaceGuid.PcdDwcSdhciNonDllStrbinDelay|0xa
  gRockchipTokenSpaceGuid.PcdDwcSdhciDisableSdma|FALSE

  # NEW-BOARD[usb]: what the two shared high-speed lanes carry (device tree: who uses &combphy0_ps and &combphy1_psu)
  # COMBO_PHY_MODE_PCIE, _USB3 (combphy1: second USB port), _SATA or _UNCONNECTED
  gRK3576TokenSpaceGuid.PcdComboPhy0ModeDefault|$(COMBO_PHY_MODE_PCIE)
  gRK3576TokenSpaceGuid.PcdComboPhy1ModeDefault|$(COMBO_PHY_MODE_USB3)
  gRK3576TokenSpaceGuid.PcdUsbCDeviceWaitMs|0

  # NEW-BOARD[ethernet]: transmit delay: tx_delay of &gmac0, or 0 when phy-mode is "rgmii-id"
  gRK3576TokenSpaceGuid.PcdGmac0TxDelay|0

  # NEW-BOARD[power]: CPU clock is left as the SPL set it: 1608000000 needs 0.75 V on both CPU rails at power-on
  # Measure or look up vdd_cpu_big_s0 and vdd_cpu_lit_s0 first.  Too little
  # voltage makes the board crash at random.
  gRK3576TokenSpaceGuid.PcdCPULClusterClockHz|0
  gRK3576TokenSpaceGuid.PcdCPUBClusterClockHz|0

  # NEW-BOARD[power]: the PMIC is not touched. WRONG VOLTAGES CAN DESTROY THE BOARD: read the lines below first
  # 0x2AC40000 lets the firmware switch the board off and set the NPU supply.
  # Only when the device tree has, under &i2c1, pmic@23 "rockchip,rk806" with
  #   dcdc-reg1 = vdd_cpu_big_s0, dcdc-reg2 = vdd_npu_s0,
  #   dcdc-reg3 = vdd_cpu_lit_s0, dcdc-reg5 = vdd_gpu_s0
  # and the schematic says the same.  With any other PMIC or order: leave 0.
  gRK3576TokenSpaceGuid.PcdRk806I2cBase|0
  gRK3576TokenSpaceGuid.PcdRk806I2cAddress|0x23
  gRK3576TokenSpaceGuid.PcdRk806I2cBus|1

  # NEW-BOARD[extras]: the fan is off: 100 once mFan in RockchipPlatformLib.c is right
  gRK3576TokenSpaceGuid.PcdPwmFanSpeedDefault|0

  # Resets the chip at 120 C, whatever the operating system does
  gRK3576TokenSpaceGuid.PcdTsadcEnable|TRUE

  # Linux gets the device tree, Windows the ACPI tables
  gRK3576TokenSpaceGuid.PcdConfigTableModeDefault|$(CONFIG_TABLE_MODE_ACPI_FDT)
  gRK3576TokenSpaceGuid.PcdAcpiPcieRequireRootBridge|TRUE

  # The monitor's own resolution, and sound over HDMI
  gRK3588TokenSpaceGuid.PcdDisplayModePresetDefault|{ 0x00, 0x00, 0x00, 0x80 }
  gRK3588TokenSpaceGuid.PcdHdmiAudioPreset|TRUE

[Components.common]
  $(PLATFORM_DIRECTORY)/AcpiTables/AcpiTables.inf
  $(PLATFORM_DIRECTORY)/DeviceTree/Mainline.inf
  %LOGO%
  Silicon/Rockchip/RK3576/Drivers/RK3576AcpiPlatformDxe/RK3576AcpiPlatformDxe.inf
  # Does nothing while PcdRk806I2cBase is 0
  Silicon/Rockchip/RK3576/Drivers/Rk806I2cPowerOffDxe/Rk806I2cPowerOffDxe.inf
