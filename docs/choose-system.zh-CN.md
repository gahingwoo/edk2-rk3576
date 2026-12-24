# 开机时选择系统

[English](choose-system.md) | 简体中文

适用于装了两个系统的板子：Windows 和 Armbian（比如用 Maskrom Studio 一起装的），或者两个 Windows
（eMMC 上的 Windows 10 和 NVMe 上的 Windows 11）。选择列表需要 [0.6.0](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.0) 或更新的固件；启动设置、列表里多出的两项和中文界面需要 [0.6.1](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.1)。
插着 Windows 安装盘时也显示列表，需要 [0.6.3](https://github.com/gahingwoo/edk2-rk3576/releases/tag/0.6.3)；更早的固件要先拔出安装盘。

## 开机时

固件找到两个或更多系统时，会把它们列出来 3 秒：

```
Choose the system to start

Windows 10 (eMMC) starts in 3 s

  1  Windows 10 (eMMC)  default
  2  Armbian (NVMe)  via U-Boot

  3  Windows 10 (eMMC)  no graphics driver, once
  4  Setup
  5  Connect this board's disks to a computer (USB)
```

- 用上下键和 Enter，或数字键 1 到 9，启动对应的一项；轻点或点击它也可以。按键、手指碰屏幕或移动鼠标会停止倒计时。
- “不使用显卡驱动，仅一次”（0.6.4 之后的版本才有）用于因显卡驱动停止响应的 Windows：这次启动用 Windows 自带的基本显示驱动，下次又用显卡驱动。只有一个 Windows、没有列表时，在 RK3576 平台配置 > ACPI / 设备树 里把“Windows 使用显卡驱动”设为“仅下次启动关闭”。
- Esc（双指）打开设置和启动管理器，和平时开机一样。
- 屏幕够大时，列表上方有板子的名称、固件版本和项目网页的二维码。
- 什么都不按就启动默认系统。

在这里选择只启动这一次，下次开机仍然默认启动原来的系统。那个系统自己重启（例如更新后）时也一样。想回到上次运行的系统，在启动设置里开启**再次启动上次的系统**；固件分不清重启和开机，所以关机再开机也会回到它。只有一个系统时不显示列表。

## 修改默认系统

1. 开机时按 Esc 或 F2（触摸屏上双指），或者在列表里选“设置”。
2. 打开 **启动设置**（Boot Settings）。它是首页和启动维护管理器的第一项，RK3576 平台配置 > 启动 里也有它的入口。
3. **开机方式**：快速启动（列出系统）或常规启动（不列出）。
4. **默认系统**：列表里的一个系统，也就是启动顺序里的第一个，所以在 **高级启动选项** > 更改启动顺序 里改顺序也会改变它。
5. **选择菜单等待时间**：列表显示的秒数，1 到 30。
6. 按 F10 保存，下次开机生效。

Maskrom Studio 同时安装 Windows 和 Armbian 时会设置默认系统和等待时间。

## 说明

- 选中的系统启动不了时，屏幕上会有一句话说明。按任意键回到列表。
- 默认系统的硬盘没有连接时，启动下一个找得到的 Windows。默认系统仍然记着，硬盘接回来就恢复。
- eMMC 或 NVMe 硬盘上被替换掉的系统，下次开机时它的启动项会被删除。U 盘和 SD 卡上系统的启动项一直保留，拔掉时也保留。
  手动删除：设置里的 启动维护管理器 > 高级启动选项 > 删除启动选项。
- 只有固件找得到 Armbian 的 U-Boot，并且已连接的盘上有 Armbian 时，才能选 Armbian (U-Boot)
  （见 [Armbian (U-Boot)](armbian-boot.zh-CN.md)）。找不到时按 Remembered 处理。所有盘上都没有 Windows 时，别的都启动不了就启动它。
- 名字里写着 Armbian 在哪块盘上：SD 卡、eMMC、NVMe 或 USB。别的 Linux 显示为 Linux。固件分不清是哪块盘时显示 Armbian (U-Boot)；启动管理器里始终是这个名字。
- 一次只认一个 Armbian：SD 卡和 eMMC 上都有 Armbian 时，列表里仍然只有一项 Armbian，用的是 SD 卡上的 U-Boot，它通常也会启动 SD 卡上的系统。要启动 eMMC 上的 Armbian，先拔掉 SD 卡。
- 操作系统要求的重启（"重启到"、BootNext）直接启动目标，不显示列表。
- 安装 Windows 期间不显示列表，启动提示上方会有一行说明。指的是板子正在启动 Windows 安装盘（带
  `\sources\boot.wim` 的卡或 U 盘），或者 `\EFI\Rockchip\os-setup-pending` 还在
  （Maskrom Studio 在 Windows 安装完成前放在 Windows 的 ESP 上）。
- 只是插着没用的 Windows 安装盘，会在列表里多出一项 "Windows installer (SD)"。用完请拔出：它插着的时候，
  Armbian 不会作为默认系统启动。
- 给工具用的变量：见[设置项参考](settings.zh-CN.md)。
