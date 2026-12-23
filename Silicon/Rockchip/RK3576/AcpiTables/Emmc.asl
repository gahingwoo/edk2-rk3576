/** @file
 *
 *  Copyright (c) 2021, ARM Limited. All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/
#include "AcpiTables.h"


  Device (SDC3) {
    Name (_HID, "RKCP0D40")
    // No _CID PNP0D40. It let the inbox sdbus match this controller, and
    // sdbus cannot drive it. Because sdbus is signed and dwcsdhc only
    // test-signed, PnP ranks sdbus "Optimal" and dwcsdhc "Outranked". OOBE's
    // Sysprep specialize pass then re-installs the eMMC onto sdbus (which
    // also rewrites the sdbus service, undoing the deploy script's Start=4),
    // and the next boot is INACCESSIBLE_BOOT_DEVICE. Seen 2026-10-01 and
    // again on 2026-10-17 on a fresh deploy (setupapi.dev.log: "Using
    // suboptimal driver (oem2.inf), needs re-install"). dwcsdhc binds the
    // HID.
    Name (_UID, 3)
    Name (_CCA, 0)

    Method (_CRS, 0x0, Serialized) {
      Name (RBUF, ResourceTemplate() {
        Memory32Fixed (ReadWrite, 0x2a330000, 0x10000)
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 285 }
      })
      Return (RBUF)
    }
    Name (_DSD, Package () {
      ToUUID("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
      Package () {
        //
        // A _DSD property is a two-element package {name, value}; a list of
        // strings has to be nested, the way Sdhc.asl does it.  This had three
        // elements and was not a valid property.
        //
        Package () { "compatible", Package () { "rockchip,rk3576-dwcmshc", "rockchip,rk3588-dwcmshc" } },
        Package () { "max-frequency", 200000000 },
        Package () { "bus-width", 8 },
        Package () { "no-sd", 0x1 },
        Package () { "no-sdio", 0x1  },
        Package () { "mmc-hs400-1_8v", 0x1  },
        Package () { "mmc-hs400-enhanced-strobe", 0x1  },
        Package () { "non-removable", 0x1  },
      }
    })

    //
    // RK3576 CRU_CLKSEL_CON(89): CCLK_SRC_EMMC.
    //
    //   bits [15:14]  mux   00 = GPLL, 01 = CPLL, 10 = xin_24m
    //   bits [13:8]   divider - 1
    //   bits [31:16]  write mask for the bits being changed
    //
    // The parents are the full PLL outputs, GPLL at 1188 MHz and CPLL at
    // 1000 MHz (RK3576 TRM clk_gpll_mux / clk_cpll_mux; mainline Linux
    // clk-rk3576.c).  GPLL was read back from the CRU on a TaishanPi 3M on
    // 2026-11-13 as 1188 MHz.  This table used to treat mux 0 as a 400 MHz
    // tap, so its "50 MHz" entry was GPLL / 8 = 148.5 MHz.
    //
    OperationRegion(EMMC, SystemMemory, 0x27200464, 0x4)
      Field(EMMC, DWordAcc, NoLock, WriteAsZeros) {
      PLLE, 32,
    }

    Method (_DSM, 4) {
      If (LEqual (Arg0, ToUUID("434addb0-8ff3-49d5-a724-95844b79ad1f"))) {
        Switch (ToInteger (Arg2)) {
          Case (0) {
            Return (0x3)
          }
          Case (1) {
            //
            // Each Return is the rate actually programmed, never above
            // the rate asked for.
            //
            Local0 = DerefOf (Arg3 [0])
            If (Local0 >= 200000000) {
              Store (0xFF004400, PLLE)      // CPLL / 5
              Return (200000000)
            }
            If (Local0 >= 132000000) {
              Store (0xFF000800, PLLE)      // GPLL / 9
              Return (132000000)
            }
            If (Local0 >= 100000000) {
              Store (0xFF004900, PLLE)      // CPLL / 10
              Return (100000000)
            }
            If (Local0 >= 50000000) {
              Store (0xFF005300, PLLE)      // CPLL / 20
              Return (50000000)
            }
            If (Local0 >= 24000000) {
              Store (0xFF008000, PLLE)      // xin_24m / 1
              Return (24000000)
            }
            if (Local0 >= 375000) {
              Store (0xFF00BF00, PLLE)      // xin_24m / 64
              Return (375000)
            }
            Return (0)
          }
        }
      }
      Return (0)
    }

    // Used by downstream Linux driver.
    Method(SCLK, 1, Serialized) {
      If (Arg0 <= 400000)
      {
        Store (0xFF00BF00, PLLE)
      }
      ElseIF (Arg0 <= 50000000)
      {
        Store (0xFF008000, PLLE)
      }
      Else
      {
        Store (0xFF005300, PLLE)      // CPLL / 20 = 50 MHz
      }
    }

    /* TODO:
    Method(_PS3) {

    }

    Method(_PS2) {
      Store (0xFF00BF00, PLLE)
    }

    Method(_PS1) {
      Store (0xFF008000, PLLE)
    }

    Method(_PS0) {
      Store (0xFF000600, PLLE)
    }

    Method(_PSC) {
      Return(0x01)
    }
    */

    //
    // A child device that represents the non-removable eMMC.
    //
    Device (SDMM)
    {
      Method (_ADR)
      {
        Return (0)
      }
      Method (_RMV) // Is removable
      {
        Return (0) // 0 - fixed
      }
    }
  }