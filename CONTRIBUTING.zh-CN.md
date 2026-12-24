# 参与进来

[English](CONTRIBUTING.md) | 简体中文

在普通电脑上几分钟就能编译这个固件，而且不会把板子弄坏：芯片随时可以通过 USB 重新写入。

发现问题，或者在你的板子上某个功能可用：开一个 [issue](https://github.com/gahingwoo/edk2-rk3576/issues/new)，中文也可以。固件里的 设备管理器 > 调试报告 会把日志存到 U 盘，请一起附上。哪一页写错了，直接点 GitHub 上的铅笔图标。

## 下载和编译

需要 Ubuntu 或 Debian（WSL 也可以），x86-64 或 ARM64 电脑，3 GB 磁盘。普通的 clone 就够，其余的由脚本下载：

```sh
git clone https://github.com/gahingwoo/edk2-rk3576
cd edk2-rk3576
scripts/setup-host.sh         # 第一次运行，git pull 之后再运行：软件包、EDK2、补丁
scripts/build.sh tspi3m       # 或 cm5io、rock4d；2 到 5 分钟
scripts/package.sh tspi3m     # 映像在 out/TaishanPi3M/
```

## 测试，不需要板子

```sh
scripts/tests/run.sh          # ACPI 表、平台文件、驱动逻辑：1 分钟
```

是有意改 ACPI 表的？测试会告诉你怎样接受这个改动，见[测试说明](scripts/tests/README.md)（英文）。

## 在板子上试

先准备好这块板子的[正式版映像](https://github.com/gahingwoo/edk2-rk3576/releases/latest)，再让板子进入 MaskROM（[方法](docs/flash.zh-CN.md)）。

- **已经装了这个固件的 TaishanPi 3M、CM5-IO：**用 [Maskrom Studio](https://github.com/gahingwoo/maskrom-studio) 的“升级 UEFI 固件，保留 Windows 和设置”，选“本电脑上的映像文件”，文件是 `out/<Board>/<Board>-emmc.img`。
- **ROCK 4D，或空的 eMMC：**用 Chrome 或 Edge 打开 [flash.gahingwoo.com](https://flash.gahingwoo.com/)，选“这台电脑上的文件”。它会写入整个映像，包括新的分区表，所以不要用在已经装了系统的 eMMC 上。

**启动不了：**再次进入 MaskROM，用上面任意一种方法写回正式版。MaskROM 在芯片里，这里的任何东西都不会写它。提问时最有用的是串口输出（波特率 1500000）。

## 提交 PR

`git commit -s`，推送，向 `main` 开 PR。一个 PR 只做一件事；带着问题的草稿也可以。写明有没有在板子上跑过、哪块板；“没有上板测试”也完全可以。代码或寄存器数值来自别处（Linux、U-Boot、手册）的，写上出处。新的源文件第一行写 `SPDX-License-Identifier`。

快速测试 2 分钟；三块板子的固件约 10 分钟，编好的映像在那次运行里，可以直接刷。GitHub 繁忙时要多等一会儿。第一次提 PR 要等维护者点一下才开始检查；在自己的 fork 里（**Actions** 启用后 **build** > **Run workflow**）不用等我们。

`-s` 会加一行 Signed-off-by，意思是代码是你写的，或者你有权提交（[DCO](https://developercertificate.org/)）。忘了加？`git rebase --signoff origin/main`。提交的作者始终是你。

## 代码在哪里

| 想改什么 | 看哪里 |
| --- | --- |
| 只和一块板子有关：引脚、供电、屏幕 | `Platform/<vendor>/<board>/` |
| 菜单里的某个设置 | `Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/` |
| Windows 看到的硬件 | `Silicon/Rockchip/RK3576/AcpiTables/`，板子的 `AcpiTables/`，[ACPI](docs/dev/acpi.zh-CN.md) |
| Linux 看到的硬件 | `devicetree/mainline/`、`Silicon/Rockchip/RK3576/Drivers/FdtPlatformDxe/` |
| 系统启动前的画面 | `Silicon/Rockchip/Drivers/Vop2Dxe/`、`Silicon/Rockchip/Library/DisplayLib/` |
| 先启动哪个系统 | [edk2-extras](https://github.com/gahingwoo/edk2-extras) 的 `SystemPickerLib`；本固件自己的部分：`Silicon/Rockchip/Library/PlatformBootManagerLib/Systems.c` |
| 菜单的中英文 | 代码旁边的 `.uni` 文件；EDK2 自带的菜单在 `patches/` |

各部分怎样配合：[overview](docs/dev/overview.md)（英文）。
