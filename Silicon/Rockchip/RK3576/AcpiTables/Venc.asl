/** @file
 *
 *  SSDT: the first of the RK3576's two video encoder cores (rkvenc0,
 *  VEPU510) for woa-rockchip's rkvenc (RKCP0510).
 *
 *  From mainline Linux: the core at 0x27A00000 with its IOMMU at +0xF000,
 *  interrupts GIC_SPI 310 and 311; clk-rk3576.c CLKSEL_CON(124) and
 *  CLKGATE_CON(51); rst-rk3576.c SOFTRST_CON(51); pm-domains.c
 *  rk3576_pm_domains[RK3576_PD_VEPU0], a child of PD_VI (rk3576.dtsi).
 *
 *  Installed only with "Video encoder" on in setup (PcdAcpiVenc; the
 *  board's PcdAcpiVencDefault, on for the TaishanPi 3M).  _STA powers the domains the first time, in the order
 *  RK3576Dxe's Vdec.c does it for PD_VDEC.
 *
 *  Rates: aclk 396 MHz (GPLL 1188 / 3), core 702 MHz (SPLL), the ones of the
 *  chip after reset and of the Linux drivers.
 *
 *  CRST (0): bus idle request, SRST_H/A_VEPU0_BIU, SRST_H/A_VEPU0 and
 *  SRST_VEPU0_CORE for 10 us, request released. 0 done, 1 another argument,
 *  2 the bus did not go idle and nothing was reset.
 *
 *  TaishanPi 3M, Windows 11 23H2, 2026-12-24: H.264 with I and P pictures up
 *  to 3840x2160, 6277 pictures without a failure.
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

DefinitionBlock ("Venc.aml", "SSDT", 2, "RKCP  ", "RKVENC  ", 1)
{
  Scope (\_SB) {
    Device (VENC) {
      Name (_HID, "RKCP0510")
      Name (_UID, 0)
      Name (_CCA, 0)
      Name (PWRD, 0)

      // PMU 0x27380000: idle request 0x110, ack 0x120, idle 0x128, clock
      // ungate 0x140.  Masked writes.
      OperationRegion (PMUI, SystemMemory, 0x27380110, 0x34)
      Field (PMUI, DWordAcc, NoLock, WriteAsZeros) {
        PREQ, 32,
        Offset (0x10),
        PACK, 32,
        Offset (0x18),
        PIDL, 32,
        Offset (0x30),
        PUNG, 32
      }
      // PWR_CON1: bit 1 PD_VI off, bit 2 PD_VEPU0 off.  Masked writes.
      OperationRegion (PMUP, SystemMemory, 0x27380214, 0x4)
      Field (PMUP, DWordAcc, NoLock, WriteAsZeros) {
        PWR1, 32
      }
      // Repair status: bit 17 PD_VI on, bit 18 PD_VEPU0 on.  Read only.
      OperationRegion (PMUR, SystemMemory, 0x27380570, 0x4)
      Field (PMUR, DWordAcc, NoLock, Preserve) {
        PREP, 32
      }
      // CRU 0x27200000: CLKSEL_CON124, CLKGATE_CON51, SOFTRST_CON51.
      OperationRegion (CRUS, SystemMemory, 0x272004F0, 0x4)
      Field (CRUS, DWordAcc, NoLock, WriteAsZeros) {
        CS7C, 32
      }
      OperationRegion (CRUG, SystemMemory, 0x272008CC, 0x4)
      Field (CRUG, DWordAcc, NoLock, WriteAsZeros) {
        GT51, 32
      }
      OperationRegion (CRUR, SystemMemory, 0x27200ACC, 0x4)
      Field (CRUR, DWordAcc, NoLock, WriteAsZeros) {
        SR51, 32
      }

      // Wait until (PACK & Arg0) and (PIDL & Arg0) both equal Arg1.
      Method (WIDL, 2, Serialized) {
        Local0 = 0
        While (Local0 < 1000) {
          If (((PACK & Arg0) == Arg1) && ((PIDL & Arg0) == Arg1)) {
            Return (1)
          }
          Stall (10)
          Local0++
        }
        Return (0)
      }

      // One domain on: Arg0 power bit, Arg1 repair status bit, Arg2 idle
      // bit, Arg3 clock ungate bits.  1 when it is on and not idle.
      Method (PDON, 4, Serialized) {
        PUNG = (Arg3 << 16) | Arg3
        If ((PREP & Arg1) == 0) {
          PWR1 = Arg0 << 16
          Local0 = 0
          While (((PREP & Arg1) == 0) && (Local0 < 1000)) {
            Stall (10)
            Local0++
          }
        }
        Local1 = 0
        If ((PREP & Arg1) != 0) {
          PREQ = Arg2 << 16
          Local1 = WIDL (Arg2, 0)
        }
        PUNG = Arg3 << 16
        Return (Local1)
      }

      Method (CRST, 1, Serialized) {
        If (Arg0 != 0) {
          Return (1)
        }
        PREQ = 0x00800080        // PD_VEPU0 idle request, bit 7
        If (WIDL (0x80, 0x80) == 0) {
          PREQ = 0x00800000
          Return (2)
        }
        SR51 = 0x007C007C        // bits 2-6
        Stall (10)
        SR51 = 0x007C0000
        PREQ = 0x00800000
        WIDL (0x80, 0)
        Return (0)
      }

      Method (_STA, 0, Serialized) {
        If (PWRD == 0) {
          PWRD = 1
          CS7C = 0xFFFC4008      // core SPLL / 1, aclk GPLL / 3
          SR51 = 0x007C0000
          GT51 = 0x007F0000
          If (PDON (0x2, 0x20000, 0x200, 0x200)) {
            PDON (0x4, 0x40000, 0x80, 0x280)
          }
        }
        If (((PREP & 0x40000) == 0) || ((PIDL & 0x80) != 0) || ((GT51 & 0x7F) != 0)) {
          Return (0x0)
        }
        Return (0xF)
      }

      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0x27A00000, 0x10000)
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 342 }
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 343 }
      })
    }
  }
}
