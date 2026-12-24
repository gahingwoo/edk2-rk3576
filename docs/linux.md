# Linux

English | [简体中文](linux.zh-CN.md)

Linux boots through the firmware as on a PC: from a USB stick, NVMe or the
eMMC, through GRUB, with the firmware's device tree. Nothing has to be put on
the ESP.

## Radxa ROCK 4D and ArmSoM CM5-IO

Fedora (44 on the ROCK 4D, 45 on the CM5-IO) installs from a Fedora ARM64
USB stick to NVMe. On the CM5-IO GNOME runs on the Mali-G52 through Panfrost.

1. Write the firmware ([flashing](flash.md)).
2. Boot the Fedora installer stick from the boot manager.
3. Install to the NVMe disk.

## Ubuntu

Ubuntu needs a kernel with RK3576 support: mainline 6.13 for the SoC, 6.15
for the ROCK 4D. Use Ubuntu 25.10 or later (26.04 LTS). The 24.04 GA kernel
(6.8) has no RK3576 support; a 24.04 HWE kernel must be 6.15 or newer.

Since 25.10 Ubuntu starts the kernel through stubble, which replaces the
firmware's device tree with Ubuntu's DTB for the board. Firmware up to 0.6.2
does not fix that tree up, and Ubuntu stops at the splash screen. Until your
board runs a firmware with the fix, keep the firmware's tree:

1. In GRUB, press `e` on the entry.
2. On the `linux` line, add `stubble.dtb_override=false` before `---`.
3. Press Ctrl-X.

After installing, add the same option to `GRUB_CMDLINE_LINUX_DEFAULT` in
`/etc/default/grub` and run `sudo update-grub`.

## JLCLab (LCKFB) TaishanPi 3M

Run with Armbian edge (Linux 7.3.4, GNOME) in a 6 GB eMMC partition next to
Windows, started through GRUB. The firmware's device tree adds to the
mainline board file: the ES8388 headphone codec, the GT9271 touchscreen, the
PWM backlight, the DSI screen (when attached), mini-PCIe power for an EC20
modem, and the GPU (disabled). Checked: headphones (ALSA), touch, backlight
(needs Armbian's RK3576 PWM driver), USB-A, Ethernet, the EC20.

### The screen: two ways

"Force UEFI GOP Display" on the ACPI / Device Tree page:

- **Off: Linux drives the screen.** The firmware stops its picture at
  ExitBootServices and the kernel's VOP2 and DSI drivers take over. Needs a
  kernel with a driver for the panel (Armbian's rocknix generic DSI driver;
  mainline has none). GNOME rotates the screen and touch to landscape. The
  screen is dark until that driver starts.
- **On: Linux keeps the firmware's picture** (simpledrm or efifb), a fixed
  800x1280 portrait mode drawn by the CPU. For landscape, add a udev rule
  with `LIBINPUT_CALIBRATION_MATRIX` `0 -1 1 1 0 0` for the touchscreen and
  rotate the output `left`. HDMI and HDMI audio do not work in this mode.

### Limits

- The GPU is disabled in the firmware's device tree: with it enabled,
  panfrost probes and the kernel panics with an SError when a GPU job times
  out. Cause unknown.
- Armbian's screen service and the ES8388 sound profile work under UEFI in
  current Armbian images: the service does nothing on a UEFI boot, and the
  profile is found whatever the card's long name
  ([armbian/build#11486](https://github.com/armbian/build/pull/11486)).
- The results above are from the DSI screen. For HDMI start Armbian through
  its own U-Boot ([Armbian (U-Boot)](armbian-boot.md)).
- USB-C did not enumerate a disk (the kernel's tcpm takes the port); USB-A
  works.
- An installer does not know that Windows shares the eMMC. The install above
  was written by hand into a partition Windows made room for.
- `rtc-hym8563: no valid clock/calendar values` is expected; the clock comes
  from the network.

Armbian's own images for the TaishanPi 3M and the CM5-IO boot with U-Boot,
not with this firmware.
