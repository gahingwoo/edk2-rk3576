# 测试

[English](testing.md) | 简体中文

## CI 检查什么

`.github/workflows/build.yml` 在每次 push 到 `main` 和每个 pull request 上构建所有板子，并检查每个 SD 和 eMMC
映像里的变量存储是否在 `package.sh` 预期的位置。它不在硬件上运行任何东西。`main` 构建成功后会替换 `ci` 预发布版。

文档也要检查。`docs.yml` 运行 `scripts/check-docs --edk2`（相对链接、反引号里的仓库路径、Pcd 和 DEFINE 名字、
长破折号和短破折号）和 `scripts/gen-docs --check`（`<!-- generated:NAME -->` 和 `<!-- /generated -->` 之间的内容，
来自 `boards/*.conf`、`scripts/package.sh` 和 `RK3576.fdf`）。`build.yml` 的 `docs-generated` 任务检查根据各板子
`features.json` 生成的部分，以及构建出的映像里设置所在的扇区。检查失败时，运行 `scripts/gen-docs`（用
`--features <目录>` 指向放着 `features.json` 的目录，比如 `gh run download` 下载的），然后提交结果。

## 在板子上

每种板子只有一块。结果写在合并提交里（"Board-verified on the TaishanPi 3M on <date>: ..."）和正式版说明里
（"How it was tested"）。经常把几个分支合在一个 `test-all-<date>` 映像里一起在 JLCLab (LCKFB) TaishanPi 3M 上跑，合并信息里会写明是哪个映像。

## 最近记录的板上运行

| 板子 | 最近一次 | 说明 |
|---|---|---|
| TaishanPi 3M | 2026-12-24 的 0.6.3 | 见下文。2026-12-23 的 0.6.2：从 eMMC 默认启动 Armbian（vendor 内核），由一位测试者在 Windows 电脑上用 Maskrom Studio 写入 |
| CM5-IO | 固件 0.5.0 或更新 | Windows 10 和 11，各项功能见 [woa-rockchip](https://github.com/gahingwoo/woa-rockchip/blob/main/README.zh-CN.md) 的状态表 |
| ROCK 4D | 2026-11-26 的 `main` | 从 NVMe 启动 Windows 11 23H2（用 Maskrom Studio 安装），12 GB 板。Fedora 最后一次是在 0.2.1 之后跑的；0.2.1 的 SPL 由一位用户在 v1.12 板子（XMC 闪存）上跑过 |

### 0.6.3 正式版

都在同一块 JLCLab (LCKFB) TaishanPi 3M 上。

2026-12-24，用正式版文件：

- 保留设置和分区表写入，读回一致；
- 不接显示器启动，接着 HDMI 启动；
- 五次在固件启动过程中插上 HDMI，其中两次插上、拔掉、再插上；
- 插着安装卡时的系统列表：Armbian (U-Boot)、Windows 和 "Windows installer (SD)"；从列表启动 Armbian，拔掉安装盘后直接启动 Armbian
  （列表里的 Windows 是一个做成 Windows 磁盘样子的测试 U 盘）；
- 用 Maskrom Studio 的开发版把 Windows 11 23H2（22631）写到 eMMC。安装自己进行到首次开机设置，用 woa-rockchip 0.8.1 的显卡驱动时停在白屏。
  换上修好的显卡驱动后进入桌面；那时板子上的固件已经是之后的一个测试构建。

2026-12-23，用提交 d06617f（还没有 HDMI 修复 b41cc20 的 0.6.3）：上电时按住 RECOVERY 键（进入 MaskROM 并读出 eMMC），
按 353 毫秒就松开（正常启动），以及正常启动进 Armbian。

## 只在 TaishanPi 3M 上跑过

- 网络校时、RTC 读取、CPU 空闲状态、CPU 频率选项、120 C 过温关机；
- 在 ResetSystem 时把操作系统对变量的修改写到 eMMC（`efibootmgr -n` 和 `-o`）；
- 启动时接着受电设备时打开 USB-C VBUS，接充电器时关闭；
- GPU 供电 775 mV，Windows 驱动跑在 702 MHz。
