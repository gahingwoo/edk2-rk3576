# JLCLab (LCKFB) TaishanPi 3M

English | [简体中文](tspi3m.zh-CN.md)

Windows 11 23H2 and Armbian from the eMMC, LCKFB's DSI screen with touch,
HDMI. Results are from one board, sponsored by JLC (嘉立创).

## What works

Board-tested with `main` builds through 2026-11-24, and with release 0.6.3 on
2026-12-24 ([what ran](../dev/testing.md#release-063)). Touch, Bluetooth, audio
and USB-C under Windows need firmware [0.5.0](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.5.0) or later.

| | In the firmware | Windows 11 23H2 | Linux (Armbian edge) |
|---|---|---|---|
| HDMI | works, mode from EDID | works; hot-plug and HDMI audio with [wddm-mali](https://github.com/gahingwoo/wddm-mali) | not recorded |
| DSI screen (LCKFB 800x1280) | works, with touch | works, landscape and touch with wddm-mali and gt9271 | works (Armbian's panel driver) |
| eMMC | works, settings saved | works, boot disk | works |
| SD card | works | works | not recorded |
| USB-A (4 ports) | works | works | works |
| USB-C | VBUS only for a device attached at power-on | the same | a disk did not enumerate |
| Ethernet | works | works | works |
| Headphone jack | not used | playback and microphone | playback through ALSA; desktop sound not set up |
| Bluetooth | not used | pairing, file transfer; no voice | not recorded |
| WiFi | not used | works, 2.4 and 5 GHz; one router on channel 36 fails (woa-rockchip) | not recorded |
| GPU | powered for the OS | wddm-mali, up to 702 MHz | disabled in the firmware's device tree |
| NPU | powered when the setup option is on | [woa-rockchip-npu](https://github.com/gahingwoo/woa-rockchip-npu) | disabled in the firmware's device tree |
| Fan | 100% | 100%, or by temperature with the setup option | 100% |

## Before you start

- Serial console (optional): 1500000 8N1.
- MaskROM: connect the USB-C port marked `OTG+DP` to the computer. With
  firmware 0.6.3 or later, hold the RECOVERY key, connect the power and count
  to three. Without it, short the two `MSK` pads directly under the `RK3576`
  silkscreen instead ([photo](https://flash.gahingwoo.com/tspi3m-msk-pads.png)). A board running this firmware also enters MaskROM with F4
  during the boot countdown.
- The BootROM boots only from the eMMC, never from an SD card alone.

## Install the firmware

1. Write the `TaishanPi3M-emmc` image as a whole image
   ([flashing](../flash.md#jlclab-lckfb-taishanpi-3m)). This replaces LCKFB's stock
   system.
2. Later updates: "keep the partitions"
   ([flashing](../flash.md#updating-the-firmware-and-keeping-everything-else)),
   which keeps Windows, Linux and the settings.

Then [Windows](../windows.md) (or [Maskrom Studio](https://github.com/gahingwoo/maskrom-studio)
without a USB stick) and [Linux](../linux.md).

## Board notes

- DSI screen: the firmware uses it when the touch controller answers on
  I2C0, otherwise HDMI. Plug the ribbon only with the power off. The menus
  are drawn in landscape ("Screen Rotation" changes that); an OS gets the
  panel in portrait. If only the backlight comes on while touch works,
  re-seat the ribbon first.
- USB-C: the firmware turns on 5 V only for a device that needs power (USB
  disk, hub) attached at power-on, and nothing watches the port after that.
  Plug devices in before power-on; reboot before connecting a charger or a
  PC.
- Clock: the RTC loses its time at every power-off and reset. With a network
  cable the firmware sets it over NTP ([firmware menus](../firmware-menus.md#clock)).
- eMMC: the board comes with 32, 64 or 128 GB. The `TaishanPi3M-emmc`
  image's partition table is made for 29 GiB, so it fits all three; on a
  bigger eMMC the rest is left free. Maskrom Studio writes its own table for
  the whole eMMC.
- Fan (CN2): full speed from power-on. Under Windows "Fan Mode" (Always on by
  default) can switch it with the temperature; under Linux it stays at full
  speed.

## Buttons

There is no power button (nothing on the PMIC's PWRON line); the board powers
on when power is applied.

| Button | Before the OS | Under Windows (ACPI) | Under Linux (device tree) |
|---|---|---|---|
| RECOVERY | held while the power is connected, for a count of three: MaskROM (0.6.3 or later) | power button when held for 4 seconds: does what Windows' Power Options say. A short press does nothing (up to 0.6.3 it switches the board off) | `KEY_VENDOR` |
| RESET | resets the board | resets the board | resets the board |

RECOVERY as the power button needs the woa-rockchip driver rk3xsaradc and the
setup option "ADC keys (experimental)" (on by default here). Windows ignores a
key that was already down when it started, until it is released. If
Windows has trouble with the ADC device, turn the option off and the firmware
leaves the ADC alone.

## Board facts

[Hardware](../dev/hardware.md#jlclab-lckfb-taishanpi-3m).
