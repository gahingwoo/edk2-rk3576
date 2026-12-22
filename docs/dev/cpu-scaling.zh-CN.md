# Windows 下的 CPU 频率调节

[English](cpu-scaling.md) | 简体中文

设置：RK3576 Platform Configuration > ACPI / Device Tree > CPU 频率调节。默认关闭。**还没有上过板。**

## 作用

Windows 通过 ACPI CPPC（`_CPC`）为每个簇请求速度，BL31 选一个工作点，设置 RK806 供电和时钟。超过 85 C 时 Windows 请求更低的速度（`_PSV`）。最高速度由 "CPU 最高频率" 决定。

| MHz | A53，BUCK3 | A72，BUCK1 |
|---|---|---|
| 816 到 1416 | 750 mV | 737.5 mV |
| 1608 | 750 mV | 737.5 mV |
| 1800 | 825 mV | 800 mV |
| 2016 | 900 mV | 862.5 mV |
| 2208 | | 925 mV |

这是主线 Linux 的工作点。1608 MHz 以下主线最低用 700 mV；这里保持 1608 MHz 的电压，因为 PMIC 在复位后保留电压，而下次启动直接用 1608 MHz，不设置电压。

选项关闭时，两路供电都是 PMIC 的 850 mV。时钟是核心供电里的环形振荡器，所以在这个电压下，"1608 MHz" 实际跑得比名字快。选项打开时，1608 MHz 大约就是 1608 MHz。

## PMIC 总线归谁

只在 Windows 下，从 ExitBootServices 到复位归 BL31。固件这时对 Windows 隐藏 `\_SB.I2C1`。因此 RK806 电源键（CM5-IO、ROCK 4D）不能和本选项同时用。在 Linux 下 BL31 什么都不做，PMIC 由 Linux 控制。

## 什么时候不生效

固件每次启动都会测试，只有 BL31 应答才安装 ACPI 表。变量 `CpuDvfsDiag`（`5c8a0e2d-3f6b-4e71-9a2c-7d14b6e0c3a9`，32 位字，不保存）的第 1 个字说明原因：

| 第 1 个字 | 含义 |
|---|---|
| 1 | CPU 空闲状态已打开 |
| 2 | 温度传感器没有运行 |
| 3 | 不是普通 RK3576（J、M 或 S） |
| 4 | 这个 BL31 没有此功能 |
| 5 | BL31 拒绝；第 2 个字是错误码（`rk3576_cppc.h`） |
| 6 | 时钟不是 1608/1608 或 2016/2208 MHz |
| 7 | 共享页映射失败 |
| 8 | 测试命令没有应答 |
| 9 | 已打开 |

## 在 Windows 里读数

选 "启用，带测试数据"，以管理员运行：

```powershell
Get-CimInstance -Namespace root/wmi MSAcpi_ThermalZoneTemperature |
  Where-Object InstanceName -match 'TZC' | Sort-Object InstanceName |
  ForEach-Object { "$($_.InstanceName) $($_.CurrentTemperature - 2732)" }
```

`TZC0`/`TZC1` 设定的时钟（A53/A72，MHz），`TZC2`/`TZC3` 测得的时钟，`TZC4`/`TZC5` 电压（mV），`TZC6` 命令数，`TZC7` 定时器计数，`TZC8` 错误数。

## 代码

| 位置 | 内容 |
|---|---|
| `tfa/files`、`tfa/patches` | BL31 部分；`scripts/build-bl31.sh` 构建 `binaries/bl31.elf` |
| `AcpiTables/CppcBody.asl`、`Pcct.aslc` | ACPI 表 |
| `RK3576AcpiPlatformDxe/Cppc.c` | 是否安装这些表 |
| `scripts/tests/cppc-host` | 电压和时钟的顺序，工作点和主线对比 |
| `scripts/check-cppc-tables.py` | 用 ACPICA 检查构建出的表 |
