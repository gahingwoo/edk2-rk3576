# Firmware menus and features

English | [简体中文](firmware-menus.zh-CN.md)

All three boards unless a board is named. Serial console: 1500000 8N1.

The platform settings are on the front page: RK3576 Platform Configuration
(under Device Manager before 2026-11-27).

| Key | When | Does |
|---|---|---|
| F4 | boot countdown | reset into MaskROM |
| Power key (CM5-IO, ROCK 4D) | anywhere, held for 1 second | power off; in USB disk mode it asks first |
| F9 | boot countdown | Reset All Settings |
| RECOVERY key, TaishanPi 3M | hold it, connect the power, count to three (0.6.3 or later) | MaskROM |
| Ctrl+Alt+F12 (F12 on serial) | anywhere | screenshot |
| Ctrl+Alt+F11 (F11 on serial) | anywhere | debug report |

## Language

Simplified Chinese can be chosen on the front page. Chinese text reaches the
serial console as UTF-8.

## Screenshots

Ctrl+Alt+F12, F12 on the serial console, or the camera key of the on-screen
keyboard. Saved as `\uefi-screenshots\YYYYMMDD-HHMMSS.png` (`shot-NNNN.png`
without a set clock) on a FAT medium. "Save Screenshots To" in the platform
setup picks Automatic (USB stick, then SD card, then the ESP) or one of them.
A square flashes in the top left corner: green saved, yellow nowhere to
write, red failed. The serial log has the path.

## Debug report

Device Manager > Debug Report, or Ctrl+Alt+F11. It writes
`\uefi-debug\YYYYMMDD-HHMMSS\` to the same place as screenshots: this boot's
firmware log, a summary (firmware, board, boot options, display, PCI, USB,
storage, memory map), the ACPI tables, the device tree and, from Device
Manager, a screenshot of every setup page (do not touch anything while it
runs). Attach the folder to an
[issue](https://github.com/gahingwoo/edk2-rk3576/issues).

## Reset All Settings

On the front page, or F9 during the boot countdown. It erases the whole UEFI
variable store (setup settings, language, boot options and order, timeout,
Secure Boot keys) and nothing else. Answer Yes to the warning; the board
restarts as on its first boot. Add back boot options you made by hand, for
example with `bcfg boot add` in the UEFI Shell.

## Clock

No board keeps time across a power-off. With a network cable in, the
firmware sets the clock (UTC) from NTP at every boot ("Network Time Sync",
on by default). It tries the DHCP server's NTP servers, then pool.ntp.org and
time.cloudflare.com, then fixed Cloudflare and Google addresses. It runs in
the background, never delays the boot, and gives up 10 s after getting an
address (30 s without one). The serial log lines `NetworkTimeSync:` and
`NetworkTimeSync: stage:` show the result. The About page shows the date
and time each time it is opened, with "set from the network", "from the
RTC" or "not set".

## Boot entries written by an OS

On SPI NOR (ROCK 4D) entries written by `efibootmgr` or `bcdboot` are saved
at once. On eMMC (CM5-IO, JLCLab (LCKFB) TaishanPi 3M) they are lost at the next reset,
except BootNext, unless "Save OS Variable Changes to eMMC" (experimental,
off by default) is on; then the firmware writes them when the OS restarts
or shuts down. Tested on the TaishanPi 3M only.

## Windows boot entry

Each boot the firmware looks for Windows on every EFI System Partition. If
no boot entry starts it, it adds one named after the Windows version
("Windows 11"), read from that partition's BCD store, and puts it first in
the boot order. An entry called "Windows Boot Manager" is renamed the same
way. With two Windows disks the name gets the disk: "Windows 11 (NVMe)".
Several entries for the same Windows are merged into one; an entry deleted
by hand comes back at the end. The serial log lines
`PlatformSyncWindowsBootOptions:` show what was found and done.

## Default boot entry

Each Windows puts itself first in the boot order when it runs, so without
help the last one used would always boot next. The firmware keeps one
entry first at every boot: "Default System" in **Boot Settings** (first on
the front page and in Boot Maintenance Manager, linked from RK3576
Platform Configuration > Boot). It lists the systems; the one chosen is
put first. Moving an entry to the top in Boot Maintenance Manager >
Advanced Boot Options > Change Boot Order (or with `bcfg` in the UEFI
Shell) makes it the default too. Armbian (U-Boot) as the default works
while the entry is listed.

"Boot Style" in the same page: Quick start lists the systems at boot for
"OS Selection Timeout" seconds (default 3) when there are two or more;
Normal boot does not: see [choosing the system at boot](choose-system.md). The boot menu and an OS's
"restart into" (BootNext) still boot once. The
serial log lines `PlatformApplyDefaultBootEntry:` and
`PlatformWatchDefaultBootEntry:` show the choice.

## Display

- Display setup page: "Display Mode", "Output Priority", "Force Output",
  "Duplicate Output", "HDMI Signaling".
- "Screen Rotation" rotates the menus, the UEFI Shell and the touch test,
  not the OS.
- "Screen Brightness (%)": TaishanPi 3M DSI backlight, 10 to 100%.
- "Force UEFI GOP Display" (ACPI / Device Tree page): whether Linux keeps
  the firmware's picture or drives the display itself ([Linux](linux.md)).

## On-screen keyboard, mouse and touch

- TaishanPi 3M DSI screen: the keyboard key in the top right corner opens
  the on-screen keyboard; Hide closes it. It works in setup, the UEFI Shell,
  GRUB and the Windows boot manager.
- Any board with a USB mouse: the keyboard and a cursor appear; wheel is
  Up/Down, left click Enter, right click (off the keyboard) Esc.
  Experimental.
- Touch (TaishanPi 3M): drag moves the highlight, tap is Enter, two fingers
  or a long press is Esc. "Touch Test" in the boot manager shows touches.

## Power off

"Shut Down" on the front page, `reset -s` in the UEFI Shell, or a Windows
shutdown. On the TaishanPi 3M and the ROCK 4D the firmware switches the RK806 PMIC off over
I2C1, and arms it for the PSCI call Windows makes.

## Options for operating systems

What each option on the setup pages does, its default and when to change it:
[settings guide](settings-guide.md). The variables behind them:
[settings reference](settings.md).

On the first boot with a screen the firmware asks once for "CPU Maximum
Frequency" (10 s timeout, kept in the variable `CpuMaxFreqAsked`) and
restarts if the answer changes it.
