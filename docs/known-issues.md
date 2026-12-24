# Known issues

English | [简体中文](known-issues.zh-CN.md)

As of release 0.7.0 (December 2026).

| Area | Issue |
|---|---|
| Windows | 11 24H2 and later cannot run (RK3576 is ARMv8.0); use 23H2. |
| Windows | "CPU Idle States" on: bugcheck 0x5C (HAL_INITIALIZATION_FAILED) at boot. Keep it Disabled, the default. |
| Windows | ROCK 4D: no Wi-Fi or Bluetooth (no driver for its USB AIC8800D80). On the JLCLab (LCKFB) TaishanPi 3M and CM5-IO, Wi-Fi and Bluetooth work with the woa-rockchip drivers; 5 GHz fails on one router on channel 36. |
| Windows | A graphics driver that hangs Windows (white or black screen, also during the first setup): set "Windows graphics driver" to Off, or choose "no graphics driver, once" in the [list of systems](choose-system.md). Windows then has one resolution and no 3D, no picture on USB-C DisplayPort, and the monitor or panel goes black but does not switch off. |
| Windows | With driver packages 0.8.0 and 0.8.1 the first setup can stay on a white page. Driver package 0.8.3 fixes it: [the steps](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/troubleshooting.md#white-page-in-the-first-setup). |
| USB-C, TaishanPi 3M | VBUS only for a device attached at power-on. Reboot before connecting a charger or a PC. |
| USB-C, ROCK 4D and CM5-IO | USB 2.0 outside Linux: SuperSpeed does not train (DRD0's link stays in Rx.Detect). |
| Boot entries | On eMMC, entries written by an OS survive a reset only with "Save OS Variable Changes to eMMC" on. |
| Clock, TaishanPi 3M | The HYM8563 RTC loses its time at every power-off and reset; the clock and screenshot names are wrong until NTP or the OS sets it. |
| Linux, TaishanPi 3M | GPU disabled in the device tree (panfrost SError on a job timeout); desktop sound silent ([Linux](linux.md#limits)). |
