# Another RK3576 board

English | [简体中文](porting.zh-CN.md)

How to get this firmware onto an RK3576 board that is not in the list. A
script makes the board's files with everything of the circuit turned off; you
turn on one thing at a time and test it. You need no EDK2 knowledge.

**Before anything else:** a wrong pin can short an output, and a wrong voltage
can destroy the board. Take every value from this board's schematic or its
device tree, never from a similar board. Leave the power chip (PMIC) for last,
or alone.

## What you need

- A serial adapter that does 1500000 baud at 3.3 V, on the board's debug pins
  (ground, TX, RX). Do not connect its power pin. Settings: 1500000 8N1.
- A way into MaskROM: a button, or two pads. **Try it first**: the PC must
  show USB device `2207:350e`. MaskROM is in the chip, so a firmware that does
  not start can always be replaced ([flashing](flash.md#three-ways-to-write-it)).
- The board's device tree from mainline Linux: a file `rk3576-*.dts` in
  `arch/arm64/boot/dts/rockchip`. If the board is not there, the vendor
  kernel's file is the other choice. The schematic, if you can get it.
- A backup of what is on the board now, or the vendor's image.
- Ubuntu or Debian, 3 GB of disk ([building](dev/building.md)).

## Make the board and build it

```bash
git clone https://github.com/gahingwoo/edk2-rk3576
cd edk2-rk3576
scripts/setup-host.sh

scripts/new-board.py "NanoPi M5" --vendor FriendlyElec --medium spi --dts rk3576-nanopi-m5
scripts/build.sh nanopim5
scripts/package.sh nanopim5        # out/NanoPiM5/
```

The names are an example. `--medium` is where the firmware goes: `emmc`, `sd`
or `spi` (a 16 MB SPI NOR). `--dts` takes a name in the Linux kernel or a file;
without it Linux gets a minimal device tree.

```bash
scripts/new-board.py --check nanopim5
```

lists what is still open: file, line and what to look up. It also prints every
pin the device tree names, in the form the files want. Each open value is
marked `NEW-BOARD[step]`, with the steps below. Set the value, delete the mark,
build, write, test, then take the next one.

Off until you turn them on: all power, reset, LED and fan pins, the power
chip, Ethernet, PCIe, the clock chip. The CPU keeps the clock it starts with.
On: the serial console, the SD slot, the eMMC (with `--medium emmc`), HDMI and
the USB controllers.

Write the image from `out/` to the board as a
[whole image](flash.md#writing-the-whole-image), for SPI NOR with the commands
of the [ROCK 4D](flash.md#radxa-rock-4d). This erases what is there.

## 1. Serial output

**It works when** you see these, in this order: lines about `DDR`,
`U-Boot SPL`, `BL31`, and `Board:` with your board's name.

| What you see | Look at |
|---|---|
| Nothing | TX and RX swapped; 1500000 baud; the debug port must be UART0. Does the board still enter MaskROM? Then it started from somewhere else, or not at all: `--medium`. |
| Stops at `DDR` | The memory start-up code does not fit the memory. Use an SPL built for this board, see below. |
| `U-Boot SPL`, then an error | The SPL does not find the firmware. It must be at sector 16384 (eMMC, SD) or 0x60000 (SPI NOR): write the whole image. |
| Stops after `BL31` | Put a [debug build](dev/building.md) on it (`BUILD_TARGET=DEBUG`, for both scripts) and send us the log. |

**Your own SPL:** U-Boot has `generic-rk3576_defconfig` and configurations for
several boards. Build one with `CONFIG_SPL_GZIP` off and put its
`idbloader.img` in `IDBLOCK_OVERRIDE` in `boards/<id>.conf`.

Then set the LED pin: it is the first pin you can see working.

## 2. Storage and the menu

Press Esc in the terminal during the countdown. The menu appears there.

**It works when** you can change a setting, save it, and still find it after
a power cycle, and the Boot Manager lists the eMMC or an SD card with a system.

- No SD card: the slot may have a power pin. No eMMC: is `RK_EMMC_ENABLE` TRUE?
- Set `EMMC_BYTES` to the smallest eMMC the board is sold with.

## 3. Display

HDMI first; leave a panel for later. **It works when** the logo appears.

- Dark: look for the pin that switches the connector's 5 V or its level
  shifter. It is often only in the schematic. Try a 1080p monitor and
  another cable.
- The log lines with `Hdmi` say whether a monitor was seen and its data read.

## 4. USB

**It works when** a keyboard moves the menu and a USB stick is in the Boot
Manager.

- Nothing: the 5 V pin of the ports, then the hub's reset or power pin.
- Only USB 2.0 devices work: `PcdComboPhy1ModeDefault`.
- Do not switch on the 5 V of a USB-C port here. With a charger plugged in,
  two supplies would meet.

## 5. Ethernet

Set the pins (`eth0m0` or `eth0m1`), the PHY's reset pin and the delay, then
`RK3576_GMAC_ENABLE` to TRUE. **It works when** the log shows a link and the
menu gets an address (Device Manager, Network Device List).

- No PHY found: its reset pin, or its 25 MHz clock (`ethm0_clk0_25m_out`).
- A link but no address: the delay. `PcdGmac0TxDelay` is 0 with
  `phy-mode = "rgmii-id"`, otherwise `tx_delay` from the device tree.

## 6. Linux

Start a current ARM64 Linux from a USB stick ([Linux](linux.md)). **It works
when** it reaches the desktop or a login, on the same serial console if not on
the screen.

- It stops early: add `earlycon` to the kernel's command line.
- Something works in the firmware but not in Linux, or the other way round:
  Linux uses the device tree only, `devicetree/mainline/<name>-uefi.dts` and
  the file it includes. The firmware's pins have no effect there.

## 7. Windows

RK3576 runs Windows 11 up to 23H2, and Windows 10. Remove the `//` before
`Gmac0.asl` in `AcpiTables/Dsdt.asl` once Ethernet works. Then use the USB
stick and [guide](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/INSTALL.md)
of woa-rockchip, with the drivers for any RK3576 board: a driver package that
has `rk3576.txt` in its `boards` folder.

```bat
rem Windows is on W:, not running yet
install.cmd W:\ rk3576
rem or inside the running Windows, as administrator, then restart
install.cmd /online rk3576
```

After that, [Rockchip Tools](https://github.com/gahingwoo/rockchip-tools)
shows drivers, temperatures and updates. **It works when** the desktop comes
up and Device Manager shows the graphics adapter.

- It stops at the logo or with a blue screen: turn off what you turned on last.
- Secure Boot must be off: the drivers are test-signed.

## 8. The rest

One at a time, from the board's schematic:

- **PCIe, NVMe:** the slot's power and reset pins, then `RK3576_PCIE_ENABLE`.
- **Fan:** its pin, then `PcdPwmFanSpeedDefault` 100. It runs at full speed.
- **Clock chip:** `RK_RTC8563_ENABLE` and `RK_I2C_ENABLE`.
- **Wi-Fi, touch, headphones, USB-C, a panel:** each needs a small piece of
  code. `Platform/LCKFB/TaishanPi3M` has one of each to copy from.
- **Power chip:** read the text at `PcdRk806I2cBase` in the board's `.dsc`. It
  is right for one chip in one wiring only. Without it the board runs, but
  may stay powered after a shutdown, and Windows cannot use the NPU.

## Send it to us

Works, even in part? Open a
[pull request](https://github.com/gahingwoo/edk2-rk3576/blob/main/CONTRIBUTING.md#send-a-pull-request)
with the files the script made, and write in it:

- what works and what does not, step by step;
- the serial log of one whole start;
- where each pin comes from (schematic page or device tree line);
- the smallest eMMC the board is sold with.

We add the board to the build, the tests and the docs. Stuck? Open an
[issue](https://github.com/gahingwoo/edk2-rk3576/issues/new) with the log and
the output of `--check`.

## Other chips

RK3588 boards have their own firmware,
[edk2-porting/edk2-rk3588](https://github.com/edk2-porting/edk2-rk3588), with
many boards ready. In Windows there: `install.cmd /online rk3588`. For RK3566
there is no such general way: neither this script nor the driver package has
one.
