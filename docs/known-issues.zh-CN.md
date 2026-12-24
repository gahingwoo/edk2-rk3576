# 已知问题

[English](known-issues.md) | 简体中文

截至 0.7.0 正式版（2026 年 12 月）。

| 方面 | 问题 |
|---|---|
| Windows | 11 24H2 及以后跑不了（RK3576 是 ARMv8.0），请用 23H2。 |
| Windows | 打开 "CPU Idle States" 后启动时蓝屏 0x5C（HAL_INITIALIZATION_FAILED）。保持 Disabled，即默认值。 |
| Windows | ROCK 4D：没有 Wi-Fi 和蓝牙（它的 USB AIC8800D80 没有驱动）。JLCLab (LCKFB) TaishanPi 3M 和 CM5-IO 装上 woa-rockchip 的驱动后 Wi-Fi 和蓝牙都能用；5 GHz 在某个 36 信道的路由器上连不上。 |
| Windows | 显卡驱动使 Windows 停止响应（白屏或黑屏，首次设置时也一样）：把“Windows 使用显卡驱动”设为“关闭”，或在[系统列表](choose-system.zh-CN.md)里选“不使用显卡驱动，仅一次”。这时只有一种分辨率，没有 3D，USB-C DisplayPort 没有画面，显示器或屏幕会变黑但不会关闭。 |
| Windows | 用 0.8.0 和 0.8.1 驱动包时，首次设置可能停在白屏。0.8.3 驱动包已修复：[具体步骤](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/troubleshooting.zh-CN.md#初始设置停在白屏)。 |
| USB-C，TaishanPi 3M | 只给上电时插着的设备供 VBUS。接充电器或电脑前先重启。 |
| USB-C，ROCK 4D 和 CM5-IO | 在 Linux 以外只有 USB 2.0：SuperSpeed 建立不了链路（DRD0 一直停在 Rx.Detect）。 |
| 启动项 | 在 eMMC 上，操作系统写入的启动项只有打开 "Save OS Variable Changes to eMMC" 才能在复位后保留。 |
| 时钟，TaishanPi 3M | HYM8563 RTC 每次断电和复位都丢时间；在 NTP 或操作系统校时前，时钟和截图文件名都是错的。 |
| Linux，TaishanPi 3M | 设备树里关掉了 GPU（任务超时时 panfrost 触发 SError）；桌面没有声音（见 [Linux](linux.zh-CN.md#限制)）。 |
