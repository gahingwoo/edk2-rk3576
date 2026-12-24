# How to help

English | [简体中文](CONTRIBUTING.zh-CN.md)

You can build this firmware on a normal PC in a few minutes, and you cannot
kill a board with it: the chip can always be written again over USB.

A bug, or something that works on your board: open an
[issue](https://github.com/gahingwoo/edk2-rk3576/issues/new). In the firmware,
Device Manager > Debug Report saves the log to a USB stick; attach it. A page
that was wrong: the pencil on GitHub is enough.

## Get it and build it

You need Ubuntu or Debian (WSL works), an x86-64 or ARM64 computer and 3 GB of
disk. A plain clone is enough, the script fetches the rest:

```sh
git clone https://github.com/gahingwoo/edk2-rk3576
cd edk2-rk3576
scripts/setup-host.sh         # once, and after a git pull: packages, EDK2, patches
scripts/build.sh tspi3m       # or cm5io, rock4d; 2 to 5 minutes
scripts/package.sh tspi3m     # the images are in out/TaishanPi3M/
```

## Test it, without a board

```sh
scripts/tests/run.sh          # ACPI tables, platform files, driver logic: 1 minute
```

You changed an ACPI table on purpose? The test says how to accept that:
[tests](scripts/tests/README.md).

## Try it on a board

Keep the [released image](https://github.com/gahingwoo/edk2-rk3576/releases/latest)
of your board at hand, and put the board in MaskROM
([how](docs/flash.md#put-the-board-in-maskrom)).

- **TaishanPi 3M, CM5-IO with this firmware already on it:**
  [Maskrom Studio](https://github.com/gahingwoo/maskrom-studio), "Upgrade the
  UEFI firmware, keep Windows and the settings", "An image file on this
  computer", `out/<Board>/<Board>-emmc.img`.
- **ROCK 4D, or an empty eMMC:** [flash.gahingwoo.com](https://flash.gahingwoo.com/)
  in Chrome or Edge, "A file from this computer". It writes the whole image
  and with it a new partition table, so not over an installed system.

**It does not start:** put the board in MaskROM again and write the release
with either of the two. MaskROM is in the chip, and nothing here writes to it.
What the board says on its serial console (1500000 baud) is the best thing to
put in a question.

## Send a pull request

`git commit -s`, push, open it against `main`. One topic each; a draft with a
question is fine. Say whether it ran on a board, and which; "not tested on a
board" is a fine answer. Name the source of code or register values from
elsewhere (Linux, U-Boot, a manual). A new source file starts with an
`SPDX-License-Identifier` line.

The quick tests take 2 minutes. The three firmware images take about 10, and
you find them at the run, ready to flash. When GitHub is busy it all waits
longer. Your first pull request waits for a maintainer to start the checks; in
your own fork (**Actions**, enable it, **build** > **Run workflow**) you never
wait for us.

`-s` adds a Signed-off-by line: you wrote this or may pass it on
([DCO](https://developercertificate.org/)). Forgot it?
`git rebase --signoff origin/main`. You stay the author of your commits.

## Where things are

| You want to change | Look in |
| --- | --- |
| Something on one board only: pins, power, screen | `Platform/<vendor>/<board>/` |
| A setting in the menu | `Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/` |
| What Windows sees | `Silicon/Rockchip/RK3576/AcpiTables/`, the board's `AcpiTables/`, [ACPI](docs/dev/acpi.md) |
| What Linux sees | `devicetree/mainline/`, `Silicon/Rockchip/RK3576/Drivers/FdtPlatformDxe/` |
| The picture before the system starts | `Silicon/Rockchip/Drivers/Vop2Dxe/`, `Silicon/Rockchip/Library/DisplayLib/` |
| Which system starts first | `SystemPickerLib` of [edk2-extras](https://github.com/gahingwoo/edk2-extras); this firmware's part: `Silicon/Rockchip/Library/PlatformBootManagerLib/Systems.c` |
| A menu text, English or Chinese | the `.uni` file next to the code; EDK2's own menus: `patches/` |

How the parts fit together: [overview](docs/dev/overview.md).
