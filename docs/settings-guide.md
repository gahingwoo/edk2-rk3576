# Firmware settings: what each option does

English | [简体中文](settings-guide.zh-CN.md)

For the JLCLab (LCKFB) TaishanPi 3M, ArmSoM CM5-IO and Radxa ROCK 4D. Not sure about an option? Leave the default: it is right for Windows and for Linux.

## Open the menu

Restart the board and do one of these while the logo or the list of systems is on the screen:

| You have | Do this |
|---|---|
| A USB keyboard | Press Esc or F2 |
| The touch screen of the TaishanPi 3M | Tap with two fingers |
| Neither, but a serial adapter | Connect it to the debug port, 1500000 baud, 8N1, and press Esc in the terminal. The menu appears there, in Chinese with a UTF-8 terminal |

In the menu: arrow keys and Enter, Esc to go back. On a touch screen drag up or down to move, tap for Enter, two fingers for Esc. The small key in the top right corner opens the on-screen keyboard.

To change the language, open **Select Language** on the first page.

## Save, and go back

- Save: F10, then Y. Restart the board: nearly every option works from the next start.
- Undo what you just changed: leave the page with Esc and answer N when it asks to save.
- Defaults for the open page: F9, then F10 to save.
- Defaults for everything: **Reset All Settings** on the first page, or F9 while the logo is on the screen. It asks first. It also forgets boot entries you added; systems and files stay.

## No picture after a change

1. With a USB keyboard: turn the board on and press the left Ctrl, left Shift and F6 together, about once a second for 15 seconds. All display settings go back to their defaults and the board restarts by itself.
2. Still dark: unplug all screens but one and restart. On the TaishanPi 3M also check the flat cable of the DSI screen.
3. With a serial adapter: open the menu in the terminal as above, or press F9 there while the board waits for a key, and answer Yes.
4. With neither: write the firmware again. The whole image also resets the settings, but on an eMMC it erases your systems too: read [flashing](flash.md) first.

If the board shows the menu but Windows or Linux no longer starts, use **Reset All Settings**.

## The options

Names and defaults in these tables come from the menu's source, and CI checks them. Your firmware may be older and lack some options.

<!-- menu:options -->

### Front page

| Option | What it does | When to use it |
|---|---|---|
| **Select Language**<br>选择语言 | The language of the menus, English or 简体中文. | Any time; it does not change the system you start. |
| **Boot Settings**<br>启动设置 | Which system starts, and whether you are asked (below). | You have two systems. |
| **Boot Manager**<br>启动管理器 | Lists everything the board can start and starts the one you choose, once. | To start a USB stick, a card or the other system once. |
| **Device Manager**<br>设备管理器 | Network, security and tool pages (below). | See the tables below. |
| **Boot Maintenance Manager**<br>启动维护管理器 | The boot order and console settings (below). | See the table below. |
| **Continue**<br>继续 | Leaves the menu and starts the system. | When you are done. |
| **Reset**<br>重启 | Restarts the board. | After you saved a setting. |
| **Shut Down**<br>关机 | Turns the board off. | Before you pull the plug. |
| **Reset All Settings**<br>重置所有设置 | Puts every setting back to its default and forgets boot entries and Secure Boot keys. Systems and files stay. | The board does not start as it did and you do not know which setting it was. |

### Boot Settings

| Option | What it does | Default | When to change it |
|---|---|---|---|
| **Boot Style**<br>开机方式 | **Quick start (system picker)** lists the systems at power-on when there are two or more. **Normal boot** starts the default without asking. | Quick start (system picker) | Set **Normal boot** if you never want the list. |
| **Default System**<br>默认系统 | The system that starts when you choose nothing. | the first system in the boot order | The wrong system starts by itself. |
| **Start Last System Again**<br>再次启动上次的系统 | **On**: when you choose nothing, the system that ran last starts instead of the default. A system that restarts itself comes back, also after a power off. | Off | Updates or the first start of Armbian restart the board and it then starts the other system. |
| **OS Selection Timeout**<br>选择菜单等待时间 | How many seconds the list waits, 1 to 30. | 3 | You need more time to choose. |

### Platform Configuration

| Option | What it does | Default | When to change it |
|---|---|---|---|
| **CPU Maximum Frequency**<br>CPU 最高频率 | The fixed CPU clock under Windows. The firmware may ask for it once, on the first start with a screen. | 1608 MHz | **Max (2208 / 2016 MHz)** is faster and hotter, only with a running fan. Not tested on a board yet. |
| **GPU voltage**<br>GPU 电压 | The GPU supply voltage. The higher one lets the Windows GPU driver run 702 MHz instead of 594 MHz. | 775 mV (702 MHz) | Set **750 mV (594 MHz)** when the board has no fan or gets too hot. |
| **Save Screenshots To**<br>截图保存位置 | Where a screenshot of the menu (Ctrl+Alt+F12) is saved. | Automatic (USB stick first) | You want it on one kind of storage only. |
| **Network Time Sync**<br>网络对时 | Sets the clock from the internet at each start when a network cable is in. | Enabled | Disable it if the board must not contact time servers. |
| **Save OS Variable Changes to eMMC**<br>将系统修改的变量保存到 eMMC | Keeps boot entries that Windows or Linux writes, when the firmware is on the eMMC. | Disabled | Boot entries made with `efibootmgr` or `bcdedit` are gone after a restart. Experimental, tested on the TaishanPi 3M only. No effect on the ROCK 4D, which always keeps them. |

### Platform Configuration > Display

| Option | What it does | Default | When to change it |
|---|---|---|---|
| **Display Mode**<br>显示模式 | The resolution of the menu. **Native Mode (Monitor Preferred)** asks the monitor. | Native Mode (Monitor Preferred) | The menu is blurred, cut off or missing on your monitor: try **1920x1080 @ 60 Hz (1080p)**. When the monitor cannot show your choice, the menu appears in the monitor's own mode. |
| **Pixel Clock (kHz)**, **Horizontal Active**, **Horizontal Front Porch**, **Horizontal Sync Width**, **Horizontal Back Porch**, **Horizontal Sync Polarity**, **Vertical Active**, **Vertical Front Porch**, **Vertical Sync Width**, **Vertical Back Porch**, **Vertical Sync Polarity**<br>像素时钟 (kHz)、水平有效像素、水平前沿、水平同步宽度、水平后沿、水平同步极性、垂直有效行数、垂直前沿、垂直同步宽度、垂直后沿、垂直同步极性 | The timing used by **Custom Mode**; shown only then. | 25175, 640, 16, 96, 48, -, 480, 10, 2, 33, - | Only when no listed mode works and you know the monitor's timing. |
| **Output Priority**<br>输出优先级 | The order in which the firmware looks for a screen. The first one found shows the menu. | TaishanPi 3M: MIPI0, HDMI0<br>CM5-IO, ROCK 4D: HDMI0 | Two screens are connected and the menu is on the wrong one. |
| **Force Output**<br>强制输出 | Sends a picture even when no monitor is detected. | Enabled | Leave it on. Disable it on a board without a screen, for a slightly faster start. |
| **Duplicate Output**<br>复制输出 | Shows the menu on all connected screens, in the mode of the first. | Disabled | You want the menu on two similar monitors. Not with a DSI screen and a monitor together: the monitor cannot show the DSI screen's mode. |
| **Screen Rotation**<br>屏幕旋转 | Turns the menu. **Default** follows how a DSI screen is mounted. Windows and Linux are not affected. | Default | The menu is sideways or upside down. |
| **Screen Brightness (%)**<br>屏幕亮度 (%) | Only on TaishanPi 3M. The brightness of the DSI screen at start, 10 to 100. | 60 | The screen is too bright or too dark before the system starts. |
| **HDMI Signaling**<br>HDMI 信号模式 | **DVI** sends the picture without sound; **HDMI** sends both. | Auto | Wrong colours or no picture on an old monitor: try **DVI**. |

### Platform Configuration > ComboPHY Mode

| Option | What it does | Default | When to change it |
|---|---|---|---|
| **ComboPHY0 (M.2 PCIe)** | The PCIe line of the M.2 slot. | PCIe | Leave it. **Unconnected** turns the slot off. |
| **ComboPHY1 (USB Type-A)** | What the upper speed lines of the USB Type-A port are used for. | USB 3.0 | Leave it. Anything but **USB 3.0** takes USB 3 away from the port. |

### Platform Configuration > ACPI / Device Tree

| Option | What it does | Default | When to change it |
|---|---|---|---|
| **Config Table Mode**<br>系统配置表模式 | How the hardware is described to the system: Windows needs **ACPI**, Linux uses **Device Tree**. | Both | Leave it on **Both**. With **Device Tree** alone Windows does not start. |
| **PCIe ECAM Compatibility Mode**<br>PCIe ECAM 兼容模式 | How PCIe devices are shown to the system in ACPI mode. | Auto | Leave it. Try **Single Device** when a system other than Windows does not see the NVMe drive. |
| **Windows graphics driver**<br>Windows 使用显卡驱动 | Whether Windows uses the graphics driver (wddm-mali) or its own basic display driver. Linux is not affected. | On | Windows hangs or shows nothing because of the graphics driver: **Off**, start Windows, update or remove the driver, then **On**. **Off, next start only** goes back to **On** by itself. While it is off there is one resolution and no 3D, and the monitor does not switch off. |
| **Fan Mode**<br>风扇模式 | **Always on** is full speed. **Performance**, **Balanced** and **Quiet** let Windows switch the fan on at 50, 60 or 70 C. **Off** keeps it off. | Always on | The fan is too loud under Windows: **Balanced**. **Off** only with a large heatsink. Linux controls the fan itself. |
| **CPU Idle States**<br>CPU 空闲状态 | Lets idle CPU cores power down. | Disabled | Leave it off: Windows 11 stops with a blue screen (0x5C) when it is on. |
| **NPU (experimental)**<br>NPU（实验性） | Turns on the AI processor for the Windows NPU driver. | Enabled | Disable it if you do not use the NPU and want to save power. |
| **Video Decoder (experimental)**<br>视频解码器（实验性） | Turns on the video decoder for the Windows driver. | Enabled | Leave it on. Disable it when Windows has trouble with its driver. |
| **USB-C DisplayPort (experimental)**<br>USB-C DisplayPort（实验性） | Only on TaishanPi 3M and CM5-IO. A monitor on the USB-C port as a second screen in Windows. | Disabled | You connect a USB-C monitor before power-on. The menu itself stays on HDMI or DSI. Not tested on a board yet. |
| **SDIO Wi-Fi (experimental)**<br>SDIO Wi-Fi（实验性） | Only on TaishanPi 3M and CM5-IO. Turns on the Wi-Fi module for the Windows drivers. | Disabled | You want Wi-Fi in Windows. Linux does not need it. |
| **40-pin UART (experimental)**<br>40针 UART（实验性） | Makes the serial pins of the 40-pin header COM ports in Windows. | Disabled | You connect a serial device to the header under Windows. |
| **40-pin GPIO/I2C/SPI for apps**<br>40针 GPIO/I2C/SPI 供应用使用 | Lets Windows apps use the GPIO, I2C and SPI pins of the 40-pin header. | Disabled | An app of yours talks to hardware on the header. |
| **Hibernation (experimental)**<br>休眠（实验性） | Lets Windows hibernate and use Fast Startup. | Disabled | Not for now: it has not been tested on a board. |
| **Hardware watchdog (experimental)**<br>硬件看门狗（实验性） | Restarts the board when Windows hangs for about 3 minutes. | Disabled | The board runs unattended and must come back by itself. |
| **Power button (experimental)**<br>电源键（实验性） | Only on CM5-IO and ROCK 4D. Makes a short press of the power button work in Windows. | Disabled | You want to shut down or sleep with the button. |
| **Board LEDs (experimental)**<br>板载指示灯（实验性） | Lets a Windows driver control the board's LEDs. | Disabled | You want a heartbeat or disk light. |
| **ADC keys (experimental)**<br>ADC 按键（实验性） | Only on TaishanPi 3M. Makes the Recovery key the Windows power button: hold it for 4 seconds. A short press does nothing. | Enabled | Disable it if that key must do nothing in Windows. |
| **Video encoder (experimental)**<br>视频编码器（实验性） | Only on TaishanPi 3M. Turns on the H.264 video encoder for the Windows driver rkvenc. | Disabled | You installed that driver and want hardware video encoding. |
| **USB-C port driver (experimental)**<br>USB-C 接口驱动（实验性） | Only on TaishanPi 3M. Lets the Windows driver rkusbcpd switch the 5 V of the USB-C port. | Disabled | You installed that driver and want to plug in USB-C disks while Windows runs. Windows then does not store the time in the board's clock. |
| **Compatibility Mode**<br>兼容模式 | Which device tree Linux gets: **Mainline** for normal kernels, **Vendor** for Rockchip's 6.1 kernel. | TaishanPi 3M, CM5-IO: Mainline (fixed)<br>ROCK 4D: Mainline | Only for Rockchip's or Radxa's 6.1 kernel on the ROCK 4D. The other boards have **Mainline** only. |
| **Force UEFI GOP Display**<br>强制使用 UEFI GOP 显示 | Linux keeps the firmware's picture and does not drive the screen itself. | Disabled | Linux starts but the screen goes black: an older kernel without a driver for it. Slower, without a choice of resolution. |
| **Support DTB override & overlays**<br>支持替换 DTB 和 overlay | Loads a device tree and overlays from the disk instead of the built-in one. | Disabled | You need an overlay, or a device tree of your own, for Linux. |
| **Firmware Fix-ups**<br>固件修正 | Applies the firmware's corrections to the device tree you load. Shown only with the option above. | Enabled | Disable it if your device tree must stay exactly as it is. |
| **Preferred Base DTB Path**, **Preferred Overlays Path**<br>首选基础 DTB 路径、首选 overlay 路径 | The folder or file to look for first. Shown only with the option two rows up. | empty | Your files are not in `\dtb` or `\dtb\overlays`. |

### Boot Maintenance Manager

| Option | What it does | When to use it |
|---|---|---|
| **Advanced Boot Options**<br>高级启动选项 | Add, delete and reorder boot entries. | An entry is missing or in the wrong place. |
| **Boot From File**<br>从文件启动 | Starts one EFI file from a disk, once. | A system is on the disk but not in **Boot Manager**. |
| **Set Boot Next Value**<br>设置下次启动项 | The entry for the next start only. | You want another system once, after a restart. |
| **Set Time Out Value**<br>设置超时时间 | How long the logo waits for a key. The default is 5 seconds. | You miss the moment to enter the menu. The list of systems has its own time in **Boot Settings**. |
| **Boot Discovery Policy**<br>启动设备发现策略 | Which devices the firmware looks for at start. The default is **Connect All Devices**. | Leave it. With less, a system or a USB keyboard may not be found. |
| **Driver Options**<br>驱动程序选项 | Loads extra EFI drivers at start. | Leave it. |
| **Console Options**<br>控制台选项 | Where the menu is shown and which keyboards it reads. | Leave it: a wrong value leaves you without a menu. |

### Device Manager > Network Stack Configuration

| Option | What it does | Default | When to change it |
|---|---|---|---|
| **Network Stack**<br>网络协议栈 | The network inside the firmware. The network of Windows and Linux is not affected. | on | Disable it for a faster start if you never start from the network. The clock is then not set from the network either. |
| **IPv4 Stack**<br>IPv4 协议栈 | IPv4 for starting from the network. | on | Leave it. |
| **IPv6 Stack**<br>IPv6 协议栈 | IPv6 for starting from the network. | off | Your boot server uses IPv6. |
| **PXE Boot**<br>PXE 启动 | Starting from a PXE server in your network. | on | Disable it if the board waits for the network before it starts. |
| **HTTP Boot**<br>HTTP 启动 | Starting from a web address. | off | You have an HTTP boot server. |

### Device Manager > Debug Report

| Option | What it does | When to use it |
|---|---|---|
| **Save Debug Report with All Setup Pages**<br>保存调试报告（含全部设置页面） | Saves the log, hardware information and a picture of every page to a USB stick. Takes a minute or two. | You report a problem. Do not press anything while it runs. |
| **Save Debug Report without Setup Pages**<br>保存调试报告（不含设置页面） | The same without the pictures, at once. | You report a problem and the pages do not matter. |

### Device Manager, other pages

| Option | What it does | When to use it |
|---|---|---|
| **Secure Boot Configuration**<br>安全启动配置 | Starts only signed systems, once keys are enrolled. The board comes without keys, so it is off. | Leave it, unless you manage your own keys. The Windows drivers for these boards are test signed and do not load with it. |
| **EFI Memory Attribute Protocol**<br>EFI 内存属性协议 | A memory protection interface for boot loaders. On by default. | An older Linux stops at start with "Synchronous Exception": untick **Enable Protocol**. |
| **RAM Disk Configuration**<br>RAM 盘配置 | Makes a disk in memory; it is gone after a restart. | For tests only. |
| **Network Device List**<br>网络设备列表 | Addresses, VLAN and HTTP boot address of each network port. | You start from the network and need a fixed address. |
| **TLS Auth Configuration**<br>TLS 认证配置 | Certificates for starting from an https address. | You start over https. |

<!-- /menu:options -->

## More

- [Choosing the system at boot](choose-system.md)
- [Firmware menus and features](firmware-menus.md): screenshots, debug report, touch
- [Settings reference](settings.md): the variable behind each option
- [Windows](windows.md), [Linux](linux.md), [troubleshooting](troubleshooting.md)
