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
| TaishanPi 3M | 2026-12-23 的 0.6.2 | 由固件从 eMMC 默认启动 Armbian（vendor 内核），由一位测试者在 Windows 电脑上用 Maskrom Studio 写入。Windows 11 23H2：到 2026-11-24 为止的 `main` |
| CM5-IO | 固件 0.5.0 或更新 | Windows 10 和 11，各项功能见 [woa-rockchip](https://github.com/gahingwoo/woa-rockchip/blob/main/README.zh-CN.md) 的状态表 |
| ROCK 4D | 2026-11-26 的 `main` | 从 NVMe 启动 Windows 11 23H2（用 Maskrom Studio 安装），12 GB 板。Fedora 最后一次是在 0.2.1 之后跑的；0.2.1 的 SPL 由一位用户在 v1.12 板子（XMC 闪存）上跑过 |

### 0.6.3 正式版

2026-12-23 在 TaishanPi 3M 上跑过提交 d06617f 的 CI 映像，即还没有 b41cc20 那个 HDMI 修复的 0.6.3：保留设置和分区写入、正常启动进 Armbian、
上电时按住 RECOVERY 键（进入 MaskROM 并读出 eMMC）、按 353 毫秒就松开（正常启动）。不接和接着显示器都能启动；有一次在启动过程中插上 HDMI 时停住，b41cc20 修的就是它。没有跑过：这个修复、插着 Windows 安装卡时的系统列表、
TaishanPi 3M 上的 Windows、CM5-IO 和 ROCK 4D。

## 只在 TaishanPi 3M 上跑过

- 网络校时、RTC 读取、CPU 空闲状态、CPU 频率选项、120 C 过温关机；
- 在 ResetSystem 时把操作系统对变量的修改写到 eMMC（`efibootmgr -n` 和 `-o`）；
- 启动时接着受电设备时打开 USB-C VBUS，接充电器时关闭；
- GPU 供电 775 mV，Windows 驱动跑在 702 MHz。
