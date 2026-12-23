# Known issues

English | [简体中文](known-issues.zh-CN.md)

As of release 0.6.3 (December 2026).

| Area | Issue |
|---|---|
| Windows | 11 24H2 and later cannot run (RK3576 is ARMv8.0); use 23H2. |
| Windows | "CPU Idle States" on: bugcheck 0x5C (HAL_INITIALIZATION_FAILED) at boot. Keep it Disabled, the default. |
| Windows | ROCK 4D: no Wi-Fi or Bluetooth (no driver for its USB AIC8800D80). On the JLCLab (LCKFB) TaishanPi 3M and CM5-IO, Wi-Fi and Bluetooth work with the woa-rockchip drivers; 5 GHz fails on one router on channel 36. |
| Windows, TaishanPi 3M | With driver package 0.8.1 the first-run setup of 23H2 can stay on a white screen. The cause is the GPU driver, not the firmware; it needs a woa-rockchip package newer than 0.8.1. |
| USB-C, TaishanPi 3M | VBUS only for a device attached at power-on. Reboot before connecting a charger or a PC. |
| USB-C, ROCK 4D and CM5-IO | USB 2.0 outside Linux: SuperSpeed does not train (DRD0's link stays in Rx.Detect). |
| Display Mode | A resolution chosen in setup is back at Native after the next start, so it is never used. |
| Boot entries | On eMMC, entries written by an OS survive a reset only with "Save OS Variable Changes to eMMC" on. |
| Clock, TaishanPi 3M | The HYM8563 RTC loses its time at every power-off and reset; the clock and screenshot names are wrong until NTP or the OS sets it. |
| Linux, TaishanPi 3M | GPU disabled in the device tree (panfrost SError on a job timeout); desktop sound silent ([Linux](linux.md#limits)). |
