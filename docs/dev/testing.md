# Testing

English | [简体中文](testing.zh-CN.md)

## What CI checks

`.github/workflows/build.yml` builds every board on every push to `main` and
on pull requests, and checks that the variable store in each SD and eMMC
image is where `package.sh` expects it. It runs nothing on hardware. A
successful build of `main` replaces the `ci` pre-release.

The docs are checked too. `docs.yml` runs `scripts/check-docs --edk2`
(relative links, repository paths in backticks, Pcd and DEFINE names, em and
en dashes) and `scripts/gen-docs --check` (the sections between
`<!-- generated:NAME -->` and `<!-- /generated -->`, made from
`boards/*.conf`, `scripts/package.sh` and `RK3576.fdf`). The
`docs-generated` job of `build.yml` checks the sections made from the
boards' `features.json` and the settings sector in the built images. When a
check fails, run `scripts/gen-docs` (with `--features <dir>` holding the
`features.json` files, for example from `gh run download`) and commit the
result.

## On a board

There is one unit of each board. Results go into the merge commit
("Board-verified on the TaishanPi 3M on <date>: ...") and the release notes
("How it was tested"). Several branches are often combined into one
`test-all-<date>` image and run together on the JLCLab (LCKFB) TaishanPi 3M; the merge
message names that image.

## Last recorded board runs

| Board | Last run | Notes |
|---|---|---|
| TaishanPi 3M | 0.6.3 on 2026-12-24 | See below. 0.6.2 on 2026-12-23: Armbian (vendor kernel) from the eMMC as the default system, written by Maskrom Studio on a Windows PC, by a tester |
| CM5-IO | firmware 0.5.0 or later | Windows 10 and 11, feature by feature in [woa-rockchip](https://github.com/gahingwoo/woa-rockchip#rk3576-boards)'s table |
| ROCK 4D | `main` on 2026-11-26 | Windows 11 23H2 from NVMe (installed by Maskrom Studio), 12 GB board. Fedora last run after 0.2.1; 0.2.1's SPL run by a user on a v1.12 board (XMC flash) |

### Release 0.6.3

All on one JLCLab (LCKFB) TaishanPi 3M.

On 2026-12-24, with the release files:

- written with the settings and the partition table kept, and read back equal;
- a start without a monitor, and one with HDMI connected;
- five starts with HDMI plugged in while the firmware started, two of them
  plugged in, out and in again;
- the list of systems with an installer card in: Armbian (U-Boot), Windows and
  "Windows installer (SD)"; Armbian started from the list, and directly with
  the installer taken out (the Windows entry was a test stick made to look
  like a Windows disk);
- Windows 11 23H2 (22631) written to the eMMC by a development build of
  Maskrom Studio. Setup ran by itself up to the first-run screens, which
  stayed white with the GPU driver of woa-rockchip 0.8.1. With a corrected GPU
  driver it went on to the desktop; by then a later test build of the firmware
  was on the board.

On 2026-12-23, with commit d06617f (0.6.3 without the HDMI fix b41cc20): the
RECOVERY key held at power-on (MaskROM, then an eMMC read), the key let go
after 353 ms (a normal start), and a normal start into Armbian.

## Run on the TaishanPi 3M only

- network time sync, RTC read-out, CPU idle states, the CPU frequency option,
  thermal shutdown at 120 C;
- saving OS variable changes to the eMMC at ResetSystem (`efibootmgr -n`
  and `-o`);
- USB-C VBUS on for a sink attached at boot, off for a charger;
- GPU rail at 775 mV with the Windows driver at 702 MHz.
