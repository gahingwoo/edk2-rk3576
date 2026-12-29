## @file
#  What goes into the image besides RK3576.fdf, for the %VENDORNAME% %NAME%.
#  Made by scripts/new-board.py.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

  INF RuleOverride = ACPITABLE  $(PLATFORM_DIRECTORY)/AcpiTables/AcpiTables.inf
  INF Silicon/Rockchip/RK3576/Drivers/RK3576AcpiPlatformDxe/RK3576AcpiPlatformDxe.inf
  INF RuleOverride = DTB  $(PLATFORM_DIRECTORY)/DeviceTree/Mainline.inf
  INF %LOGO%
  INF Silicon/Rockchip/RK3576/Drivers/Rk806I2cPowerOffDxe/Rk806I2cPowerOffDxe.inf
