# USB disk mode

English | [简体中文](usb-disk-mode.zh-CN.md)

The board shows its eMMC, NVMe drive or SD card to a PC as an ordinary USB
disk. Write or copy an OS image with any imaging tool, on Windows (Arm
included), macOS or Linux. The PC needs no driver. It never starts by itself.

**Not in the released firmware:** the mode waits for a USB ID of its own.
Build it with `scripts/build.sh <board> --usb-disk`, for your own boards only.
Not run on a board yet.

| Board | Port | Cable |
|---|---|---|
| JLCLab (LCKFB) TaishanPi 3M | USB-C marked `OTG+DP` | USB-C to the PC |
| ArmSoM CM5-IO | USB-C | USB-C to the PC |
| Radxa ROCK 4D | upper USB-A | USB-A to USB-A |

All three ports have USB 3 wires. With a USB 2 cable or PC, or when USB 3
does not work, the board uses USB 2 by itself. The page says which.

## Use it

1. At power on, take the last entry of the list of systems, **Connect this
   board's disks to a computer (USB)**. With one system there is no list: press
   **F3** during the logo countdown. Device Manager > USB Disk Mode is the same.
   Then Choose the Storage.
2. Look at the size and the partitions: is it the right storage?
3. **Start, Read Only** to make a copy, **Start, the PC Can Write** to write
   an image.
4. Connect the PC, and use the tool of your choice.
5. **Eject the disk on the PC.** The board then restarts by itself.

Esc twice (on the touch screen: press and hold, twice) stops it without an
eject. 2 changes to USB 2.

## Before you write

- The PC can erase everything on the storage: systems, files, the firmware
  and the UEFI settings, if they are on it. The page says whether they are.
- The board starts from its eMMC (TaishanPi 3M, CM5-IO) or SPI flash
  (ROCK 4D). An image without this board's boot loader, written over the
  firmware, leaves a board that does not start; MaskROM still works
  ([flash.md](../flash.md)).
- The firmware saves its settings before the mode starts and writes nothing
  to that storage until the restart. What the PC wrote is what stays.
- If the cable comes out during a write, what had arrived is on the storage
  and the rest is not. Plug it in again and write the image again.

## Speed

USB 2 gives at most about 40 MB/s. At USB 3 the storage is the limit, not
the cable: UEFI asks the storage for one piece at a time and waits for it.
The firmware runs the eMMC at 52 MHz, at most about 50 MB/s, so USB 3 gains
little there. An NVMe drive gains the most.

## For developers

The SCSI, USB and page code is `UsbDiskModeDxe` in
[edk2-extras](https://github.com/gahingwoo/edk2-extras), a submodule used here
for this one driver. This repository has the glue: `UsbDevicePort.c` next to
`UsbHcd.c` (port, PHY, device mode), `UsbDevicePortPrepare` and
`UsbDevicePortAttached` in the board libraries (VBUS, CC lines), and the
hand-over of the variable store in `RkFvbDxe.c`. `PcdUsbDevicePortConnector`
0 removes the menu entry.

Serial log lines start with `UsbDiskMode:`, `Dwc3Device:` and
`UsbDevicePort:`.
