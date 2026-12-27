# Choosing the system at boot

English | [简体中文](choose-system.zh-CN.md)

For a board with two systems: Windows and Armbian (for example a Maskrom
Studio install with both), or two Windows (Windows 10 on the eMMC and
Windows 11 on an NVMe drive). The list needs firmware
[0.6.0](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.0) or later;
Boot Settings, the two extra lines in the list and the Chinese texts need
[0.6.1](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.1). The list
with a Windows installer card or stick left in needs [0.6.3](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.3);
before that, take the installer out to get the list.

## At boot

When the firmware finds two or more systems, it lists them for 5 seconds:

```
Choose the system to start

Windows 10 (eMMC) starts in 5 s

  1  Windows 10 (eMMC)  default
  2  Armbian (NVMe)  via U-Boot

  3  Windows 10 (eMMC)  no graphics driver, once
  4  Setup                                           ›
  5  Connect this board's disks to a computer (USB)  ›
```

- Up/Down and Enter, or the keys 1 to 9, start an entry. So does a tap or a
  click on it; a tap beside the list starts the highlighted one. A key, a
  finger or the mouse stops the countdown.
- An entry with an arrow opens another list or a menu and starts nothing yet
  (`>>` on a serial console).
- "no graphics driver, once" (0.7.0 or later) is for a Windows that hangs
  because of its graphics driver: this start uses the basic display driver of
  Windows, the next one the graphics driver again. With two Windows, the entry
  asks which one. With one Windows and no
  list, set "Windows graphics driver" to "Off, next start only" in RK3576
  Platform Configuration > ACPI / Device Tree.
- Esc (two fingers) opens Setup and the Boot Manager, as on a normal boot.
- The board's name, the firmware's version and a QR code of its web page are
  above the list, on a screen that has the room.
- Do nothing and the default starts.

Choosing here starts that system once. The next boot offers the default
again. With one system there is no list.

## Changing the default

1. Press Esc or F2 during the boot (two fingers on a touchscreen), or
   choose Setup in the list.
2. Open **Boot Settings**. It is the first entry of the front page and of
   Boot Maintenance Manager; RK3576 Platform Configuration > Boot links to
   it too.
3. **Boot Style**: Quick start (the list) or Normal boot (no list).
4. **Default System**: one of the systems in the list. It is the first of
   the boot order, so a new order in **Advanced Boot Options** > Change
   Boot Order changes it too.
5. **OS Selection Timeout**: seconds the list stays up, 1 to 30.
6. Press F10 to save. It applies at the next boot.

Maskrom Studio sets the default and the timeout when it installs Windows
and Armbian together.

## Good to know

- An entry that cannot start says so in one sentence. Press a key to go back
  to the list.
- When the default's drive is not connected, the next Windows that is there
  starts. The default is kept for when the drive is back.
- A system that was replaced on the eMMC or an NVMe drive: its entry is
  deleted at the next boot. Entries of USB drives and SD cards stay, also
  while they are unplugged. Delete one by hand in Setup: Boot Maintenance
  Manager > Advanced Boot Options > Delete Boot Option.
- Armbian (U-Boot) is a choice only while the firmware finds Armbian's
  U-Boot and an Armbian on a connected drive
  ([Armbian (U-Boot)](armbian-boot.md)). Without them the default works as
  Remembered. With no Windows on any drive, it starts when nothing else does.
- The name says on which drive the Armbian is: SD card, eMMC, NVMe or USB.
  Another Linux is called Linux. When the firmware cannot tell the drive, the
  name is Armbian (U-Boot).
- Each drive with an Armbian has its own entry, and it starts the Armbian on
  that drive only. When it is gone, a message says so and the firmware is
  back. Two USB drives share one entry. A default Armbian is remembered by its
  drive; while that is away, no other Armbian starts in its place.
- That needs the boot loader stage (SPL) of the same release. With an older
  one there is one Armbian entry, for the drive that U-Boot looks at first:
  the SD card on the TaishanPi 3M and the CM5-IO.
- A restart that an OS asks for ("restart into", BootNext) goes there
  without the list.
- While a Windows installation runs, there is no list, and a line above the
  boot prompt says so. That is when the board starts a Windows installer (a
  card or stick with `\sources\boot.wim`), or while
  `\EFI\Rockchip\os-setup-pending` is there (Maskrom Studio puts it on the
  Windows ESP until setup is done).
- A Windows installer that is only left in the slot is one more entry of the
  list, "Windows installer (SD)". Take it out when you are done: as long as
  it is in, Armbian is not started as the default.
- Variables, for tools: [settings reference](settings.md).
