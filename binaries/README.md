# Prebuilt binaries

English | [简体中文](README.zh-CN.md)

Build inputs, not build outputs. `scripts/package.sh` reads these; nothing
here is produced by `scripts/build.sh`.

| File | What it is |
|---|---|
| `bl31.elf` | TF-A BL31, open source: upstream `de387341e` (after v2.14.0) with `tfa/`, built by `scripts/build-bl31.sh`; CI checks that it is what the source gives. Preferred. |
| `rk3576_bl31_vendor.elf` | Rockchip's BL31, used if `bl31.elf` is absent. |
| `rk3576_ddr.bin` | LPDDR5 init blob v1.09, consumed by the SPL. **Not** what `rkdeveloptool db` takes: that wants an RKLD loader (first four bytes `LDR `), which is not in this repo. |
| `idblock_mainline.bin` | U-Boot SPL (idbloader), built from U-Boot e3405917a180 with `rock-4d-rk3576_defconfig` plus `CONFIG_SPI_FLASH_XMC=y`, DDR blob v1.09. `package.sh` prefers a freshly built `out/<BOARD>/idbloader.img` over this one. |
| `idblock_cm5io.bin` | U-Boot SPL 2026.07-rc3 with the CM5-IO carrier overlay. `boards/cm5io.conf` pins it through `IDBLOCK_OVERRIDE`; `idblock_mainline.bin` is 2026.04 and predates that overlay. |
| `idblock_tspi3m.bin` | U-Boot SPL 2026.10 for the JLCLab (LCKFB) TaishanPi 3M, built from `lckfb-tspi-3m-rk3576_defconfig` with DDR init blob v1.08 and one change: `u-boot,spl-boot-order = &sdmmc, "same-as-spl", &sdhci;` in `rk3576-lckfb-tspi-3m-u-boot.dtsi`, so the SPL tries the SD card before the device it came from. Must be built without `CONFIG_SPL_GZIP`. Boots the board from the eMMC with and without a card. `scripts/build-spl.sh tspi3m` rebuilds it from the same inputs (`uboot/v2026.10/tspi3m`) plus the patches in `uboot/v2026.10`, into `out/TaishanPi3M/idbloader.img`, which `package.sh` then uses instead; see `docs/ARMBIAN-CHAINLOAD.md`. |
| `rk3576_spi_nor_gpt.img` | GPT written at offset 0 of the 16 MB SPI NOR image (ROCK 4D). |

`checksums.sha256` covers the ELF and BIN files.

## On the GPT image

It was generated from a Rockchip parameter file that still says
`MACHINE_MODEL: rk3588_s`. Only the partition table it produces is used, and
the layout it describes matches what the RK3576 SPL expects, so it works,
but it has not been regenerated for RK3576 and the provenance is worth
knowing before anyone edits it.
