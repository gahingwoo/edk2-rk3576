# Troubleshooting

English | [简体中文](troubleshooting.zh-CN.md)

To report a problem, save a [debug report](firmware-menus.md#debug-report)
and attach it to an [issue](https://github.com/gahingwoo/edk2-rk3576/issues).

| Problem | Fix |
|---|---|
| No MaskROM device (`2207:350e`) | JLCLab (LCKFB) TaishanPi 3M: use the USB-C port marked `OTG+DP`. With firmware 0.6.3 or later hold RECOVERY, connect the power and count to three; without it short the `MSK` pads instead. ROCK 4D: USB-A to USB-A cable on the upper USB 3.0 port (USB-C has no data lines). CM5-IO: the USB-C port, nothing else plugged in. Use Linux or macOS; Windows can write only [some things](flash.md#put-the-board-in-maskrom) for now. |
| Windows: Maskrom Studio says the board is on the WinUSB driver, or has no driver | The app needs Rockchip's own driver. [Remove WinUSB and install DriverAssistant](flash.md#put-the-board-in-maskrom). |
| `Opening loader failed` | `db` was given `binaries/rk3576_ddr.bin`. Use [`rk3576_spl_loader.bin`](https://flash.gahingwoo.com/rk3576_spl_loader.bin). |
| `Write LBA failed` right after `db` | Wait a few seconds and write again. |
| Old firmware still boots after a write | The write did not reach 100%. Write again before `rd`. |
| CM5-IO ignores the SD card | The BootROM tries the eMMC first; the card is used only when the eMMC has no bootloader. The TaishanPi 3M never boots an SD card alone ([flashing](flash.md#jlclab-lckfb-taishanpi-3m)). |
| Settings lost after an update | The write covered sector <!-- generated:nvdata-sector -->43648<!-- /generated -->, where the settings are. Use "keep the partitions" or the `dd` range in [flashing](flash.md#updating-the-firmware-and-keeping-everything-else). |
| Boot entries made in Linux or Windows gone after a reboot | On eMMC, turn on "Save OS Variable Changes to eMMC" ([firmware menus](firmware-menus.md#boot-entries-written-by-an-os)). Reset All Settings also removes hand-made entries. |
| Wrong clock | No board keeps time across a power-off. Connect a network cable (NTP at boot) and let the OS sync. |
| TaishanPi 3M screen: backlight only, touch works | The DSI ribbon is loose. Power off and re-seat it. |
| Ventoy stick does not boot WinPE | Ventoy's UDF driver hits a synchronous exception on this firmware. Write the WinPE image directly. |
| Windows 11 24H2 does not start | RK3576 is ARMv8.0; 24H2 needs ARMv8.1. Use 23H2. |
| Windows setup or desktop stays white or black | The graphics driver hangs. Restart and choose "no graphics driver, once" in the [list of systems](choose-system.md#at-boot) (firmware 0.7.0 or later), finish the setup, then install driver package 0.8.3 or later: [the steps](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/troubleshooting.md#white-page-in-the-first-setup). |
| Windows shows a blue recovery screen | [What to do](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/troubleshooting.md#blue-recovery-screen). |
| How do I update the Windows drivers | `install.cmd /online <board>` from the new driver package: [updating the drivers](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/INSTALL.md#updating-the-drivers). |
| How do I update the firmware without losing Windows, Armbian or the settings | [Updating the firmware and keeping everything else](flash.md#updating-the-firmware-and-keeping-everything-else). |
| Windows and Armbian on one board | Install both; the firmware lists them at power on: [choosing the system](choose-system.md). |
| Reading or writing the board's disk from a PC | TaishanPi 3M: [USB disk mode](dev/usb-disk-mode.md). |
| Black screen with a keyboard icon after plugging HDMI in during the start | Update the firmware to 0.6.3 or later. |
| Windows stops at boot with bugcheck 0x5C | Set "CPU Idle States" to Disabled (the default) in setup. |
| ROCK 4D, Windows: Ethernet link up, no DHCP address | Update the firmware to 0.5.0 or later (it sets the RTL8211F RGMII delays). |

## Recovery

MaskROM is in the BootROM and nothing here writes it, so a board can always
be put back into MaskROM and written again
([how, for each board](flash.md#put-the-board-in-maskrom)).
