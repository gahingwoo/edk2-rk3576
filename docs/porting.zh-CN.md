# 其他 RK3576 板子

[English](porting.md) | 简体中文

怎样把这个固件装到不在支持列表里的 RK3576 板子上。脚本会生成板子的文件，和电路有关的东西全部关着；你一次打开一样，试一样。不需要懂 EDK2。

**动手之前：** 引脚错了可能让输出短路，电压错了可能烧毁板子。每个值都要来自这块板子自己的原理图或设备树，不要照抄相似的板子。电源芯片（PMIC）放到最后，或者不碰。

## 需要什么

- 能跑 1500000 波特、3.3 V 电平的串口模块，接到板子的调试引脚（地、TX、RX）。不要接模块的电源脚。参数：1500000 8N1。
- 进入 MaskROM 的办法：按键，或两个焊盘。**先试一次**：电脑上要出现 USB 设备 `2207:350e`。MaskROM 在芯片里，所以固件起不来也总能重写（[刷写固件](flash.zh-CN.md)）。
- 板子在主线 Linux 里的设备树：`arch/arm64/boot/dts/rockchip` 里的 `rk3576-*.dts`。主线没有这块板子时，另一个选择是厂商内核里的文件。能找到原理图更好。
- 板子上现有系统的备份，或厂商的映像。
- Ubuntu 或 Debian，3 GB 空间（[编译](dev/building.zh-CN.md)）。

## 生成板子并编译

```bash
git clone https://github.com/gahingwoo/edk2-rk3576
cd edk2-rk3576
scripts/setup-host.sh

scripts/new-board.py "NanoPi M5" --vendor FriendlyElec --medium spi --dts rk3576-nanopi-m5
scripts/build.sh nanopim5
scripts/package.sh nanopim5        # 输出到 out/NanoPiM5/
```

名字只是例子。`--medium` 是固件放在哪里：`emmc`、`sd` 或 `spi`（16 MB 的 SPI NOR）。`--dts` 可以是 Linux 内核里的名字，也可以是一个文件；不写的话，Linux 拿到的是一份最小的设备树。

```bash
scripts/new-board.py --check nanopim5
```

会列出还没定下来的值：文件、行号、要查什么。它还会把设备树里提到的引脚全部打印出来，格式就是文件里要填的格式。每个待定的值都有 `NEW-BOARD[步骤]` 标记，对应下面的步骤。填好一个值，删掉标记，编译、写入、测试，再做下一个。

默认关着、等你打开的：所有电源、复位、LED 和风扇引脚，电源芯片，以太网，PCIe，时钟芯片。CPU 保持启动时的频率。默认开着的：串口、SD 卡槽、eMMC（用 `--medium emmc` 时）、HDMI 和 USB 控制器。

把 `out/` 里的映像[整个写入](flash.zh-CN.md#写入完整映像)板子；SPI NOR 照 [ROCK 4D](flash.zh-CN.md#radxa-rock-4d) 的命令写。这会清掉原来的内容。

## 1. 串口输出

**成功的样子：** 依次看到 `DDR` 相关的几行、`U-Boot SPL`、`BL31`，然后是 `Board:` 加你的板子名字。

| 看到什么 | 查什么 |
|---|---|
| 什么都没有 | TX 和 RX 接反；波特率 1500000；调试口必须是 UART0。还能进 MaskROM 吗？能的话，板子是从别处启动了，或者根本没启动：查 `--medium`。 |
| 停在 `DDR` | 内存初始化代码不适合这块板子的内存。换成为这块板子编译的 SPL，见下面。 |
| 有 `U-Boot SPL`，然后报错 | SPL 找不到固件。固件要在扇区 16384（eMMC、SD）或 0x60000（SPI NOR）：写入整个映像。 |
| 停在 `BL31` 之后 | 换成[调试版](dev/building.zh-CN.md)（两个脚本都加 `BUILD_TARGET=DEBUG`），把日志发给我们。 |

**自己的 SPL：** U-Boot 有 `generic-rk3576_defconfig`，也有几块板子的配置。编译时关掉 `CONFIG_SPL_GZIP`，把得到的 `idbloader.img` 填到 `boards/<id>.conf` 的 `IDBLOCK_OVERRIDE`。

然后填 LED 引脚：这是第一个能用眼睛确认的引脚。

## 2. 存储和菜单

倒计时的时候在终端里按 Esc，菜单就出现在终端里。

**成功的样子：** 改一个设置并保存，断电再开机还在；启动管理器里能看到 eMMC，或装了系统的 SD 卡。

- 没有 SD 卡：卡槽可能有单独的电源引脚。没有 eMMC：`RK_EMMC_ENABLE` 是 TRUE 吗？
- 把 `EMMC_BYTES` 设成这块板子出售的最小 eMMC。

## 3. 显示

先做 HDMI，屏幕面板以后再说。**成功的样子：** 出现标志画面。

- 黑屏：找控制接口 5 V 或电平转换的引脚，它常常只在原理图里有。换一台 1080p 显示器和另一根线试试。
- 日志里带 `Hdmi` 的行会说有没有检测到显示器、有没有读到它的数据。

## 4. USB

**成功的样子：** 键盘能操作菜单，U 盘出现在启动管理器里。

- 都没反应：先查接口的 5 V 引脚，再查集线器的复位或电源引脚。
- 只有 USB 2.0 设备能用：查 `PcdComboPhy1ModeDefault`。
- 不要在这里打开 USB-C 口的 5 V。插着充电器时，两个电源会顶在一起。

## 5. 以太网

填好引脚（`eth0m0` 或 `eth0m1`）、PHY 的复位引脚和延迟，再把 `RK3576_GMAC_ENABLE` 改成 TRUE。**成功的样子：** 日志里有链路，菜单里能拿到地址（Device Manager，Network Device List）。

- 找不到 PHY：查复位引脚，或它的 25 MHz 时钟（`ethm0_clk0_25m_out`）。
- 有链路但拿不到地址：是延迟。`phy-mode = "rgmii-id"` 时 `PcdGmac0TxDelay` 填 0，否则填设备树里的 `tx_delay`。

## 6. Linux

从 U 盘启动一个较新的 ARM64 Linux（[Linux](linux.zh-CN.md)）。**成功的样子：** 到达桌面或登录提示；屏幕上没有的话，看同一个串口。

- 很早就停住：在内核命令行加上 `earlycon`。
- 固件里能用、Linux 里不能用，或者反过来：Linux 只看设备树，也就是 `devicetree/mainline/<名字>-uefi.dts` 和它包含的文件。固件里填的引脚对它没有作用。

## 7. Windows

RK3576 能运行 Windows 11（最高 23H2）和 Windows 10。以太网能用以后，去掉 `AcpiTables/Dsdt.asl` 里 `Gmac0.asl` 前面的 `//`。然后用 woa-rockchip 的 U 盘和[安装说明](https://github.com/gahingwoo/woa-rockchip/blob/main/docs/INSTALL.zh-CN.md)，驱动用适合任何 RK3576 板子的那一组：驱动包的 `boards` 文件夹里要有 `rk3576.txt`。

```bat
rem Windows 在 W: 上，还没有运行
install.cmd W:\ rk3576
rem 或者在运行中的 Windows 里，用管理员身份，然后重启
install.cmd /online rk3576
```

之后可以用 [Rockchip Tools](https://github.com/gahingwoo/rockchip-tools) 查看驱动、温度和更新。**成功的样子：** 进入桌面，设备管理器里有显卡。

- 停在标志画面或蓝屏：把最后打开的那一项关掉。
- 安全启动必须关闭：驱动用的是测试签名。

## 8. 其他硬件

一次一样，依据原理图：

- **PCIe、NVMe：** 先填插槽的电源和复位引脚，再开 `RK3576_PCIE_ENABLE`。
- **风扇：** 先填引脚，再把 `PcdPwmFanSpeedDefault` 设成 100。风扇会全速转。
- **时钟芯片：** `RK_RTC8563_ENABLE` 和 `RK_I2C_ENABLE`。
- **Wi-Fi、触摸、耳机、USB-C、屏幕面板：** 每样都要写一小段代码，`Platform/LCKFB/TaishanPi3M` 里都有可以照着写的例子。
- **电源芯片：** 先读板子的 `.dsc` 里 `PcdRk806I2cBase` 上面的说明，它只适用于一种芯片的一种接法。不设置板子也能运行，只是关机后可能不断电，Windows 也不能用 NPU。

## 把板子交给我们

能用了，哪怕只有一部分？带上脚本生成的文件，开一个[拉取请求](https://github.com/gahingwoo/edk2-rk3576/blob/main/CONTRIBUTING.zh-CN.md)，并写明：

- 按步骤写哪些能用、哪些不能；
- 一次完整启动的串口日志；
- 每个引脚的出处（原理图页码或设备树行号）；
- 板子出售的最小 eMMC。

我们会把它加进构建、测试和文档。卡住了？开一个 [issue](https://github.com/gahingwoo/edk2-rk3576/issues/new)，附上日志和 `--check` 的输出。

## 其他芯片

RK3588 板子有自己的固件：[edk2-porting/edk2-rk3588](https://github.com/edk2-porting/edk2-rk3588)，已经支持很多板子。在那上面的 Windows 里用 `install.cmd /online rk3588`。RK3566 没有这样通用的办法：这个脚本和驱动包都不支持。
