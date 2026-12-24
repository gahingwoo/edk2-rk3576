# USB 磁盘模式

[English](usb-disk-mode.md) | 简体中文

开发板把 eMMC、NVMe 硬盘或 SD 卡当作普通 USB 磁盘显示给电脑。可以用任意镜像工具写入或备份系统，支持 Windows（包括 Arm 版）、macOS 和 Linux，电脑不用装驱动。这个模式不会自己启动。

**TaishanPi 3M 的固件从 0.7.0 起有这个功能。**CM5-IO 和 ROCK 4D 还没有试过：想测试时用 `scripts/build.sh <board> --usb-disk` 编译。

| 开发板 | 接口 | 线 |
|---|---|---|
| JLCLab (LCKFB) TaishanPi 3M | 标有 `OTG+DP` 的 USB-C | USB-C 接电脑 |
| ArmSoM CM5-IO | USB-C | USB-C 接电脑 |
| Radxa ROCK 4D | 上面的 USB-A | USB-A 对 USB-A |

三块板的这个接口都有 USB 3 线路。线或电脑只有 USB 2，或者 USB 3 不能正常工作时，会自动改用 USB 2，页面上会显示当前用的是哪一种。

## 用法

1. 开机时在系统列表里选最后一项 **把板子的存储连接到电脑（USB）**。只有一个系统时没有列表：在标志画面倒计时时按 **F3**。也可以从 Device Manager > USB 磁盘模式 进入。然后选择存储。
2. 核对容量和分区，确认是要用的那个存储。
3. 备份选 **开始（只读）**，写镜像选 **开始（电脑可以写入）**。
4. 接上电脑，用你习惯的工具操作。
5. **在电脑上弹出磁盘**，开发板会自动重新启动。

不弹出直接结束：按两次 Esc（触摸屏：长按两次）。按 2 改用 USB 2。

## 写入之前

- 电脑可以清除存储上的全部内容：系统、文件，以及保存在上面的固件和 UEFI 设置。页面会说明固件和设置在不在上面。
- TaishanPi 3M 和 CM5-IO 从 eMMC 启动，ROCK 4D 从 SPI flash 启动。用没有本板引导程序的镜像覆盖固件后，板子将无法启动，但仍然可以进 MaskROM（[flash.zh-CN.md](../flash.zh-CN.md)）。
- 模式开始前固件会先保存设置，之后到重启为止不再写这个存储，以电脑写入的内容为准。
- 写入途中拔线：已经收到的数据在存储上，其余没有。重新插上再写一遍镜像。

## 速度

USB 2 最多约 40 MB/s。USB 3 下瓶颈是存储而不是线：UEFI 每次只向存储请求一块数据并等它完成。固件里 eMMC 跑 52 MHz，最多约 50 MB/s，所以写 eMMC 时 USB 3 提升不大；NVMe 硬盘提升最大。

## 开发者

SCSI、USB 和页面代码是 [edk2-extras](https://github.com/gahingwoo/edk2-extras) 里的 `UsbDiskModeDxe`，本仓库只为这一个驱动使用该子模块。本仓库负责对接：`UsbHcd.c` 旁边的 `UsbDevicePort.c`（接口、PHY、设备模式），板级库里的 `UsbDevicePortPrepare` 和 `UsbDevicePortAttached`（VBUS、CC），以及 `RkFvbDxe.c` 里变量存储的交接。`PcdUsbDevicePortConnector` 设为 0 就没有这个菜单项。

串口日志以 `UsbDiskMode:`、`Dwc3Device:` 和 `UsbDevicePort:` 开头。
