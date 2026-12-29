/** @file
 *
 *  What Windows sees of the @VENDORNAME@ @NAME@ (RK3576)
 *  Made by scripts/new-board.py.  Only devices of the chip that need nothing
 *  from the board.
 *
 *  Copyright (c) 2020, Pete Batard <pete@akeo.ie>
 *  Copyright (c) 2018-2020, Andrey Warkentin <andrey.warkentin@gmail.com>
 *  Copyright (c) Microsoft Corporation. All rights reserved.
 *  Copyright (c) 2021, ARM Limited. All rights reserved.
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include "AcpiTables.h"

DefinitionBlock ("Dsdt.aml", "DSDT", 2, "RKCP  ", "RK3576  ", 2)
{
  Scope (\_SB_)
  {
    include ("DsdtCommon.asl")
    include ("Cpu.asl")

    // Hidden from Windows while the firmware found nothing on PCIe
    include ("Pcie.asl")

@EMMC_ASL@
    include ("Sdhc.asl")
    include ("Gpio.asl")
    include ("Dma.asl")
    include ("Uart.asl")
    include ("I2c.asl")
    include ("Spi.asl")
    include ("Usb3Host0.asl")
    include ("Usb3Host1.asl")

    // NEW-BOARD[ethernet]: Ethernet for Windows: remove the // once it works in the firmware
    // include ("Gmac0.asl")

    include ("Display.asl")
    include ("Gpu.asl")
    include ("Thermal.asl")

#if FixedPcdGetBool (PcdHdmiAudioPreset)
    include ("Sai.asl")
#endif

    // NEW-BOARD[windows]: chips on I2C (clock, headphone codec): copy from Platform/LCKFB/TaishanPi3M/AcpiTables/Dsdt.asl
  }
}
