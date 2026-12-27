# Starting Armbian once: "Armbian (U-Boot)"

English | [简体中文](armbian-boot.zh-CN.md)

For people who run this UEFI firmware, often with Windows, and want Armbian
on the same board. For developers: [design note](ARMBIAN-CHAINLOAD.md).

## What it does

A normal boot starts the UEFI firmware, which then starts Windows or
whatever comes first in the boot order. The boot manager has one more
entry, **Armbian (U-Boot)**. Choose it and the board restarts into
Armbian's own U-Boot, which starts Armbian with its own kernel and device
tree. The UEFI firmware does not run on that boot.

```
Normal boot:      BootROM -> SPL -> TF-A -> EDK2 (BL33) -> Windows / Linux
Choose the entry: EDK2 records a one-shot request -> reset
Next boot:        BootROM -> SPL (reads the request, erases it) -> Armbian's TF-A -> Armbian's U-Boot -> Armbian
```

It works once. The next reboot, power cycle or crash starts the UEFI
firmware again, unless Armbian is the default boot entry
([choosing the system at boot](choose-system.md)). The entry is only listed when the firmware finds an Armbian
U-Boot it can start, and an Armbian on a connected drive.

When that U-Boot is on the SD card, the entry is named after the card,
with the system on it when the card says which, for example
**SD card U-Boot (Armbian 26.11.0 resolute)**. Elsewhere it is
**Armbian (U-Boot)**. With an Armbian on more than one drive there is an entry
for each, for example **Armbian (U-Boot, eMMC)**.

## What you need

| Board | Firmware | Where Armbian can be | Tested |
|---|---|---|---|
| JLCLab (LCKFB) TaishanPi 3M | [0.5.0](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.5.0) or later, on the eMMC | SD card, a partition of the eMMC next to Windows, or a USB disk | SD card and eMMC partition: yes, on one board each |
| ArmSoM CM5-IO | 0.5.0 or later | SD card, firmware on the eMMC | SD card: yes, on one board |
| Radxa ROCK 4D | 0.5.0 or later | SD card only | SD card: yes, on one board |

You need an Armbian image made for your board. It has to use Armbian's
mainline U-Boot. On the TaishanPi 3M, Armbian edge and vendor were tested. Images with
Rockchip's vendor U-Boot, such as the board maker's own Debian or Ubuntu,
are not supported. On the CM5-IO, use an edge image.

To get the firmware onto a TaishanPi 3M that already has Windows, use
[Updating the firmware and keeping everything else](flash.md#updating-the-firmware-and-keeping-everything-else)
with the latest release. It keeps Windows and your settings, and it also
writes the new boot loader stage the entry needs.

Where Armbian goes on the TaishanPi 3M:

- **SD card.** Write the Armbian image to the card with any image writer
  and put the card in before you power on. The BootROM never boots an SD
  card by itself; the firmware on the eMMC starts it through the entry.
- **eMMC partition next to Windows.** In Maskrom Studio's Advanced mode,
  tick "Also install Armbian on the eMMC" when you install Windows. Do not
  also keep an SD card with the same Armbian image in the board.
- **USB disk** on a USB-A port (USB-C does not work in U-Boot). Each time
  you choose the entry, the firmware copies Armbian's U-Boot from the disk
  to a spare area of the eMMC.

## How to use it

1. Power on. During the countdown, press Esc or F2. On the touchscreen,
   touch with two fingers.
2. Open **Boot Manager**.
3. Choose **Armbian (U-Boot)**. The screen says what it found, then
   "Request written. Restarting". The board restarts into Armbian.

The menus can be switched to Simplified Chinese with "Select Language" on
the front page. The entry keeps its name, and the messages it prints stay
in English.

## Going back to UEFI and Windows

Reboot or power off from Armbian. The next boot is the UEFI firmware.

On the TaishanPi 3M you cannot choose Armbian from Windows' restart
options, because the board loses that choice during the restart. Use the
boot manager.

## Keep the firmware safe

Do not run `armbian-install`, and do not use the boot loader update in
`armbian-config`. They can write Armbian's U-Boot over the firmware on the
eMMC. Getting the firmware back then needs MaskROM ([flashing](flash.md)).

## Troubleshooting

**The entry is not in the boot manager.**

- The firmware is older than 0.5.0.
- No connected drive has an Armbian any more, for example after Windows was
  written over it.
- The SD card or USB disk went in after power-on. The firmware looks once
  per boot. Reboot.
- The card or disk has no Armbian U-Boot, for example an image with a
  different U-Boot, or a card that got only a copy of Armbian's partition.
- The image is for another SoC (RK3588, RK3566). Use one for your board.
- Armbian was installed by hand into an eMMC partition. The firmware does
  not search file systems at boot. Maskrom Studio's install puts Armbian's
  U-Boot where the firmware finds it.

**Choosing it prints an error.** The message says why. Press a key to go
back to the menu.

**The screen is black after choosing it.** This is normal for a while. On
the TaishanPi 3M, Armbian's U-Boot does not use the screen. The picture
comes when Armbian's kernel starts its display driver. If nothing shows
after a few minutes, a serial console at 1500000 8N1 shows how far it got;
lines starting with `ArmbianOnce/1` come from the boot loader. A power
cycle brings back the UEFI firmware.

**Armbian starts but there is no picture.** On this path Armbian drives the
display with its own device tree and settings. The firmware's display
options do not apply. HDMI was tested. On the TaishanPi 3M, Armbian turns
on its DSI screen setting the first time it sees the screen and then
restarts. That restart lands in UEFI, so choose Armbian (U-Boot) again.

**I want Armbian to start by default.** Set "Default System" to Armbian
(U-Boot) in Boot Settings ([choosing the system at boot](choose-system.md)).
It works while the entry is listed.

**"No system to start on the SD card. Going back to the UEFI firmware."**
Armbian's U-Boot found no Armbian on the drive you chose. The board restarts
after 5 seconds.
