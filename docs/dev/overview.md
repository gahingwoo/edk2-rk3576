# Overview

The map of this repository. The reasons behind it are in
[architecture](architecture.md).

```
 BootROM            in the chip, never changes; MaskROM is its USB mode
   v
 SPL                U-Boot's first stage: sets up the RAM        uboot/, binaries/
   v
 BL31               Arm's secure firmware: starts CPU cores      binaries/bl31.elf
   v
 EDK2               this repository: menus, drivers, boot manager
   |
   +-- hands Windows ACPI tables     Silicon/.../AcpiTables, Platform/.../AcpiTables
   +-- hands Linux a device tree     devicetree/, FdtPlatformDxe
   v
 Windows or Linux
```

| Folder | What it is |
| --- | --- |
| `Platform` | one folder per board: what differs between boards |
| `Silicon/Rockchip/RK3576` | everything the chip decides: memory map, clocks, ACPI, setup menu |
| `Silicon/Rockchip` | drivers for blocks that other Rockchip chips have too |
| `boards` | one small file per board, read by the scripts |
| `patches` | our changes to EDK2 itself, applied by `setup-host.sh` |
| `scripts` | set up, build, package, test |
| `third_party` | EDK2 and other trees, fetched; do not edit them here |

## How a board is put together

`boards/tspi3m.conf` names a `.dsc` file. The `.dsc` lists the drivers and
sets the defaults (the `Pcd` lines), and includes
`Silicon/Rockchip/RK3576/RK3576Base.dsc.inc` for all that the boards share.
The `.fdf` files say what goes into the image. A driver is one folder with an
`.inf` that lists its files.

A setting goes the same way every time: a question in a `.vfr` form, its text
in the `.uni`, a UEFI variable, and a driver that reads the variable at start.

## Where to start reading

1. `Platform/LCKFB/TaishanPi3M/TaishanPi3M.dsc`, with its comments.
2. `Platform/LCKFB/TaishanPi3M/AcpiTables/Leds.asl`: one small device, as
   Windows sees it.
3. `Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/`: the platform driver that
   runs early and applies the settings.
