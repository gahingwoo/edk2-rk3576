# Choosing the system at boot

English | [简体中文](choose-system.zh-CN.md)

For a board with two systems: Windows and Armbian (for example a Maskrom
Studio install with both), or two Windows (Windows 10 on the eMMC and
Windows 11 on an NVMe drive). Needs firmware
[0.6.0](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.0) or later.

## At boot

When the firmware finds two or more systems, it lists them for 3 seconds:

```
Choose the system to start

  > 1. Windows 10 (eMMC)          (default)
    2. Armbian (U-Boot)
```

- Up/Down (drag on a touchscreen) and Enter (tap) start a system. The keys
  1 to 9 start that one directly. Any key stops the countdown.
- Esc (two fingers) opens Setup and the Boot Manager, as on a normal boot.
- Do nothing and the default starts.

Choosing here starts that system once. The next boot offers the default
again. With one system there is no list.

## Changing the default

1. Press Esc or F2 during the boot (two fingers on a touchscreen).
2. Open **RK3576 Platform Configuration**, **Boot**.
3. **Default Boot Entry**: Remembered (the entry you moved to the top of
   the boot order; until then the Windows that was first in the boot order
   when this firmware first started), a Windows by disk
   (eMMC, NVMe, SD card, USB), or **Armbian (U-Boot)**.
4. **OS Selection Timeout**: seconds the list stays up, 0 to 30. 0 turns
   the list off; the default then starts after the usual countdown.
5. Press F10 to save. It applies at the next boot.

Maskrom Studio sets both when it installs Windows and Armbian together.

## Good to know

- Armbian (U-Boot) is a choice only while the firmware finds Armbian's
  U-Boot ([Armbian (U-Boot)](armbian-boot.md)). Without it the default
  works as Remembered.
- One Armbian at a time: with Armbian on both the SD card and the eMMC there
  is still one Armbian (U-Boot) entry, and the SD card's U-Boot is used. Its
  U-Boot usually starts the SD card's system too. Take the card out to start
  the Armbian on the eMMC.
- A restart that an OS asks for ("restart into", BootNext) goes there
  without the list.
- While a Windows installation runs, there is no list and Armbian is not
  started as the default, so Windows setup can finish. The firmware sees
  that from a FAT volume holding `\sources\boot.wim` (a Windows installer
  or WinPE, also a USB stick left in) or `\EFI\Rockchip\os-setup-pending`
  (Maskrom Studio puts it on the Windows ESP until setup is done).
- Variables, for tools: [settings reference](settings.md).
