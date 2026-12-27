# ACPI

English | [简体中文](acpi.zh-CN.md)

What the firmware describes to an ACPI OS (Windows) on each board, and which
build setting or setup option decides it.

## Table mode per board

| Board | Default (`PcdConfigTableModeDefault`) | ACPI tables |
|---|---|---|
| ROCK 4D | ACPI + device tree | `Platform/Radxa/ROCK4D/AcpiTables/` |
| CM5-IO | ACPI + device tree | `Platform/ArmSoM/CM5IO/AcpiTables/` |
| JLCLab (LCKFB) TaishanPi 3M | ACPI + device tree | `Platform/LCKFB/TaishanPi3M/AcpiTables/` |

"Config Table Mode" in setup switches between ACPI + device tree, ACPI only
and device tree only where ACPI is built. The SoC tables (MADT, GTDT, PPTT,
MCFG, SPCR, DBG2, FADT) are shared and identical on all three boards. Each
board's DSDT includes the SoC device files from
`Silicon/Rockchip/RK3576/AcpiTables/` and notes the device tree line each
board value comes from.

## Devices

C = CM5-IO, R = ROCK 4D, T = TaishanPi 3M. "Option" means a setup option, off by default
unless noted.

| Device | `_HID` | On | Decided by |
|---|---|---|---|
| eMMC | `RKCP0D40` | C T | always |
| SD card | `RKCPFE2C` | C R T | always |
| GPIO, 5 banks | `RKCP3002` | C R T | always |
| I2C | `RKCP3001` | C R T | always |
| SPI | `RKCP3003` | C R T | always |
| DMA (PL330), 3 | `ARMH0330` | C R T | always |
| Ethernet (GMAC0) | `RKCP6543` | C R T | always |
| USB-C (XHC0, DRD0) | `PNP0D10` | C R T | always; on T, VBUS only for a sink attached at boot |
| USB-A (XHC1, DRD1) | `PNP0D10` | C R T | always |
| XHC2, SATA | | C | CM5-IO only |
| EEPROM BL24C16F (`\_SB.I2C6.EEP0`) | `RKCP2416`, `_CID` `PRP0001` | R | board DSDT; read only, for rkeeprom |
| PCIe | | C R T | on T and R, hidden when the link does not train in UEFI (on T usual with a USB modem) |
| GPU (Mali-G52) | `RKCP7402` | C R T | always; firmware powers `PD_GPU`. "Windows graphics driver" off: `_STA` 0 for Windows, at ExitBootServices, with `DSP0` |
| Display (VOP2) | `RKCP7403` | C R T | always; monitor EDID in `\_SB.GPU0.EDID` and on the GOP handle |
| HDMI audio (SAI6) | `RKCP3004` | C R T | `PcdHdmiAudioPreset` (TRUE on all three) |
| ES8388 codec, SAI1 | `RKCP8388`, `RKCP3004` | R T | `PcdAnalogAudioPreset` |
| Touch GT9271 (`\_SB.I2C0.TCH0`) | `RKCP9271` | T | when the screen answers at boot |
| Bluetooth BCM4345C5 (`\_SB.BTH0`) | `RKCP4345` | T | board DSDT |
| RTC HYM8563 | `HYMB0001` | C R T | board DSDT |
| PMIC RK806 (`\_SB.I2C1.PMC0`) | `RKCP0806`, `_CID` `PRP0001` | C R T | board DSDT; no Windows driver (woa-rockchip `drivers/null` names it) |
| Pin controller (`\_SB.PINC`) | `RKCP3005`, `_CID` `PRP0001` | C R T | always; no Windows driver |
| UART2 (`\_SB.UAR2`) | `HISI0031` | C R | board DSDT (no T pin option reaches a connector) |
| Thermal zones (TSADC) | | C R T | always; an untrusted reading shows as 100.0 C |
| Fan (`PNP0C0B`, `Fan.asl`) | | C R T | option "Fan Mode" (not Always on) |
| CPU idle states (SSDT `RKLPI`) | | C R T | option "CPU Idle States" |
| NPU (`Npu.asl`) | `RKCP3576` | R T | option "NPU (experimental)"; needs `PcdRk806I2cBase` |
| 40-pin UARTs (SSDT `RKUART40`) | `RKCP3006`, `_CID` `PRP0001` | R T | option "40-pin UART (experimental)" with `PcdPin40Supported`; `SerCx-FriendlyName` gives COM ports for rk3xuart |
| RhProxy (SSDT `RKRHPX`, `\_SB.RHPX`) | `MSFT8000` | R T | option "40-pin GPIO/I2C/SPI for apps", same boards |
| FACS (`Facs.aslc`), read by Windows to hibernate | | C R T | option "Hibernation (experimental)" |
| Hardware watchdog (WDAT) | | C R T | option "Hardware watchdog (experimental)", see below |
| Power button (SSDT `RKPWRKEY`, `\_SB.I2C1.PWRK`) | `RKCP806B` | R | option "Power button (experimental)"; needs `PcdAcpiPwrKeySupported` (ROCK 4D SW1, CM5-IO SW4) and `PcdRk806I2cBase`; only the ROCK 4D sets both on `main`. For rk806pwrkey |
| LEDs (SSDT `RKLED`, `\_SB.LEDS`) | `RKCP1ED0` | R T | option "Board LEDs (experimental)" with `PcdAcpiLedsSupported`; for rkled |
| SARADC and keys (SSDT `RKSARADC`, `\_SB.ADC0`) | `RKCP0ADC` | R T | option "ADC keys (experimental)" with `PcdAcpiSaradcSupported` (on by default on T); always in R's DSDT. Off, the SARADC clock is not set either. T's Recovery key reports HID System Power Down (`0x00010081`), Windows' power button. For rk3xsaradc |
| Video encoder (SSDT `RKVENC`, `\_SB.VENC`) | `RKCP0510` | T | option "Video encoder (experimental)", on by default. `_STA` powers PD_VI and PD_VEPU0 |
| USB-C port chip (SSDT `RKUSBC`, `\_SB.I2C2.PDC0`) | `RKCP7302` | T | option "USB-C port driver (experimental)", off by default. On, the runtime time services use the virtual clock: the RTC is on the same I2C bus |
| USB-C port with DisplayPort (SSDT `RKUSBCDP`, `PDC0` on `I2C2` (T), `I2C0` (C)) | `RKCP7302` | C T | option "USB-C DisplayPort (experimental)", instead of `RKUSBC` ([usbc-dp.md](../usbc-dp.md)). On T the runtime time services use the virtual clock then |

Rule for optional SSDTs: refer (`External`) only to objects in the DSDT,
never to a device in another optional SSDT. SSDTs are installed in FV order,
so such an object may not exist yet when Windows loads the table (Windows did
not boot with an RhProxy SSDT that did this). When one table must know
whether another is installed, RK3576AcpiPlatformDxe patches a `Name` in it at
install time, as with `\_SB.RHPX.UAON`.

## Hardware watchdog

The WDAT describes WDT_NS (`0x2ACE0000`), the DesignWare watchdog TF-A leaves
to the normal world. Windows asks for 5 minutes, longer than the block can
count, so the table declares 1 s counts up to 600 and the firmware always
programs the longest period: 2^31 cycles of 24 MHz, twice (interrupt, then
reset), about 179 s. Register details: `Wdat.aslc` and
`RK3576AcpiPlatformDxe/Watchdog.c`. The serial log says "last reset WAS the
watchdog" when the CRU kept its record of a watchdog reset, and "last reset
cause unknown" otherwise: the record does not survive a PMIC power cycle,
and on the TaishanPi 3M a watchdog reset is one (2026-11-26).

Board test:

1. Option on, Windows idle and then loaded for an hour: no reset.
2. Hang Windows with woa-rockchip `tools/wdthang`: reset within about
   3 minutes, no ResetSystem in the log before it. The next boot logs
   "last reset WAS the watchdog" or, where the PMIC power-cycles the chip
   (TaishanPi 3M), "last reset cause unknown".
3. Option off, same hang: the board stays hung.

## Sleep states and unexplained resets

The FADT does not set LOW_POWER_S0_IDLE_CAPABLE, so Windows has no Modern
Standby (AoAc = 0) and no S1-S3: the sleep timeout does nothing and an idle
screen only turns the display off. Reasons are in `Fadt.aslc`.

When a board resets on its own, read the first `Rk806PowerOff: last power
event` line of the next boot on serial.
Compare its ON_SOURCE/OFF_SOURCE with a known Restart, a power-button
shutdown, a watchdog reset (`tools/wdthang`) and a power cut: the bits are
not documented. `Rk3576Tsadc: CRU_GLBRST_ST_NCLR` on the same boot shows a
thermal (TSHUT) reset when the chip kept its record.

## Variables for OS drivers

| Variable | Set by | Read by |
|---|---|---|
| `GpuRail` (volatile) | `GpuRail.c`: BUCK5 voltage, GPU OTP bytes | wddm-mali, to allow 702 MHz |
| `RkPowerEvent` (volatile, GUID `6954c8b6-778f-4603-aeea-ccaf87d97db0`) | `Rk806I2cPowerOffDxe`: RK806 ON/OFF_SOURCE, SYS_STS, INT_STS0/1 and CRU_GLBRST_ST_NCLR as found at power-up, 24 bytes | UEFI Shell `dmpstore RkPowerEvent` |
| `AcpiNpu` | the setup option, or `setvar AcpiNpu -guid 8b4f2e3d-ac5e-4f9b-c2d6-3e7e9f1b4d8c -bs -rt -nv =01` in the UEFI Shell | the firmware at the next boot |
| `AcpiGpu` | the setup option "Windows graphics driver": 0 off, 1 on, 2 off for the next start | `RK3576AcpiPlatformDxe`, at ReadyToBoot (2 becomes 1) and ExitBootServices |

## Where to look

- DSDTs: `Platform/<vendor>/<board>/AcpiTables/Dsdt.asl`.
- SoC devices: `Silicon/Rockchip/RK3576/AcpiTables/*.asl`.
- Setup options and defaults: `Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/`
  (`RK3576DxeHii.vfr`, `ConfigTable.c`) and `Silicon/Rockchip/RK3576/RK3576.dec`.
- `acpiview` in the UEFI Shell dumps and checks the installed tables.
