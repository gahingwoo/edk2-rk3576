# USB-C DisplayPort (experimental)

[English](usbc-dp.md) | [简体中文](usbc-dp.zh-CN.md)

A monitor, dock or adapter on the USB-C port of a JLCLab (LCKFB) TaishanPi 3M
or an ArmSoM CM5-IO, through DisplayPort Alt Mode: the firmware's own screens
and Windows.

## Using it

1. Setup, RK3576 Platform Configuration: **USB-C DisplayPort (experimental)** = Enabled.
2. For the firmware's screens, plug the monitor in **before power-on** and
   leave HDMI and the DSI screen unplugged.
3. For Windows, install woa-rockchip's `rkusbcpd` and wddm-mali's `maliwddm`
   with `UsbcDp` = 2
   ([USBC-DP.md](https://github.com/gahingwoo/wddm-mali/blob/main/docs/dev/USBC-DP.md)).
   The monitor can then come and go at any time.

| | |
|---|---|
| Default | TaishanPi 3M: on. CM5-IO: on |
| Update from 0.7.1 or older | turned on once, also if it was off before; what you set after that stays |
| Screen the firmware uses | the DSI screen, else an HDMI monitor that raises hot-plug within 5 s, else the USB-C monitor. "Display Connectors Priority" changes the order. One screen only: USB-C is never a duplicate |
| Link | always two DP lanes, USB 3 stays on the other two; up to 2560x1440 at 60 Hz with HBR2 |
| Not supported | a monitor that powers the board through the port |
| Plugged in while the menu is up | not shown by the firmware; the system gets it |
| A USB device on the port | about one second more at the start (no answer to PD) |
| Time (TaishanPi 3M) | Windows does not store the time in the board's clock: the clock chip is on the port chip's I2C bus |

## 5 V on the port

| What is plugged in | TaishanPi 3M | CM5-IO, option off | CM5-IO, option on |
|---|---|---|---|
| a device, a monitor | on | on | on |
| a charger or a PC | off | on | **off** |
| nothing | off | on | on in the firmware; `rkusbcpd` turns it off until something comes |

A sink is only ever switched off and on when it speaks USB PD and then stops
answering, and only at boot, before any driver uses the port. A USB disk
keeps its power.

## What happens

- **Boot** (`UsbcDpDisplayDxe`): the FUSB302 measures CC. For a sink: PD 2.0 as
  a 5 V source, then Discover Identity, SVIDs and Modes, Enter Mode, DP Status
  and Configure, as Linux's `tcpm` and `altmodes/displayport.c`. Pin D when
  offered, else C or E, two lanes in each case. Then the USBDP PHY, PD_VO1 and
  the DP controller; DP0 becomes a display connector.
- **While the firmware runs**: every 200 ms the partner's messages are answered.
  A monitor switched off and on gets its picture back. Unplugged: DP is given
  up and VBUS follows the table above.
- **ExitBootServices** (`UsbHcd`): the alt mode is kept as it is (no FUSB302
  reset, no PHY reset). Something plugged in since boot is negotiated now.
  With nothing there, PD_VO1 and the DP clocks are on all the same and the
  DP half of the PHY is out of reset, so that Windows can light a monitor
  later.
- **Windows**: the SSDT `RKUSBCDP` gives `rkusbcpd` the FUSB302, its interrupt,
  the VBUS switch and the two SBU bias pins.

A failed negotiation leaves the FUSB302 as the CC measurement left it (Rp on
the attached line, no PD, no VCONN), the SBU pins inputs and the PHY as
without the option.

## What the OS finds

| | |
|---|---|
| Alt mode entered | `VO1_GRF_SOC_CON0` (0x26036000) bits 11:10 = 11 (HPD forced high), 9:8 AUX polarity, 7:0 lane select; PMA 0x2B018288 bits 3:0 the two DP lanes, 7:4 the DP mux; FUSB302 with automatic GoodCRC |
| Not entered | bits 11:10 = 00, no DP lane enabled; the mux as the plug (or unflipped) |
| Both | PD_VO1 on, `aclk/pclk_dp0` and `clk_aux16mhz_0` open, DP_INIT_RSTN (PMA 0x2B01838C bit 3) released |

## Serial log

```
TSPI-3M I2C2 DP alt mode: configured; caps sent 1 acked 1, ...; pin D, HPD high
UsbcDp: DisplayPort Alt Mode entered at boot, pin D, unflipped, partner HPD 1 (state 0x...)
UsbcDp: controller up, HPD state 7 (plugged)
[RK3576-HDMI] HPD timeout after 5000 ms, DP monitor on USB-C: bypass not armed
UsbcDp: sink DPCD 1.x, 2 lane(s) at ... Mb/s max
VOP2: DP0 on VP0, dclk = GPLL/8 = 148500 kHz
UsbcDp: link trained, 2 lane(s) at 5400 Mb/s
UsbHcd ExitBootServices: DP alt mode from boot kept, unflipped, LCPLL locked
```

With nothing or something else on the port:

```
UsbcDp: no DisplayPort monitor on USB-C at boot (state 0x8)       nothing (0x18: a USB device, 0x28: a charger or a PC)
UsbHcd ExitBootServices: no DisplayPort on USB-C, PD_VO1 on for a monitor plugged in later
```

## Test state

| | TaishanPi 3M | CM5-IO |
|---|---|---|
| Alt mode at ExitBootServices, picture in Windows | works | not tested |
| Firmware's screens | not tested | not tested |
| Plugging in under Windows | not tested | not tested |

## Code

| File | What |
|---|---|
| `Silicon/Rockchip/RK3576/Library/Rk3576Fusb302Lib/` | CC, PD and alt mode; `UsbPdDp.h` is host-tested (`scripts/tests/usbpd-host`) |
| `Silicon/Rockchip/RK3576/Library/Rk3576UsbDpPhyLib/` | the USBDP PHY, PD_VO1, lanes, link rate and drive levels |
| `Silicon/Rockchip/RK3576/Drivers/UsbcDpDisplayDxe/` | boot, DP0 as a connector, the 200 ms service |
| `Silicon/Rockchip/Drivers/UsbHcdInitDxe/UsbHcd.c` | ExitBootServices |
| `Platform/*/*/Library/RockchipPlatformLib/` | `UsbTypeCDpAltModeEnter`, `UsbTypeCDpService`: buses, VBUS, SBU |
| `Platform/*/*/AcpiTables/UsbCDp.asl` | the port for Windows |
