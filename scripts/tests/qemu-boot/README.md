# Boot tests in QEMU

`Platform/QemuTest` is a firmware image for QEMU's `virt` machine with this repository's board independent parts: the display driver (mode choice, rotation), the touch driver, the on-screen keyboard, the Chinese font, the system picker, the setup pages, USB disk mode and the patches to EDK2. `QemuBoardDxe` stands in for the hardware below them: an HDMI port, a DSI panel, its touch controller, the eMMC controller of a disk.

`test.py` boots it once per test and drives it over the serial console, QEMU's monitor and a fake touch screen: screen sizes and rotations, a monitor that comes and goes, no screen, 0 to 11 systems, an installer card, an installer on a PC that asks for the disk (USB disk mode), that mode from the list and on F3, the setup marker, BootNext, systems that were replaced or whose drive is unplugged or slow, Armbian's U-Boot with and without an Armbian, on which drive it is, and an Armbian on several drives, keys too early, damaged variables, Chinese, and the list of systems at eight sizes (`look-*`, for a person to look at). Any assert or exception fails the test. The CI job is `qemu-boot`; its artifact has the console text and the screenshots.

```sh
scripts/tests/qemu-boot/run.sh                       # build, then all tests
scripts/tests/qemu-boot/run.sh build
scripts/tests/qemu-boot/run.sh test screen- mouse    # only these (the start of the name is enough)
```

It needs what `scripts/setup-host.sh` installs, and `qemu-system-arm`, `dosfstools` and `mtools`. The code that starts QEMU is QemuTestPkg of [edk2-extras](https://github.com/gahingwoo/edk2-extras), at the commit `run.sh` names. Results are in `out/qemu-boot/<test>/`.

Not covered: everything of a real board. The VOP2, HDMI, DSI and USB drivers, eMMC and SD controllers, clocks, ACPI tables and timing are not in this image.
