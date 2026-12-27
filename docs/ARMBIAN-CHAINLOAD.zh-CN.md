# 一次性启动 Armbian 自己的 U-Boot（"Armbian (U-Boot)"）

[English](ARMBIAN-CHAINLOAD.md) | 简体中文

只是想用、不需要构建？请看用户指南：[Armbian (U-Boot)](armbian-boot.zh-CN.md)。

启动管理器里 **Armbian (U-Boot)** 启动项的开发说明。已在 JLCLab (LCKFB) TaishanPi 3M 上板测（插着卡的正常启动、一次性启动 Armbian、
重启和断电后回到 UEFI）。ROCK 4D 和 CM5-IO：
2026-11-27 上板测过（从 SD 卡单次启动 Armbian，请求被清掉，重启回到 UEFI 和 Windows）。

## 它做什么

选中这个启动项后，下一次启动会运行 Armbian 自己的 U-Boot，由它执行 Armbian 的 `boot.scr`，使用 Armbian 的内核和设备树。
之后的每一次启动（重启、断电、崩溃、U-Boot 卡住后断电）都回到本固件。

| 目标 | 做法 |
|---|---|
| 启动管理器里一个选项 | 启动项 `Armbian (U-Boot)`，应用程序 `ArmbianOnce.efi` |
| 只生效一次 | SPL 在加载任何东西之前擦掉请求并读回确认 |
| 用 Armbian 的 DTB、U-Boot 和内核 | SPL 加载 Armbian 的 FIT（它的 BL31、U-Boot、U-Boot DT）；这次启动不运行 EDK2 |
| Armbian 那边什么都不改 | 从 Armbian 放的位置读它的 FIT，或每次使用时从 Armbian 的文件复制 |
| 改动小 | 一个 SPL 补丁（一个新文件，约 260 行）、一个 EDK2 应用、一个启动项 |

## 为什么把请求放在 eMMC 上

在这些板子上，芯片里没有任何东西能熬过一次复位：TF-A 的 PSCI SYSTEM_RESET 会让电源管理芯片给 SoC 断电重上电，
GRF 寄存器、PMU SRAM、DRAM 和 RTC 实测都会丢失内容。一个 eMMC 扇区什么都能熬过，EDK2 本来就写 eMMC，SPL 本来就读它。

## 磁盘上的布局

eMMC 用户区，512 字节扇区：

| 扇区 | 内容 | 由谁写 |
|---|---|---|
| 64 | idbloader（DDR 初始化 + SPL） | 刷写 |
| **0x3FFF（16383）** | **请求记录** | ArmbianOnce；由 SPL 擦除 |
| 0x4000（16384） | 固件 FIT（BL31 + EDK2 + DTB + nvdata） | 刷写 |
| **0x10000..0x17FFF（32..48 MiB）** | **槽位：Armbian FIT 的副本** | ArmbianOnce，只在 Armbian 不在 SD 卡上时 |
| 0x20000（64 MiB） | `package.sh` 布局里的第一个分区（TaishanPi 3M 上是 Windows ESP） | |

0x3FFF 扇区在所有 Rockchip 启动介质上都处于 idbloader 和 FIT 之间的全零空隙里，`package.sh` 生成的映像也把它写成零，
所以刷写会清掉请求。如果有 `firmware`（类型 `8DA63339-0007-60C0-C436-083AC8230908`）以外的分区和槽位重叠，ArmbianOnce 拒绝使用槽位。

记录格式（`Silicon/Rockchip/Include/ArmbianOnce.h`，SPL 里的 `struct ao_request`）：

| 偏移 | 字段 |
|---|---|
| 0 | `"ARMBONCE"` |
| 8 | 版本，1 |
| 12 | 目标：1 SD 卡 0x4000 处的 FIT；2 eMMC 槽位；3 eMMC 0x4000 处的 FIT |
| 16 | 槽位扇区（目标 2 时为 0x10000，否则为 0） |
| 20 | 保留 |
| 24 | 给 U-Boot 的命令，以 NUL 结尾，484 字节；为空时用 SPL 自带的。不带 `ArmbianCommand/1` 的 SPL 会忽略它 |
| 508 | 第 0..507 字节的 CRC-32（IEEE，`crc32(0, ...)` / `CalculateCrc32`） |

## SPL 这边

`uboot/v2026.10/0001-rockchip-spl-boot-another-U-Boot-FIT-once-on-request.patch` 新增
`arch/arm/mach-rockchip/spl-armbian-once.c` 和 `CONFIG_SPL_ROCKCHIP_ARMBIAN_ONCE`，用的是弱钩子
`board_spl_mmc_get_uboot_raw_sector()` 和 `spl_perform_board_fixups()`。

TaishanPi 3M 的 SPL 是主线 U-Boot v2026.10，配 Armbian 的 `lckfb-tspi-3m-rk3576_defconfig` 和 DTS、DDR 程序 v1.08，
启动顺序是先 SD 卡。`scripts/build-spl.sh tspi3m` 从固定的输入（U-Boot 标签和提交、`uboot/v2026.10/tspi3m/` 里的板级文件、
补丁、按 SHA-256 校验的 armbian/rkbin DDR 程序）构建出 `out/TaishanPi3M/idbloader.img`，`package.sh` 会优先使用它。CI 会运行这个脚本。

每次启动时，在它尝试的第一个 MMC 设备上，SPL 会：

1. 找到 eMMC，记下它 0x4000 处的 FIT 是不是固件的（`/images/edk2`）；
2. 读 0x3FFF 扇区；如果是有效请求，就清零并读回，清零没成功就启动固件；
3. 按板子的顺序（先 SD，再 eMMC）逐个设备：
   - 请求 SD 卡：如果卡上的 FIT 不是固件，就用它，否则启动固件；
   - 请求 eMMC 槽位或 eMMC FIT：跳过 SD 卡，加载一次槽位或 eMMC FIT；第二次轮到 eMMC 时启动固件；
   - 没有请求：如果 eMMC 上有固件，就跳过 SD 卡上的外来 FIT（否则插着 Armbian 卡时每次都会从卡启动）。
     eMMC 上没有固件时，卡照常启动，可以当救援卡；
4. 只在外来路径上，把加载的 U-Boot 的 DT 里的 `/config/bootcmd` 设为
   `setenv bootmeths script extlinux; bootflow scan -lb`，后面再加 5 秒后重启，找不到系统的 U-Boot 不会停在提示符（`CONFIG_SPL_ROCKCHIP_ARMBIAN_ONCE_BOOTCMD`；留空即禁用）。见 R2。请求里有命令时改用它（补丁 0005）。

哈希校验失败的 FIT 会被跳过，所以损坏的 Armbian FIT 最后会启动固件。

## EDK2 这边

`Silicon/Rockchip/Applications/ArmbianOnce` 编译进设置了 `RK_ARMBIAN_ONCE_ENABLE` 的板子（TaishanPi 3M、ROCK 4D、CM5-IO）。
每次启动，磁盘连接之后，`PlatformBootManagerLib` 会连接 SD 控制器并调用 `ArmbianOnceProbe()`（`ArmbianOnceLib`）。
当 SPL 支持请求，并且在 SD 卡、eMMC（固件在 SD 卡上时）、USB 或 NVMe 盘的 0x4000 扇区，或已经在 eMMC 槽位里，
有一个 arm64 U-Boot FIT（`os = "u-boot"`、`arch = "arm64"`，没有其他架构的镜像），而且某个已连接的磁盘上有 U-Boot 能启动的系统时，列出这个启动项。
系统是指任一卷的 `/` 或 `/boot` 里有 `boot.scr`、`boot.scr.uimg` 或 `extlinux/extlinux.conf`，或者固件打不开的 ext、btrfs 文件系统
（edk2-extras 的 `BootEntryLib`）。Armbian 删掉后槽位里的 U-Boot 还在，所以只看 U-Boot 不够。默认系统是 Armbian 时最多等慢速磁盘 3 秒。
否则删除对应的 Boot#### 变量。加载地址不在 RK3576 DRAM 里的 U-Boot（别的 SoC）不列出。U-Boot 在 SD 卡上时，
启动项叫 `SD card U-Boot (<系统>)`，`<系统>` 取自卡上的 `/etc/armbian-release`（`Armbian VERSION DISTRIBUTION_CODENAME`）
或 `os-release` 的 `PRETTY_NAME`，都没有时叫 `SD card U-Boot`；其他位置叫 `Armbian (U-Boot)`。名字变了会重写。没插卡时只读 eMMC 的一两个扇区；找到 U-Boot 后再打开几个文件。

系统列表和启动设置里显示的是所在的盘："Armbian (NVMe)"，后面是 "通过 U-Boot"（`PlatformArmbianName()`）。
这就是 U-Boot 会启动的那块盘：它的 Rockchip 板子的 `boot_targets` 是 `mmc1 mmc0 nvme scsi usb`；在一块盘上，
`bootflow scan` 只看带 legacy boot 属性的分区，没有时只看第一个（`BootEntryUBootStarts()`）。有 `armbianEnv.txt`、`armbian-release`
或 `armbi*` 标签才叫 "Armbian"，否则叫 "Linux"。前面还有一块 U-Boot 可能启动的盘时，保留原来的名字。

每块盘一个启动项（`ArmbianPlan.h`，`ApEntries()`），盘写在可选数据里。应用程序把命令写进请求：
`setenv boot_targets mmc1; bootflow scan -lb`，然后是提示和重启，所以 U-Boot 不会接着去看别的盘。
SD 卡是 `mmc0` 还是 `mmc1`，不同板子、不同 U-Boot 版本都可能不一样（TaishanPi 3M 和 CM5-IO 是 `mmc1`，ROCK 4D 是 `mmc0`），
所以编号从将要运行的那个 FIT 的设备树 `/aliases` 里读。优先用所选盘自己的 U-Boot，其次是槽位里的。
`DefaultArmbianDrive` 记住默认 Armbian 在哪块盘上。SPL 不带 `ArmbianCommand/1` 时和以前一样只有一项，日志里会说明。

在文件系统里搜索 `u-boot-rockchip.bin` 不属于这个检查（每次启动都做太慢），所以只装在 eMMC 分区里的 Armbian，
要等槽位填过之后才有这个启动项。

这个启动项不是 active 的（启动顺序不会选到它），没有热键，除非它是默认系统，否则不会在 BootOrder 最前。任何磁盘上都没有 Windows 时，它是 active 的，排在网络以外的所有启动项后面：别的都启动不了时，就启动这个唯一的系统。只在有变化时才写变量。
也可以通过 BootNext 选它（从经本固件启动的 Linux 里 `efibootmgr -n`，并打开 "Save OS Variable Changes to eMMC"）。

应用程序：

1. 只有 64 扇区（eMMC 或 SD 卡）上的 SPL 带有 `ArmbianOnce/1` 标记时才继续，这样旧 SPL 不会遇到遗留的请求；
2. 选择目标：SD 卡 0x4000 扇区上的外来 FIT（1）；固件在 SD 卡上时 eMMC 0x4000 扇区上的外来 FIT（3）；
   否则把 Armbian 的 FIT 复制到 eMMC 槽位（2），来源依次是另一块盘（USB、NVMe）的 0x4000 扇区，或任何能读的文件系统上
   最新的 `/usr/lib/linux-u-boot-*/u-boot-rockchip.bin`（固件带有 Ext4Dxe）偏移 `(0x4000 - 64) * 512` 处。
   FIT 长度由各镜像的 `data-offset`/`data-position` 和 `data-size` 算出。槽位内容不同时才写，每一块都读回校验；
3. 写入记录，读回，然后重启。

任何失败都在写记录之前停下，并说明原因。

## SPI NOR 板子（Radxa ROCK 4D）

ROCK 4D 的 SPL 和固件 FIT 在 SPI NOR 上（idblock 0x8000，FIT 0x60000），启动顺序是 `"same-as-spl"`，然后 SD 卡。
SPL 不方便写 SPI NOR，所以请求放在 SD 卡的 0x3FFF 扇区。两个开关，默认都关：

- SPL `CONFIG_SPL_ROCKCHIP_ARMBIAN_ONCE_SD_REQUEST`（`uboot/v2026.10/0002-rockchip-spl-armbian-once-a-request-on-the-SD-card.patch`）：在 SD 卡上读取并擦除记录，
  只接受目标 1。有请求时 `spl_spi_get_uboot_offs()` 返回 0（那里没有 FIT；`SPL_RAW_IMAGE_SUPPORT` 关闭时 SPL 会转向 SD 卡）。
  没有请求时偏移为 `CONFIG_SYS_SPI_U_BOOT_OFFS`（0x60000）。擦除后卡上没有 U-Boot FIT：SPL 启动固件。
- EDK2 `PcdArmbianOnceRequestOnSd`（RockchipPkg.dec）：在 SPI NOR（0x8000..0x5FFFF）里找 SPL 标记，只在 SD 卡 0x4000
  扇区找 FIT，把请求写到 SD 卡 0x3FFF 扇区。没有槽位，也不复制：Armbian 卡的 0x10000 扇区在它的根分区里。

`boards/rock4d.conf` 让 `build-spl.sh` 用 U-Boot v2026.10 自带的 `rock-4d-rk3576_defconfig` 和 DT，加上两个补丁、
该分支的 `rock4d/spl.config`（v1.12 板子的 XMC 闪存、`SPL_MMC_WRITE`、两个开关）和 DDR 程序 v1.09 构建。
它会替换每个 ROCK 4D 映像带的 SPL；2026-11-27 已在板子上启动过。

## 用这种方法能启动什么

主线 `spl_load_simple_fit()` 能加载的任何 FIT：TF-A 作为 `firmware`，U-Boot 和可选的 OP-TEE（`os = "tee"`，作为 BL32 传递）
作为 loadables，一个 U-Boot DT，SHA-1/SHA-256/CRC-32 哈希，外部或内嵌数据都可以。运行的是 FIT 自己的 BL31。

| 里面的 U-Boot | 能不能用 |
|---|---|
| 主线（TaishanPi 3M 的 Armbian edge 和 vendor，CM5-IO 的 edge） | 能：同样的标签、defconfig、DTS 和 DDR 程序，所以拿到的交接信息正是它期望的（PMU1 GRF OS_REG2..5 里的 DRAM 大小、DDR_MEM ATAG、`u-boot,spl-boot-device`） |
| 为别的 DDR 程序构建的 | 应该能（格式相同） |
| Rockchip vendor U-Boot 2017.09 next-dev 及其分支 | 不支持（需要 vendor SPL 的 ATAG 和布局） |
| Radxa `next-dev-v2024.10`（CM5-IO vendor 分支） | 基于主线；无结果记录 |
| 需要自己的 TPL/SPL 状态（Falcon、VBE、安全启动密钥） | 不支持 |

## 支持情况

| Armbian 在哪里 | SPL 从哪里加载 Armbian 的 U-Boot | 状态 |
|---|---|---|
| SD 卡，固件在 eMMC | SD 卡 0x4000 扇区，原地 | 主要场景，TaishanPi 3M，已上板 |
| eMMC，固件在 SD 卡（SPL 在 eMMC） | eMMC 0x4000 扇区，原地 | 支持 |
| USB 盘 | eMMC 槽位，每次使用时复制 | 支持，前提是 Armbian 的 U-Boot 能在 USB 上找到 `boot.scr`；用 USB-A（U-Boot 里没有 FUSB302 驱动） |
| NVMe | eMMC 槽位，同 USB | 和 USB 是同一条代码路径（TaishanPi 3M 没有 M.2） |
| 和固件同一块 eMMC 上的分区 | eMMC 槽位，每次使用时从 `u-boot-rockchip.bin` 复制 | 支持；Armbian 绝不能把引导程序写到那里（R5） |
| 和固件 FIT 同一块盘的 0x4000 | 不可能 | |
| ROCK 4D：SD 卡，固件在 SPI NOR | SD 卡 0x4000 扇区 | 2026-11-27 上板测过；不支持 USB/NVMe（没有 eMMC 槽位） |
| CM5-IO：SD 卡，固件在 eMMC | SD 卡 0x4000 扇区，请求写在 eMMC 上 | 2026-11-27 上板测过（`build-spl.sh` 构建的 SPL v2026.10） |

Armbian 只有在 `FORCE_UBOOT_UPDATE=yes` 或 `armbian-install` 时才把引导程序写到盘上，所以 Armbian 卡 0x4000 处的 FIT
是最后一次放上去的那个，ArmbianOnce 原样使用。

## 风险

- **R1**：eMMC 上有固件时，插在卡槽里的 Armbian SD 卡不会再自动启动。eMMC 上没有固件时它仍可用于救援。
- **R2**：这条路径上 Armbian 的启动命令被替换了。不替换时，Armbian 的 U-Boot 会通过它的 EFI 启动管理器启动 eMMC 上的
  Windows Boot Manager 然后卡住。通过 U-Boot 走 EFI 启动的 Armbian 映像用这种方法启动不了。把 Kconfig 字符串留空即可保留 Armbian 自己的 `bootcmd`。
- **R3**：有请求时 SPL 会写一个 eMMC 扇区；写到一半断电会留下 CRC 错误的扇区，即视为没有请求。
- **R4**：槽位只对照分区表检查；本项目提供的所有布局里 32 到 48 MiB 都没有使用。
- **R5**：在同一块 eMMC 上运行 `armbian-install`、`armbian-config` 的引导程序更新或 `FORCE_UBOOT_UPDATE=yes`，会覆盖 64 扇区的固件。
- **R6**：Armbian 的 U-Boot 卡住时需要断电，下一次启动是固件。
- **R7**：SPL 每次启动都会初始化 eMMC，固件在 SD 卡上时也一样（几毫秒）。
- **R8**：在 TaishanPi 3M 上，Windows 设置的 BootNext 在复位后不保留（见[硬件](dev/hardware.zh-CN.md#jlclab-lckfb-taishanpi-3m)），
  所以只能从启动管理器"重启进 Armbian"。

## 构建

```bash
scripts/build.sh tspi3m
scripts/build-spl.sh tspi3m     # 第一次会把 U-Boot v2026.10 克隆到 third_party/u-boot
scripts/package.sh tspi3m       # 会使用 out/TaishanPi3M/idbloader.img
```

`UBOOT_DIR` 和 `RKBIN_DIR` 可以指向已有的 U-Boot 克隆和 DDR 程序目录。不运行 `build-spl.sh` 时映像用
`binaries/idblock_tspi3m.bin`，启动项会提示 SPL 不支持。

升级 U-Boot：把 `uboot/v2026.10` 复制成新版本，从 Armbian 的 `patch/u-boot/<版本>` 更新板级文件，rebase 补丁
（它只改 `arch/arm/mach-rockchip/{Kconfig,Makefile}` 并新增一个文件），再改 `boards/tspi3m.conf` 里的
`SPL_UBOOT_TAG`、`SPL_UBOOT_COMMIT`、`SPL_PATCH_DIR`、`SPL_BOARD_DIR`。
