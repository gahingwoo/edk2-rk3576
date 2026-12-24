# 故障排查

[English](troubleshooting.md) | 简体中文

报告问题前，先保存一份[调试报告](firmware-menus.zh-CN.md#调试报告)，附到 [issue](https://github.com/gahingwoo/edk2-rk3576/issues) 里。

| 问题 | 解决办法 |
|---|---|
| 看不到 MaskROM 设备（`2207:350e`） | JLCLab (LCKFB) TaishanPi 3M：用标着 `OTG+DP` 的 USB-C 口。固件是 0.6.3 或更新时，按住 RECOVERY 键，接上电源，数到三再松开；没有这个固件时改为短接 `MSK` 焊盘。ROCK 4D：用 USB-A 对 USB-A 线接上方的 USB 3.0 口（USB-C 没有数据线）。CM5-IO：用 USB-C 口，不要接别的东西。请用 Linux 或 macOS；Windows 上目前只能写入[一部分内容](flash.zh-CN.md#让板子进入-maskrom)。 |
| Windows：Maskrom Studio 提示开发板用的是 WinUSB 驱动，或没有驱动 | 应用需要瑞芯微自己的驱动。[删除 WinUSB，安装 DriverAssistant](flash.zh-CN.md#让板子进入-maskrom)。 |
| `Opening loader failed` | `db` 用了 `binaries/rk3576_ddr.bin`。请用 [`rk3576_spl_loader.bin`](https://flash.gahingwoo.com/rk3576_spl_loader.bin)。 |
| `db` 之后马上报 `Write LBA failed` | 等几秒再写一次。 |
| 写完后启动的还是旧固件 | 写入没到 100%。`rd` 之前重新写。 |
| CM5-IO 不从 SD 卡启动 | BootROM 先试 eMMC；只有 eMMC 上没有引导程序时才用 SD 卡。TaishanPi 3M 单独一张 SD 卡永远启动不了（见[刷写固件](flash.zh-CN.md#jlclab-lckfb-taishanpi-3m)）。 |
| 更新后设置丢了 | 写入覆盖了存放设置的 <!-- generated:nvdata-sector -->43648<!-- /generated --> 扇区。用"保留分区"或[刷写固件](flash.zh-CN.md#只更新固件保留其他内容)里的 `dd` 范围。 |
| Linux 或 Windows 里加的启动项重启后没了 | eMMC 上要打开 "Save OS Variable Changes to eMMC"（见[固件菜单](firmware-menus.zh-CN.md#操作系统写入的启动项)）。恢复全部设置也会删掉手动加的启动项。 |
| 时间不对 | 断电后没有一块板子能保持时间。插网线（启动时 NTP 校时），再让操作系统同步。 |
| TaishanPi 3M 屏幕只亮背光，触摸能用 | DSI 排线松了。断电后重新插好。 |
| Ventoy 做的 U 盘启动不了 WinPE | Ventoy 的 UDF 驱动在本固件上会触发同步异常。直接写入 WinPE 映像。 |
| Windows 11 24H2 启动不了 | RK3576 是 ARMv8.0，24H2 需要 ARMv8.1。用 23H2。 |
| Windows 首次设置或桌面停在白屏、黑屏 | 显卡驱动卡住了。重启，在[系统列表](choose-system.zh-CN.md)里选“不使用显卡驱动，仅一次”（固件 0.7.0 或更新），完成设置，再安装 0.8.3 或更新的驱动包：[具体步骤](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/troubleshooting.zh-CN.md#初始设置停在白屏)。 |
| Windows 进了蓝色的恢复界面 | [怎么办](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/troubleshooting.zh-CN.md#蓝色的恢复界面)。 |
| 怎么更新 Windows 驱动 | 在新驱动包里运行 `install.cmd /online <板子>`：[更新驱动](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/INSTALL.zh-CN.md#更新驱动)。 |
| 怎么更新固件又不丢 Windows、Armbian 和设置 | [只更新固件，保留其他内容](flash.zh-CN.md#只更新固件保留其他内容)。 |
| 一块板子上同时装 Windows 和 Armbian | 两个都装上，开机时固件会列出来：[选择系统](choose-system.zh-CN.md)。 |
| 在电脑上读写板子的盘 | TaishanPi 3M：[USB 磁盘模式](dev/usb-disk-mode.zh-CN.md)。 |
| 启动过程中插上 HDMI 后黑屏，只有一个键盘图标 | 把固件更新到 0.6.3 或更新。 |
| Windows 启动时蓝屏 0x5C | 在设置里把 "CPU Idle States" 设为 Disabled（默认值）。 |
| ROCK 4D 的 Windows：以太网有链路，拿不到 DHCP 地址 | 把固件更新到 0.5.0 或更新（它会设置 RTL8211F 的 RGMII 延时）。 |

## 恢复

MaskROM 在 BootROM 里，这里没有任何东西会改写它，所以板子总能重新进入 MaskROM 再写一次
（[每块板子的方法](flash.zh-CN.md#让板子进入-maskrom)）。
