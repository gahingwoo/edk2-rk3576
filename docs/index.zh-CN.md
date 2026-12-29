# edk2-rk3576

[English](index.md) | 简体中文

Rockchip RK3576 开发板的 UEFI 固件（EDK2 / TianoCore）：Radxa ROCK 4D、ArmSoM CM5-IO 和 JLCLab (LCKFB) TaishanPi 3M。

```
BootROM -> U-Boot SPL -> TF-A BL31 -> EDK2 (BL33) -> 操作系统
```

## 从一块新板子到 Windows 或 Linux

1. 先看你的板子：[Radxa ROCK 4D](boards/rock4d.zh-CN.md)、[ArmSoM CM5-IO](boards/cm5io.zh-CN.md)、[JLCLab (LCKFB) TaishanPi 3M](boards/tspi3m.zh-CN.md)。
2. 写入固件：见[刷写固件](flash.zh-CN.md)。最简单的是 [Maskrom Studio](https://github.com/gahingwoo/maskrom-studio) 和 [flash.gahingwoo.com](https://flash.gahingwoo.com/)。
3. Windows 11 23H2（三块板子都可以）：见 [Windows](windows.zh-CN.md)。
4. Linux：见 [Linux](linux.zh-CN.md)。用 Armbian 自己的 U-Boot、从启动管理器启动一次：[Armbian (U-Boot)](armbian-boot.zh-CN.md)。一块板子上有两个系统：[开机时选择系统](choose-system.zh-CN.md)。
5. 遇到问题：[故障排查](troubleshooting.zh-CN.md)、[已知问题](known-issues.zh-CN.md)。

## 下载

- 映像：[最新正式版](https://github.com/gahingwoo/edk2-rk3576/releases/latest)，或 `main` 的 [`ci` 构建](flash.zh-CN.md#滚动的-ci-构建)
- 浏览器刷机：[flash.gahingwoo.com](https://flash.gahingwoo.com/)
- 源码：[github.com/gahingwoo/edk2-rk3576](https://github.com/gahingwoo/edk2-rk3576)

## 其他页面

- [固件设置](settings-guide.zh-CN.md)：每个选项的作用，什么时候改
- [固件菜单和功能](firmware-menus.zh-CN.md)：语言、截图、调试报告、恢复全部设置、时钟、显示、触摸、给操作系统用的选项
- [板子功能对照](BOARD-FEATURES.zh-CN.md)：每块板子的构建里有什么（根据构建生成）
- [设置项参考](settings.zh-CN.md)：每个设置项、它的 UEFI 变量和各板子的默认值（自动生成）
- [图片](gallery.zh-CN.md)
- [其他 RK3576 板子](porting.zh-CN.md)：在不支持的板子上装这个固件
- 开发文档：[编译](dev/building.zh-CN.md)、[架构](dev/architecture.zh-CN.md)、[映像布局](dev/image-layout.zh-CN.md)、[硬件](dev/hardware.zh-CN.md)、[ACPI](dev/acpi.zh-CN.md)、[测试](dev/testing.zh-CN.md)、[发布](dev/releasing.zh-CN.md)

## 相关项目

| 仓库 | 内容 |
|---|---|
| [woa-rockchip](https://github.com/gahingwoo/woa-rockchip) | Windows 驱动和 WinPE 安装映像 |
| [wddm-mali](https://github.com/gahingwoo/wddm-mali) | Mali GPU 的 Windows GPU 和显示驱动 |
| [woa-rockchip-npu](https://github.com/gahingwoo/woa-rockchip-npu) | Windows NPU 驱动和 charsiu 大模型运行时 |
| [maskrom-studio](https://github.com/gahingwoo/maskrom-studio) | 桌面程序：写固件、不用 U 盘装 Windows、恢复 Armbian 或出厂系统 |
| [edk2-webflash](https://github.com/gahingwoo/edk2-webflash) | flash.gahingwoo.com 网页刷机工具 |
