# Windows

English | [简体中文](windows.zh-CN.md)

Windows 11 23H2 (build 22631) runs from the eMMC of the ArmSoM CM5-IO and the
JLCLab (LCKFB) TaishanPi 3M, and from NVMe on the Radxa ROCK 4D. Windows 11 24H2 and
later need ARMv8.1 and cannot run on RK3576 (ARMv8.0). Windows 10 22H2 also
runs (CM5-IO, TaishanPi 3M).

## How to install

Windows Setup does not work here (no eMMC driver, no TPM). The image is
applied with DISM by one of:

- the WinPE USB stick from [woa-rockchip](https://github.com/gahingwoo/woa-rockchip),
  following its [install guide](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/INSTALL.md);
- [Maskrom Studio](https://github.com/gahingwoo/maskrom-studio), from the PC
  over USB without a stick: to the eMMC (CM5-IO, TaishanPi 3M) or to NVMe
  (ROCK 4D). On the ROCK 4D it also offers Windows on NVMe with Armbian on an SD card
  (firmware 0.5.0 or later).

The stick needs this firmware written first ([flashing](flash.md)), as a whole
image to the eMMC. Maskrom Studio writes it to the eMMC itself; on the ROCK 4D
write it to the SPI NOR first.

After the install the firmware lists Windows by its version ("Windows 11")
and boots it first ([firmware menus](firmware-menus.md#windows-boot-entry)).

Keep "CPU Idle States" Disabled (the default): with it on, Windows stops at
boot with bugcheck 0x5C ([firmware menus](firmware-menus.md#options-for-operating-systems)).

## Which firmware

| Under Windows | Firmware needed |
|---|---|
| eMMC, SD, Ethernet, USB-A, NVMe (CM5-IO) | 0.4.0 or later. Older images ran the eMMC at 148.5 MHz and could silently corrupt files written under Windows. |
| TaishanPi 3M DSI screen | 0.4.0 or later |
| Touch, Bluetooth, headphone jack, HDMI audio, USB-C (TaishanPi 3M) | [0.5.0](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.5.0) or later |
| Anything on the ROCK 4D | 0.5.0 or later (older releases have no ACPI tables for it) |

## More drivers

- GPU and display: [wddm-mali](https://github.com/gahingwoo/wddm-mali)
  (rotation, brightness, HDMI hot-plug and audio), in the [latest woa-rockchip](https://github.com/gahingwoo/woa-rockchip/releases/latest)
  driver package. Without it the CPU draws the desktop into the firmware's
  framebuffer at one fixed mode.
- NPU: [woa-rockchip-npu](https://github.com/gahingwoo/woa-rockchip-npu), with
  "NPU (experimental)" on in setup. Also in the driver package.
- ROCK 4D Wi-Fi and Bluetooth (USB AIC8800D80): no driver yet.

## The clock

The TaishanPi 3M's RTC holds no valid time, so without a network cable
([firmware clock](firmware-menus.md#clock)) the time is wrong until Windows
syncs it. Set
`HKLM\SYSTEM\CurrentControlSet\Control\TimeZoneInformation\RealTimeIsUniversal`
to 1 (REG_DWORD) so Windows reads the firmware clock as UTC. More in
woa-rockchip's [troubleshooting](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/troubleshooting.md).
