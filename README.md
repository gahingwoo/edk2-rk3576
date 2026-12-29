# edk2-rk3576

English | [简体中文](README.zh-CN.md)

[![SoC](https://img.shields.io/badge/SoC-RK3576-blue)]()
[![License](https://img.shields.io/badge/license-BSD--2--Clause--Patent-lightgrey)](LICENSE)
[![Flash](https://img.shields.io/badge/flash-WebUSB%20browser%20tool-informational)](https://flash.gahingwoo.com/)
[![Docs](https://img.shields.io/badge/docs-edk2--rk3576.gahingwoo.com-informational)](https://edk2-rk3576.gahingwoo.com/)

UEFI firmware (EDK2 / TianoCore) for Rockchip RK3576 boards. It boots Linux
the way a PC does, Windows 11 23H2 on all three boards, and Windows 10 22H2 on
the TaishanPi 3M and CM5-IO. With more than one system on a board, a list at
the start lets you choose.

More UEFI firmware maintained by gahingwoo: [uefi.gahingwoo.com](https://uefi.gahingwoo.com/)

```
BootROM -> U-Boot SPL -> TF-A BL31 -> EDK2 (BL33) -> OS
```

| Windows 11 on the TaishanPi 3M | Fedora on the CM5-IO |
|---|---|
| ![Windows 11 23H2 on the TaishanPi 3M](docs/imgs/tspi3m-win11-desktop.jpg) | ![Fedora GNOME on the CM5-IO](docs/imgs/cm5io-desktop.png) |

## Boards

<!-- generated:boards -->

| Board | Build | Firmware on | Images |
|---|---|---|---|
| [ArmSoM CM5-IO](docs/boards/cm5io.md) | `cm5io` | eMMC or SD card | `CM5IO-emmc-edk2-<ver>.img`, `CM5IO-sdcard-edk2-<ver>.img` |
| [Radxa ROCK 4D](docs/boards/rock4d.md) | `rock4d` | SPI NOR | `ROCK4D-spi-edk2-<ver>.img` |
| [JLCLab (LCKFB) TaishanPi 3M](docs/boards/tspi3m.md) | `tspi3m` | eMMC or SD card | `TaishanPi3M-emmc-edk2-<ver>.img`, `TaishanPi3M-sdcard-edk2-<ver>.img` |

<!-- /generated -->

What has run, on one unit of each board ([testing](docs/dev/testing.md)):

- ROCK 4D: Linux (Fedora from NVMe), Windows 11 23H2 from NVMe with GPU,
  Ethernet, audio, NPU.
- CM5-IO: Linux (Fedora from NVMe), Windows 11 23H2 desktop from the eMMC.
- TaishanPi 3M: Windows 11 23H2 with GPU, DSI touch screen, HDMI, audio,
  Wi-Fi, Bluetooth, NPU, video decoding and H.264 encoding; Armbian edge [with limits](docs/linux.md#jlclab-lckfb-taishanpi-3m).

Another RK3576 board: [how to start it](docs/porting.md).
What each build contains: [board features](docs/BOARD-FEATURES.md).
Serial console: 1500000 8N1.

## Get started

1. Download an image: the
   [latest release](https://github.com/gahingwoo/edk2-rk3576/releases/latest),
   or the [`ci` build](docs/flash.md#the-rolling-ci-build) of `main`.
2. Write it ([flashing](docs/flash.md)) with
   [Maskrom Studio](https://github.com/gahingwoo/maskrom-studio),
   [flash.gahingwoo.com](https://flash.gahingwoo.com/) (Chrome or Edge) or
   `rkdeveloptool`.
3. Install an OS: [Windows](docs/windows.md) (11 23H2 or 10 22H2; newer ones need
   ARMv8.1, which the RK3576 does not have)
   or [Linux](docs/linux.md). Armbian with its own U-Boot, once from the boot
   manager: [Armbian (U-Boot)](docs/armbian-boot.md).
4. Problems: [troubleshooting](docs/troubleshooting.md),
   [known issues](docs/known-issues.md).

Firmware features (start list, USB disk mode on the TaishanPi 3M, Chinese
menus, screenshots, debug report, Reset All
Settings, NTP clock, on-screen keyboard): [firmware menus](docs/firmware-menus.md).
What each setting does: [settings guide](docs/settings-guide.md).
Pictures: [gallery](docs/gallery.md).

## Related projects

| Repository | What |
|---|---|
| [woa-rockchip](https://github.com/gahingwoo/woa-rockchip) | Windows drivers and the WinPE install image |
| [wddm-mali](https://github.com/gahingwoo/wddm-mali) | Windows GPU and display driver for the Mali GPUs |
| [rockchip-tools](https://github.com/gahingwoo/rockchip-tools) | Windows app: driver updates, desktop monitor, SSH setup |
| [woa-rockchip-npu](https://github.com/gahingwoo/woa-rockchip-npu) | Windows NPU driver and the charsiu LLM runtime |
| [maskrom-studio](https://github.com/gahingwoo/maskrom-studio) | Desktop app: firmware, Windows without a USB stick, back to Armbian or the factory image |
| [edk2-webflash](https://github.com/gahingwoo/edk2-webflash) | The browser flasher at flash.gahingwoo.com |

## Build

```bash
scripts/setup-host.sh
scripts/build.sh   cm5io      # or rock4d, tspi3m
scripts/package.sh cm5io      # -> out/CM5IO/
```

Want to change something? [CONTRIBUTING](CONTRIBUTING.md): build, test, flash and
send it in one evening.

[Another board](docs/porting.md) · [Overview](docs/dev/overview.md) · [Building](docs/dev/building.md) · [Architecture](docs/dev/architecture.md) ·
[Image layout](docs/dev/image-layout.md) · [Hardware](docs/dev/hardware.md) ·
[ACPI](docs/dev/acpi.md) · [Testing](docs/dev/testing.md) ·
[Releasing](docs/dev/releasing.md) · [Core patches](patches/README.md)

## Acknowledgements

Thanks to [JLC](https://jlc.com/) (嘉立创) for sponsoring the JLCLab (LCKFB)
TaishanPi 3M, its MIPI DSI screen, the fan and the EC20 4G module, and to
[ArmSoM](https://www.armsom.org/) for sponsoring the CM5 module and the
CM5-IO board.

## Licence

BSD-2-Clause-Patent, like TianoCore and edk2-rockchip. Code taken from Linux,
U-Boot and Rockchip keeps its own licence; [LICENSE](LICENSE) lists those files,
and [THIRD_PARTY.md](THIRD_PARTY.md) what an image contains.
