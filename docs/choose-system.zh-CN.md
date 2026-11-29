# 开机时选择系统

[English](choose-system.md) | 简体中文

适用于装了两个系统的板子：Windows 和 Armbian（比如用 Maskrom Studio 一起装的），或者两个 Windows
（eMMC 上的 Windows 10 和 NVMe 上的 Windows 11）。需要 [0.6.0](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.0) 或更新的固件。

## 开机时

固件找到两个或更多系统时，会把它们列出来 3 秒：

```
Choose the system to start

  > 1. Windows 10 (eMMC)          (default)
    2. Armbian (U-Boot)
```

- 上下键（触摸屏上滑动）选择，Enter（轻点）启动。数字键 1 到 9 直接启动对应的系统。按任意键会停止倒计时。
- Esc（双指）打开设置和启动管理器，和平时开机一样。
- 什么都不按就启动默认系统。

在这里选择只启动这一次，下次开机仍然默认启动原来的系统。只有一个系统时不显示列表。

## 修改默认系统

1. 开机时按 Esc 或 F2（触摸屏上双指）。
2. 打开 **RK3576 Platform Configuration**，**Boot**。
3. **Default Boot Entry**（默认启动项）：Remembered（你移到启动顺序最上面的启动项；还没移过时，是这个固件第一次启动时启动顺序里最前的 Windows）、按盘选的
   Windows（eMMC、NVMe、SD 卡、USB），或 **Armbian (U-Boot)**。
4. **OS Selection Timeout**（系统选择等待时间）：列表显示的秒数，0 到 30。设为 0 不显示列表，默认系统在平时的倒计时后启动。
5. 按 F10 保存，下次开机生效。

Maskrom Studio 同时安装 Windows 和 Armbian 时会设置这两项。

## 说明

- 只有固件找得到 Armbian 的 U-Boot 时才能选 Armbian (U-Boot)（见 [Armbian (U-Boot)](armbian-boot.zh-CN.md)）。
  找不到时按 Remembered 处理。
- 一次只认一个 Armbian：SD 卡和 eMMC 上都有 Armbian 时，列表里仍然只有一项 Armbian (U-Boot)，用的是 SD 卡上的 U-Boot，它通常也会启动 SD 卡上的系统。要启动 eMMC 上的 Armbian，先拔掉 SD 卡。
- 操作系统要求的重启（"重启到"、BootNext）直接启动目标，不显示列表。
- 安装 Windows 期间不显示列表，也不把 Armbian 当默认系统启动，这样 Windows 安装才能完成。固件根据 FAT 卷上的
  `\sources\boot.wim`（Windows 安装盘或 WinPE，也包括一直插着的 U 盘）或 `\EFI\Rockchip\os-setup-pending`
  （Maskrom Studio 在 Windows 安装完成前放在 Windows 的 ESP 上）来判断。
- 给工具用的变量：见[设置项参考](settings.zh-CN.md)。
