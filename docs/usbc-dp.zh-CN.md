# USB-C DisplayPort（实验性）

[English](usbc-dp.md) | [简体中文](usbc-dp.zh-CN.md)

在 JLCLab (LCKFB) TaishanPi 3M 或 ArmSoM CM5-IO 的 USB-C 口上，通过 DisplayPort Alt Mode 使用显示器、扩展坞或转接头：固件的画面和 Windows 都能显示。

## 使用

1. 设置，RK3576 Platform Configuration：**USB-C DisplayPort (experimental)** 设为 Enabled。
2. 要看固件画面，请在**上电前**接好显示器，并且不接 HDMI 和 DSI 屏。
3. 在 Windows 里，安装 woa-rockchip 的 `rkusbcpd` 和 wddm-mali 的 `maliwddm`，并设 `UsbcDp` = 2（见 [USBC-DP.md](https://github.com/gahingwoo/wddm-mali/blob/main/docs/dev/USBC-DP.md)）。之后显示器可以随时插拔。

| | |
|---|---|
| 默认 | TaishanPi 3M：开。CM5-IO：开 |
| 从 0.7.1 或更早的版本更新 | 自动打开一次，以前关着也会打开；之后你改的设置会保留 |
| 固件用哪块屏 | 先 DSI 屏，再是 5 秒内给出热插拔信号的 HDMI 显示器，最后是 USB-C 显示器。顺序可以在 "Display Connectors Priority" 里改。只点亮一块屏，USB-C 不做复制输出 |
| 链路 | 固定两条 DP lane，另外两条留给 USB 3；HBR2 下最高 2560x1440 60 Hz |
| 不支持 | 从这个口给板子供电的显示器 |
| 菜单开着时插上 | 固件不显示，进系统后可用 |
| 口上插着 USB 设备 | 启动多约一秒（对方不应答 PD） |
| 时间（TaishanPi 3M） | Windows 不会把时间写进板子的时钟：时钟芯片和接口芯片在同一条 I2C 总线上 |

## 接口的 5 V

| 插着什么 | TaishanPi 3M | CM5-IO，选项关 | CM5-IO，选项开 |
|---|---|---|---|
| 设备、显示器 | 开 | 开 | 开 |
| 充电器或电脑 | 关 | 开 | **关** |
| 没有东西 | 关 | 开 | 固件里开；`rkusbcpd` 运行后关掉，插上东西再开 |

只有会说 USB PD 但中途不再应答的受电设备才会被断电重上一次，而且只在开机时、还没有驱动使用这个口之前。U 盘和硬盘不会断电。

## 过程

- **开机**（`UsbcDpDisplayDxe`）：FUSB302 测 CC。对受电设备：作为 5 V 源做 PD 2.0 协商，然后 Discover Identity、SVIDs、Modes，Enter Mode，DP Status，Configure，顺序同 Linux 的 `tcpm` 和 `altmodes/displayport.c`。对方支持时用 pin D，否则 C 或 E，都只用两条 lane。之后启动 USBDP PHY、PD_VO1 和 DP 控制器，DP0 成为一个显示接口。
- **固件运行期间**：每 200 ms 应答一次对方的消息。显示器关掉再开，画面会回来。拔掉后放弃 DP，VBUS 按上表处理。
- **ExitBootServices**（`UsbHcd`）：保持已进入的 alt mode（不复位 FUSB302 和 PHY）。开机后才插上的，在这时协商。什么都没插时，也打开 PD_VO1 和 DP 时钟，并释放 PHY 的 DP 部分的复位，这样 Windows 之后可以点亮显示器。
- **Windows**：SSDT `RKUSBCDP` 把 FUSB302、它的中断、VBUS 开关和两个 SBU 偏置脚交给 `rkusbcpd`。

协商失败时，FUSB302 保持 CC 测量后的状态（所接的线上有 Rp，没有 PD 和 VCONN），SBU 脚为输入，PHY 和不开选项时一样。

## 系统看到的状态

| | |
|---|---|
| 已进入 alt mode | `VO1_GRF_SOC_CON0`（0x26036000）位 11:10 = 11（强制 HPD 为高），9:8 AUX 极性，7:0 lane 选择；PMA 0x2B018288 位 3:0 两条 DP lane，7:4 DP 复用；FUSB302 自动应答 GoodCRC |
| 未进入 | 位 11:10 = 00，没有使能 DP lane；复用按插头方向（没插时按正向） |
| 两种情况 | PD_VO1 开，`aclk/pclk_dp0` 和 `clk_aux16mhz_0` 打开，DP_INIT_RSTN（PMA 0x2B01838C 位 3）已释放 |

## 串口日志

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

没插东西，或插着别的东西：

```
UsbcDp: no DisplayPort monitor on USB-C at boot (state 0x8)       没插（0x18：USB 设备，0x28：充电器或电脑）
UsbHcd ExitBootServices: no DisplayPort on USB-C, PD_VO1 on for a monitor plugged in later
```

## 测试情况

| | TaishanPi 3M | CM5-IO |
|---|---|---|
| ExitBootServices 时进入 alt mode，Windows 出画面 | 可用 | 未测 |
| 固件画面 | 未测 | 未测 |
| Windows 里插上 | 未测 | 未测 |

## 代码

| 文件 | 内容 |
|---|---|
| `Silicon/Rockchip/RK3576/Library/Rk3576Fusb302Lib/` | CC、PD 和 alt mode；`UsbPdDp.h` 有主机测试（`scripts/tests/usbpd-host`） |
| `Silicon/Rockchip/RK3576/Library/Rk3576UsbDpPhyLib/` | USBDP PHY、PD_VO1、lane、链路速率和驱动电平 |
| `Silicon/Rockchip/RK3576/Drivers/UsbcDpDisplayDxe/` | 开机、DP0 显示接口、200 ms 服务 |
| `Silicon/Rockchip/Drivers/UsbHcdInitDxe/UsbHcd.c` | ExitBootServices |
| `Platform/*/*/Library/RockchipPlatformLib/` | `UsbTypeCDpAltModeEnter`、`UsbTypeCDpService`：总线、VBUS、SBU |
| `Platform/*/*/AcpiTables/UsbCDp.asl` | 给 Windows 的接口设备 |
