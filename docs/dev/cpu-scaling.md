# CPU frequency scaling for Windows

English | [简体中文](cpu-scaling.zh-CN.md)

Setup: RK3576 Platform Configuration > ACPI / Device Tree > CPU Frequency
Scaling. Off by default. **Not run on a board yet.**

## What it does

Windows asks for a speed per cluster through ACPI CPPC (`_CPC`), BL31 picks an
operating point and sets the RK806 rail and the clock. Above 85 C Windows asks
for less (`_PSV`). The top speed is the one "CPU Maximum Frequency" sets.

| MHz | A53, BUCK3 | A72, BUCK1 |
|---|---|---|
| 816 to 1416 | 750 mV | 737.5 mV |
| 1608 | 750 mV | 737.5 mV |
| 1800 | 825 mV | 800 mV |
| 2016 | 900 mV | 862.5 mV |
| 2208 | | 925 mV |

These are mainline Linux's points. Below 1608 MHz mainline goes down to
700 mV; here the rail stays at the 1608 MHz voltage, because the PMIC keeps it
over a reset and the next boot starts at 1608 MHz without setting it.

With the option off both rails stay at the PMIC's 850 mV. The clock is a ring
oscillator in the core's supply, so at that voltage the "1608 MHz" setting
runs faster than its name. With the option on, 1608 MHz is about 1608 MHz.

## Who owns the PMIC bus

BL31, from ExitBootServices to the reset, and only under Windows. The firmware
hides `\_SB.I2C1` from Windows then. For the same reason the RK806 power button
(CM5-IO, ROCK 4D) does not work with this option. Under Linux BL31 does
nothing and Linux drives the PMIC.

## When it stays off

The firmware tests the service at every start and installs the tables only
when BL31 answers. The variable `CpuDvfsDiag`
(`5c8a0e2d-3f6b-4e71-9a2c-7d14b6e0c3a9`, 32-bit words, volatile) says why not in
word 1:

| Word 1 | Meaning |
|---|---|
| 1 | CPU Idle States is on |
| 2 | the temperature sensor is not running |
| 3 | not a plain RK3576 (J, M or S) |
| 4 | this BL31 does not have the service |
| 5 | BL31 refused; word 2 is its error (`rk3576_cppc.h`) |
| 6 | clocks other than 1608/1608 or 2016/2208 MHz |
| 7 | the shared page could not be mapped |
| 8 | the test command was not answered |
| 9 | on |

## Reading it in Windows

With "Enabled, with diagnostics", as an administrator:

```powershell
Get-CimInstance -Namespace root/wmi MSAcpi_ThermalZoneTemperature |
  Where-Object InstanceName -match 'TZC' | Sort-Object InstanceName |
  ForEach-Object { "$($_.InstanceName) $($_.CurrentTemperature - 2732)" }
```

`TZC0`/`TZC1` clock set (A53/A72, MHz), `TZC2`/`TZC3` clock measured,
`TZC4`/`TZC5` rail (mV), `TZC6` commands, `TZC7` ticks, `TZC8` errors.

## Code

| Where | What |
|---|---|
| `tfa/files`, `tfa/patches` | BL31's side; `scripts/build-bl31.sh` builds `binaries/bl31.elf` |
| `AcpiTables/CppcBody.asl`, `Pcct.aslc` | the tables |
| `RK3576AcpiPlatformDxe/Cppc.c` | whether they are installed |
| `scripts/tests/cppc-host` | order of voltage and clock, tables against mainline |
| `scripts/check-cppc-tables.py` | the built tables in ACPICA |
