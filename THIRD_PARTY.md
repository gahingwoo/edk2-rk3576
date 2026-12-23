# What the firmware images contain

This repository is BSD-2-Clause-Patent; [LICENSE](LICENSE) lists the source
files under other licences. An image also holds the parts below. The texts
are in [LICENSES.txt](LICENSES.txt).

| Part | Source | Licence |
|---|---|---|
| EDK II, edk2-platforms parts, Ext4Pkg | [tianocore/edk2](https://github.com/tianocore/edk2) at the commit of `third_party/edk2`, with `patches` | BSD-2-Clause-Patent; OpenSSL inside it is Apache-2.0 |
| U-Boot SPL | [u-boot/u-boot](https://github.com/u-boot/u-boot) at `SPL_UBOOT_COMMIT` in `boards/<board>.conf`, with `uboot`; built by `scripts/build-spl.sh` | GPL-2.0-or-later |
| BL31 | Trusted Firmware-A v2.14.0 (`binaries/bl31.elf`) | BSD-3-Clause |
| DDR init blob | Rockchip's rkbin, inside the SPL's idblock | Rockchip's rkbin licence |
| Display code | `Silicon/Rockchip/Library/DisplayLib`, from Linux and Rockchip's U-Boot | GPL-2.0-or-later, MIT |
| Device trees | Linux, `devicetree/mainline` | GPL-2.0-or-later OR MIT |
| ROCK 4D vendor device tree | `devicetree/vendor/rk3576-rock-4d.dtb`, from a vendor kernel whose commit was not recorded | GPL-2.0-only |
| Chinese glyphs | GNU Unifont 18.0.01 | OFL-1.1 OR GPL-2.0-or-later WITH Font-exception-2.0 |
| LodePNG | `Silicon/Rockchip/Drivers/ScreenshotDxe` | Zlib |
| Board makers' logos | `Platform/*/Drivers/LogoDxe` | the makers' trademarks |

The source of a release is the tag of the same name; that of the `ci`
pre-release is the commit in its notes and in `FEATURES.json`.
