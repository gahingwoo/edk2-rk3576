## @file
#
#  UEFI Platform Description for ArmSoM CM5-IO (RK3576)
#
#  The ArmSoM CM5 is a Raspberry-Pi CM4-form-factor compute module built on
#  the Rockchip RK3576 SoC.  The CM5-IO is the official carrier board that
#  provides full-size HDMI 2.1, GbE, USB-C PD (FUSB302), 2x USB-A 3.0/2.0,
#  a 40-pin RPi-compatible GPIO header, M.2 PCIe slot, and a MicroSD slot.
#
#  Board:  ArmSoM CM5-IO (CM5 module + CM5-IO carrier)
#  SoC:    RK3576 (4xA72 + 4xA53, same silicon as Radxa ROCK 4D)
#  PMIC:   RK806 @ I2C1 0x23 (interrupt GPIO0 PA6)
#  RTC:    HYM8563 @ I2C2 0x51 (interrupt GPIO0 PA0)
#  WiFi:   BW3752-50B1 (Synaptics/Broadcom BCM43752) via SDIO (sdio/sdmmc1);
#          ArmSoM's vendor DTS still says rtl8852bs, the CM5 V1.0 module
#  BT:     the same module's BCM4362A2 core via UART4 M1
#  Debug:  UART0 @ 0x2AD40000, 1.5 Mbaud
#
#  Key differences vs Radxa ROCK 4D (same RK3576):
#    - eMMC: onboard (CM5 module, sdhci @ 0x2A330000)  ← ENABLED here
#    - WiFi: onboard (CM5 module, SDIO sdmmc1)         ← powered in EarlyInit
#    - USB HOST 5V: GPIO4_PB0  (ROCK 4D: GPIO0_PD3)
#    - USB OTG 5V:  GPIO2_PB6  (ROCK 4D: GPIO2_PD2)
#    - PCIe reset:  GPIO2_PB1  (ROCK 4D: GPIO2_PB4)
#    - PCIe power:  GPIO0_PC3  (ROCK 4D: GPIO2_PD3)
#    - GMAC0 reset: GPIO2_PB3  (ROCK 4D: GPIO2_PB5)
#    - GMAC0 mode:  rgmii-rxid, tx_delay=0x21 (ROCK 4D: rgmii-id, 0/0)
#    - HDMI 5V:     always-on from carrier board (ROCK 4D: GPIO2_PB0)
#
#  GPIO verified from: ArmSoM rockchip-kernel (linux-6.1-stan-rkr6.1)
#    rk3576-armsom-cm5.dtsi + rk3576-armsom-cm5-io.dts + rk3576-rk806.dtsi
#
#  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>
#  Copyright (c) 2025, ArmSoM CM5-IO EDK2 Port
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
#
##

################################################################################
[Defines]
  PLATFORM_NAME                  = CM5IO
  PLATFORM_VENDOR                = ArmSoM
  PLATFORM_GUID                  = c2d3e4f5-a6b7-4c8d-9e0f-1a2b3c4d5e6f
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010019
  OUTPUT_DIRECTORY               = Build/$(PLATFORM_NAME)
  VENDOR_DIRECTORY               = Platform/$(PLATFORM_VENDOR)
  PLATFORM_DIRECTORY             = $(VENDOR_DIRECTORY)/$(PLATFORM_NAME)
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = Silicon/Rockchip/RK3576/RK3576.fdf
  RK_PLATFORM_FVMAIN_MODULES     = $(PLATFORM_DIRECTORY)/CM5IO.Modules.fdf.inc
  FIRMWARE_VER                   = "0.1"

  # Storage devices
  DEFINE RK_SD_ENABLE            = TRUE
  DEFINE RK_EMMC_ENABLE          = TRUE   # HS400ES not implemented in UEFI SDHCI; HS400 disabled via PCD below
  DEFINE RK_NOR_FLASH_ENABLE     = TRUE
  DEFINE RK_FVB_ENABLE           = TRUE
  # The battery-backed RTC: LK8563S (U2405) at 0x51 on I2C2, on the CM5
  # module (ArmSoM-CM5-1V1 schematic p14), battery VRTC from the carrier.
  # GetTime/SetTime use it through I2cDxe; the virtual clock stays as the
  # fallback when it does not answer.  See Hym8563RealTimeClockLib.c.
  DEFINE RK_RTC8563_ENABLE       = TRUE
  DEFINE RK_I2C_ENABLE           = TRUE

  # Status LEDs
  DEFINE RK_STATUS_LED_ENABLE    = FALSE

  # Ethernet
  DEFINE RK3576_GMAC_ENABLE      = TRUE

  # PCIe (RK3576 native host bridge library)
  DEFINE RK3576_PCIE_ENABLE      = TRUE

  # AHCI: RK3576 has no SATA controller
  DEFINE RK_AHCI_ENABLE          = FALSE

  # Display: RK3576 DW HDMI QP (HDMI 2.1), same IP as ROCK 4D
  DEFINE RK_DW_HDMI_QP_ENABLE    = TRUE
  DEFINE RK_DISPLAY_ENABLE       = TRUE

  # Non-OSI binaries not present for RK3576
  DEFINE RK_AMD_GOP_ENABLE       = FALSE

  # Secure Boot: UEFI image verification + Microsoft UEFI CA key enrolment
  DEFINE SECURE_BOOT_ENABLE      = TRUE

  # Networking
  DEFINE NETWORK_ENABLE          = TRUE
  DEFINE NETWORK_SNP_ENABLE      = TRUE
  DEFINE NETWORK_IP4_ENABLE      = TRUE
  DEFINE NETWORK_IP6_ENABLE      = TRUE
  DEFINE NETWORK_PXE_BOOT_ENABLE = TRUE
  #
  # HTTP(S) boot, as on the ROCK 4D.  It was off while FVMAIN was 95% full.
  # With it FVMAIN goes from 84% (2.6 MB free) to 93% (1.0 MB free); the
  # compressed BL33_AP_UEFI.Fv grows by 226 KB.  The bogus ConvertPages at
  # 0x180000000 once blamed on HttpDxe was the Realtek UNDI binaries, whose
  # PE ImageBase is 0x180000000 (the loader tries it, then relocates); they
  # are not built for this board.
  #
  DEFINE NETWORK_HTTP_BOOT_ENABLE = TRUE   # DnsDxe+HttpDxe+HttpUtilitiesDxe+HttpBootDxe in FV
  DEFINE NETWORK_TLS_ENABLE      = TRUE   # TlsDxe+TlsAuthConfigDxe, required for HTTPS boot
  #
  # No Realtek NIC on CM5-IO: GMAC0 goes to an on-module MotorComm YT8531.
  # (The DT and the EDK2 port both used to claim RTL8211F; the schematic says
  # otherwise: U6601 = YT8531C-CA.)
  #
  DEFINE RK_REALTEK_UNDI_ENABLE  = FALSE
  DEFINE RK_X86_EMULATOR_ENABLE  = FALSE

  # SMBIOS system tables
  DEFINE RK_PLATFORM_SMBIOS_ENABLE = TRUE

  # USB: DWC3 DRD0 @ 0x23000000 (USB-C, USBDP PHY SS+HS)
  #       DWC3 DRD1 @ 0x23400000 (USB-A, combphy1 SS+HS)
  DEFINE RK_USB_ENABLE           = TRUE

  # Boot option "Armbian (U-Boot)".  Needs the SPL from scripts/build-spl.sh
  # (SPL_* in boards/cm5io.conf); with any other SPL the option is not listed.
  DEFINE RK_ARMBIAN_ONCE_ENABLE  = TRUE

!include Silicon/Rockchip/RK3576/RK3576Base.dsc.inc

################################################################################
[LibraryClasses.common]
  # The only library this board overrides.  Everything else (PCI, SD/eMMC,
  # OTP, GPIO, reset, CRU, SDRAM) is the SoC's and lives in RK3576Base.
  RockchipPlatformLib|$(PLATFORM_DIRECTORY)/Library/RockchipPlatformLib/RockchipPlatformLib.inf

################################################################################
[PcdsFixedAtBuild.common]
  # USB-C DisplayPort Alt Mode (docs/usbc-dp.md): the option exists on this
  # board (TYPEC_AUXP/N on SBU1/2, sbu1/2-dc-gpios GPIO4_C4/C5) and is on
  # by default.
  gRK3576TokenSpaceGuid.PcdUsbcDpSupported|TRUE
  gRK3576TokenSpaceGuid.PcdUsbcDpDefault|1
!if $(USB_DISK_ENABLE) == TRUE
  # USB disk mode on the USB-C port (docs/dev/usb-disk-mode.md).
  gRK3576TokenSpaceGuid.PcdUsbDevicePortConnector|1
  gRK3576TokenSpaceGuid.PcdUsbDiskBoardId|0x35760002
!endif

  #
  # Everything the SoC decides (memory map, UART, GIC, CRU, SD/eMMC/FSPI
  # bases, I2C, ComboPHY, FDT defaults, network defaults) is in
  # Silicon/Rockchip/RK3576/RK3576Base.dsc.inc.  What follows is only what
  # actually differs between this carrier and ROCK 4D.
  #

  # SMBIOS identification
  gRockchipTokenSpaceGuid.PcdPlatformName|"CM5-IO"
  gRockchipTokenSpaceGuid.PcdPlatformVendorName|"ArmSoM"
  gRockchipTokenSpaceGuid.PcdFamilyName|"CM5"
  gRockchipTokenSpaceGuid.PcdProductUrl|"https://www.armsom.org/product-page/cm5-io"
  gRockchipTokenSpaceGuid.PcdDeviceTreeName|"rk3576-armsom-cm5-io"

  # eMMC is onboard on the CM5 module (ROCK 4D has none).
  #
  # HS200 and HS400 both require SDR104/DDR clock at 200 MHz which depends on
  # the DWC DLL and a CRU-frequency hand-off that the UEFI SDHCI stack cannot
  # synchronise correctly, so neither is used.
  #
  # HighSpeed (52 MHz, non-DLL sampling) vs legacy (26 MHz SDR): legacy was
  # chosen when HighSpeed looked marginal on a cold controller: booted from
  # SD/SPI, with no from-eMMC stage having tuned its phase, the command line
  # worked but 8-bit data reads CRC'd and enumeration stalled.
  #
  # That trade was worse than it looked.  Legacy fixed reads and left *every
  # multi-block write broken*: CMD25 died with an SDHCI Data Timeout and took
  # the card with it (221 error events in a boot), so UEFI variables never
  # persisted.  Measured 2026-09-17, booting from eMMC, with HighSpeed back on:
  #
  #   [NVWR]    512 B ( 1 blk)  W=Success  R=Success  match=YES
  #   [NVWR]   1024 B ( 2 blk)  W=Success  R=Success  match=YES
  #   [NVWR]   2048 B ( 4 blk)  W=Success  R=Success  match=YES
  #   [NVWR]   4096 B ( 8 blk)  W=Success  R=Success  match=YES
  #   [NVWR]   8192 B (16 blk)  W=Success  R=Success  match=YES
  #   [NVWR] 196608 B           W=Success   -> "Found boot disk for NV storage!"
  #
  # every size written and read back byte-identical, SDHCI errors down from 224
  # to one (the benign CMD7 deselect), and reads did not regress; enumeration
  # reached timing = 8, width = 8, 52 MHz normally.
  #
  # NOT YET TESTED: the cold case the legacy workaround was originally for, ie.
  # booting from SD with the eMMC controller untouched by any earlier stage.
  # If 8-bit read CRC errors come back there, that is this pair of lines.
  gRockchipTokenSpaceGuid.PcdDwcSdhciForceDefaultSpeed|FALSE
  gRockchipTokenSpaceGuid.PcdDwcSdhciForceHighSpeed|TRUE
  gRockchipTokenSpaceGuid.PcdDwcSdhciNonDllStrbinDelay|0xa   # per U-Boot rk3576_data.ddr50_strbin_delay_num
  # Answered 2026-09-17: PIO writes fail exactly like SDMA ones (the transfer
  # dies at PioBlockIndex 2), so the eMMC write fault is NOT in the DMA path.
  # The switch stays available for the next time that question comes up.
  gRockchipTokenSpaceGuid.PcdDwcSdhciDisableSdma|FALSE

  # FVB / NV variable store.
  #
  # This carrier's SPI NOR is 64 KB, too small for the 192 KB NV store, and in
  # practice not even detected (SPL reports "unrecognized JEDEC id 00 00 00").
  # So NV has to live on the boot medium (SD/eMMC), which means:
  #
  #   - PreferSpiFlash must be FALSE, or RkFvbDxe keeps the SPI path and never
  #     falls back to the disk dump.
  #   - PcdFitImageFlashAddress must point at the FIT on the boot medium, or
  #     FvbCheckBootDiskDeviceHasFirmware reads offset 0, gets FDT_ERR_BADMAGIC,
  #     and the boot disk is never adopted ("Variable store changes will NOT
  #     persist!").  SD/eMMC layout puts the FIT at sector 16384 = 0x800000.
  #   - The NV offset is reused as the byte offset on that medium. It cannot stay
  #     at 0xFC0000, because on the 32 MB SD/eMMC layout that address falls
  #     *inside* the FIT payload (0x800000..0x1550000). 0x1600000 sits past the
  #     payload with room for the 192 KB store, still inside the 32 MB image.
  #
  gRockchipTokenSpaceGuid.PcdRkFvbNvStorageSpiOffset|0x1600000
  gRockchipTokenSpaceGuid.PcdNvStoragePreferSpiFlash|FALSE
  gRockchipTokenSpaceGuid.PcdFitImageFlashAddress|0x800000

  # GMAC0 goes to an on-module Motorcomm YT8531C in rgmii-id mode, as mainline
  # Linux runs it on this board: no MAC-side delays, both delays in the PHY,
  # which MotorcommPhy.c programs (1.95 ns RX and TX). This used to be 0x21, a
  # MAC-side TX delay from the vendor's rgmii-rxid setup, on top of the PHY's
  # own TX delay, so TX was delayed twice. Windows' dwc_eqos keeps whatever the
  # firmware leaves here, and got link at 1000 Mbps but no DHCP lease.
  gRK3576TokenSpaceGuid.PcdGmac0TxDelay|0

  # FDT + ACPI both installed (0x3).  Linux keeps using the mainline DTS;
  # ACPI-only OSes (Windows on Arm, FreeBSD) get the RK3576 tables.
  # The ROCK 4D and the TaishanPi 3M install both too.  Switchable at
  # runtime in the front-page menu.
  gRK3576TokenSpaceGuid.PcdConfigTableModeDefault|$(CONFIG_TABLE_MODE_ACPI_FDT)

  # TSADC sampling and the hardware thermal shutdown: a CRU (chip) reset at
  # 120 C plus trim, armed only after the readings check out (Rk3576TsadcLib.c).
  # The same limit and mode rk3576.dtsi gives Linux; an OS without a TSADC
  # driver had no over-temperature protection at all before this.
  gRK3576TokenSpaceGuid.PcdTsadcEnable|TRUE

  # SARADC converter clock (1 MHz from xin24m) for the DSDT's \_SB.ADC0,
  # which carries the Maskrom key (Saradc.asl).  Clocks only.
  gRK3576TokenSpaceGuid.PcdRk3576SaradcClockInit|TRUE
  # A real button on the RK806's PWRON_L: SW4 "PWR_KEY" (carrier schematic 1V1, KEY page, TS_1088).  The
  # "Power button" setup option is offered once the firmware also
  # reaches the RK806 (PcdRk806I2cBase).
  gRK3576TokenSpaceGuid.PcdAcpiPwrKeySupported|TRUE

  # The carrier fan on CN32 (PWM2 ch6, GPIO2_D6; PwmFanIoSetup in this
  # board's RockchipPlatformLib.c).  100% with the output inverted holds the
  # pin low, the level it had before the firmware touched it, so the fan does
  # whatever it always did unless ACPI fan control is turned on.  20 kHz, the
  # vendor device tree's period.
  gRK3576TokenSpaceGuid.PcdPwmFanSpeedDefault|100
  gRK3576TokenSpaceGuid.PcdPwmFanPeriodNs|50000

  # Fan Mode (AcpiTables/Fan.asl): the setup option exists on this board, and
  # defaults to Always on (0, no fan SSDT) until the fan's polarity and its
  # behaviour at partial duty have been seen on the board.
  gRK3576TokenSpaceGuid.PcdAcpiFanControlSupported|TRUE
  gRK3576TokenSpaceGuid.PcdAcpiFanControlDefault|0

  # SDIO Wi-Fi (the CM5 module's BW3752-50B1, BCM43752) for an ACPI OS: the
  # setup option exists on this board and is off by default.  When on,
  # Cm5ioWifi.c sets the pins and clock, cycles WL_REG_ON and probes the
  # card, and the Wi-Fi SSDT (AcpiTables/Wifi.asl) is installed.  See
  # woa-rk3576 docs/dev/wifi.md.  Not run on hardware.
  gRK3576TokenSpaceGuid.PcdAcpiSdioWifiSupported|TRUE
  # The 40-pin header (J4): Cm5ioPin40.c describes it, AcpiTables has its
  # UART and RhProxy SSDTs.  Both setup options stay off by default.
  gRK3576TokenSpaceGuid.PcdPin40Supported|TRUE
  # The LEDs for an ACPI OS (AcpiTables/Leds.asl, woa-rk3576 rkled): the
  # setup option exists on this board and is off by default.
  gRK3576TokenSpaceGuid.PcdAcpiLedsSupported|TRUE

  # Default display mode.
  #
  # BRING-UP OVERRIDE, not a considered default: 0x0F is 1920x1080@60, forced
  # because the HDMI capture card used as the objective instrument for the
  # intermittent-no-signal work only accepts 1080p. The comment here used to
  # claim 2560x1440@60 while the value said otherwise.
  #
  # 0x80000000 = NATIVE: follow the sink's EDID.
  #
  # This was 0x0F (1920x1080) as a bring-up override, because the HDMI capture
  # card used as the objective instrument only accepted 1080p.  That card was
  # retired in favour of a monitor, so the override outlived its reason.
  #
  # Verified 2026-09-16: the board takes the EDID preferred mode, comes up at
  # 2560x1440, completes all 22 HDMI setup steps, and shows a picture.
  #
gRK3588TokenSpaceGuid.PcdDisplayModePresetDefault|{ 0x00, 0x00, 0x00, 0x80 }

  #
  # DP0 after HDMI: a DisplayPort monitor on USB-C (setup option "USB-C
  # DisplayPort", UsbcDpDisplayDxe).  Offered only when the option is on and
  # the alt mode was entered at boot; HDMI still has its 5 s to raise
  # hot-plug and wins if it does (docs/usbc-dp.md).
  #
  gRK3588TokenSpaceGuid.PcdDisplayConnectors|{CODE({
    VOP_OUTPUT_IF_HDMI0,
    VOP_OUTPUT_IF_DP0
  })}

  #
  # HDMI audio: at ExitBootServices, mclk_sai6 = 12.288 MHz and the HDMI
  # controller set up for 48 kHz 2-channel L-PCM (DwHdmiQpAudio.c), and
  # \_SB.SAI6 published for the woa-rk3576 audio drivers (Sai.asl).
  # Nothing is written for a DVI sink or a sink whose EDID has no basic
  # audio.  Not run on hardware.
  #
  gRK3588TokenSpaceGuid.PcdHdmiAudioPreset|TRUE

  #
  # The SYN43752 WiFi/BT module on the CM5 takes its 32 kHz LPO from the
  # LK8563S CLKOUT (ArmSoM-CM5-1V1 schematic: R2425 0R, net 32KOUT_RTC2WIFI
  # to the module's LPO; &sdio_pwrseq ext_clock = <&hym8563> in the DTS).
  # CLKOUT is battery-backed: if an OS ever switched it off, WiFi and
  # Bluetooth would stay dead.  Turn it back on at boot
  # (Hym8563RealTimeClockLib, register 0x0D only).  The ROCK 4D wires CLKOUT
  # to the SoC only (32KOUT_RTC2SOC) and leaves this off.
  #
  gRockchipTokenSpaceGuid.PcdRtc8563ClkoutEnable|TRUE

  #
  # Analog audio: the ES8388 on I2C0 (0x10) and SAI1, output on the 3-pin
  # header CN3 and the 40-pin header.  Cm5ioAudio.c powers PD_AUDIO, sets
  # mclk_sai1 = 12.288 MHz and the pins; the DSDT publishes \_SB.SAI1 and
  # \_SB.I2C0.ES83 for the woa-rk3576 audio drivers.  Not run on hardware.
  #
  gRK3576TokenSpaceGuid.PcdAnalogAudioPreset|TRUE

  #
  # I2C.  The base file lists the RTC only; this board's devices are:
  #   I2C1 0x23  the RK806 PMIC (pmic@23 under &i2c1 in
  #              rk3576-armsom-cm5.dtsi, the same bus, address and part as
  #              the TaishanPi 3M).  Listed so that I2cDxe sets that bus up
  #              (pins, clock divider) and maps it for runtime;
  #              Rk806I2cPowerOffDxe switches the PMIC off through it when an
  #              OS asks for a shutdown.
  #   I2C2 0x51  the LK8563S RTC (rtc@51 under &i2c2), for
  #              Hym8563RealTimeClockLib; mapped for runtime because Windows
  #              gets its time from it.
  # I2C0 (FUSB302 0x22, ES8388 0x10) is not listed: the firmware reaches the
  # FUSB302 without I2cDxe (Rk3576Fusb302Lib), and the codec is the OS's.
  #
  gRockchipTokenSpaceGuid.PcdI2cSlaveAddresses|{ 0x23, 0x51 }
  gRockchipTokenSpaceGuid.PcdI2cSlaveBuses|{ 0x1, 0x2 }
  gRockchipTokenSpaceGuid.PcdI2cSlaveBusesRuntimeSupport|{ TRUE, TRUE }

  # PSCI SYSTEM_OFF only raises PWR_CTRL1, which the RK806 ignores unless
  # told otherwise; see Rk806I2cPowerOffDxe.  On the CM5 GPIO0_A3 is
  # PMIC_PWR_CTRL1 (ArmSoM-CM5-1V1 schematic p4 and p13), as on the
  # TaishanPi 3M.  Setting the base also offers the NPU setup option (Npu.c
  # sets vdd_npu_s0, dcdc-reg2 under the same pmic@23).
  gRK3576TokenSpaceGuid.PcdRk806I2cBase|0x2AC40000
  gRK3576TokenSpaceGuid.PcdRk806I2cAddress|0x23
  gRK3576TokenSpaceGuid.PcdRk806I2cBus|1

  # "CPU Maximum Frequency" (RK3576Dxe CpuMaxFreq.c).  vdd_cpu_big_s0 is
  # dcdc-reg1 (BUCK1) and vdd_cpu_lit_s0 dcdc-reg3 (BUCK3) under pmic@23 in
  # rk3576-armsom-cm5.dtsi, with 550000/950000 uV limits, the same as the
  # TaishanPi 3M; CpuMaxFreq.c also checks the PMIC's chip ID and the SoC
  # variant in OTP before it raises anything.  Default stays 1608 MHz.  NOT
  # RUN on this board.
  gRK3576TokenSpaceGuid.PcdCpuMaxFreqSupported|TRUE
  gRK3576TokenSpaceGuid.PcdCpuMaxFreqDefault|0

  # Log vdd_gpu_s0 (BUCK5, dcdc-reg5 under the same pmic@23) and the GPU OTP
  # bytes at boot, and hand them to the Windows GPU driver as the GpuRail
  # variable (RK3576Dxe GpuRail.c).
  gRK3576TokenSpaceGuid.PcdGpuRailReport|TRUE

  # "GPU voltage for 702 MHz (775 mV)" (RK3576Dxe GpuRail.c): offered, on
  # by default (the user's decision, 2026-11-28, after 2026-11-25 had it
  # off).  vdd_gpu_s0 is dcdc-reg5
  # (BUCK5) under pmic@23 on &i2c1 in rk3576-armsom-cm5.dtsi, 550000/900000 uV,
  # mali-supply of &gpu; the ArmSoM-CM5-1V1 schematic has the same RK806S-5
  # as the TaishanPi 3M, BUCK5 = VDD_GPU_S0 (p2 power table, p13 VOUT5/FB5),
  # on I2C1_M0 (GPIO0_B2/B3, p4).  On, the firmware raises it from 750 to
  # 775 mV only if the PMIC reads 0x80 0x6A, BUCK5 reads exactly 0x28, the
  # chip is a plain RK3576 and TSHUT is armed, reading every step back;
  # then maliwddm runs 702 MHz.  If any of that does not hold, the rail is
  # left as it is, the reason is logged ("GpuRail: not raising BUCK5: ..."),
  # and maliwddm stays at 594 MHz, as it does with the option off.  The
  # PMIC ID and BUCK5 have NOT been read on this board yet.
  gRK3576TokenSpaceGuid.PcdGpuRail775Supported|TRUE
  gRK3576TokenSpaceGuid.PcdGpuRail775Default|1

################################################################################
[Components.common]
  # ACPI tables (Windows ARM64, FreeBSD, ACPI-capable OS)
  # Installed alongside the DTB; see PcdConfigTableModeDefault (0x3) above.
  # ConfigTableMode is switchable at runtime in the UEFI front-page menu.
  $(PLATFORM_DIRECTORY)/AcpiTables/AcpiTables.inf

  # Board-specific Device Tree (Mainline, compiled from DTS at build time)
  $(PLATFORM_DIRECTORY)/DeviceTree/Mainline.inf

  # Vendor Device Tree (pre-compiled DTB from ArmSoM BSP kernel)
  # NOTE: Obtain rk3576-armsom-cm5-io.dtb from ArmSoM rockchip-kernel
  #   (branch: linux-6.1-stan-rkr6.1) and place at:
  #   devicetree/vendor/rk3576-armsom-cm5-io.dtb
  # Once the DTB is present, uncomment the line below:
  # $(PLATFORM_DIRECTORY)/DeviceTree/Vendor.inf

  # Splash screen logo
  $(VENDOR_DIRECTORY)/Drivers/LogoDxe/LogoDxe.inf

  # RK3576 ACPI platform driver: patches MCFG/IORT and the PCI0/PCI1 _STA
  # from the live ComboPHY mode; runs only when ConfigTableMode has the ACPI bit.
  # Board-level because only the boards with ACPI tables carry it.
  Silicon/Rockchip/RK3576/Drivers/RK3576AcpiPlatformDxe/RK3576AcpiPlatformDxe.inf

  # Power the board off through the RK806 at a shutdown (PcdRk806I2cBase).
  Silicon/Rockchip/RK3576/Drivers/Rk806I2cPowerOffDxe/Rk806I2cPowerOffDxe.inf

  # USB-C DisplayPort for the firmware's own screens (docs/usbc-dp.md)
  Silicon/Rockchip/RK3576/Drivers/UsbcDpDisplayDxe/UsbcDpDisplayDxe.inf

  # RK3576Dxe, FdtPlatformDxe, the PCIe stack and the GMAC stack are common to
  # every RK3576 board and are declared in RK3576Base.dsc.inc.
