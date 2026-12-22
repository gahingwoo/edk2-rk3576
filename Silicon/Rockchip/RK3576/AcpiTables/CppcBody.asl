/** @file
 *
 *  The body of the CPU frequency scaling SSDTs, Cppc1608.asl ("RKCPPC16")
 *  and CppcMax.asl ("RKCPPCMX"), which define LIT_TOP and BIG_TOP, the
 *  highest performance of each cluster in MHz: _CPC and _PSD, a WFI idle
 *  state (_LPI) for every core, the platform-wide _OSC that grants them, and
 *  passive cooling on the two CPU thermal zones.
 *
 *  RK3576AcpiPlatformDxe (Cppc.c) installs one of the two together with
 *  Pcct.aslc, in place of CpuIdleWfi.asl, only with "CPU Frequency Scaling"
 *  on in setup and BL31 answering.  Which one follows from the clocks the
 *  firmware has set ("CPU Maximum Frequency").
 *
 *  _CPC
 *  ----
 *  Two frequency domains: CPU0-3 (A53, vdd_cpu_lit_s0) and CPU4-7 (A72,
 *  vdd_cpu_big_s0).  The CPUs of a domain share one register block in the
 *  PCC subspace and the domain is _PSD SW_ANY: the OS writes one request per
 *  domain.  Performance is in MHz.  BL31 picks the slowest of mainline
 *  Linux's operating points at or above the request and moves voltage and
 *  clock (tfa/files, rk3576_cppc.c).
 *
 *  No _PSS: Windows and Linux both take _CPC, and a processor should have
 *  one of the two.
 *
 *  Reference and Delivered Performance Counter are kept by BL31 from the
 *  system counter and the rate it set, not from a measurement.  Performance
 *  Limited bit 0 means a request could not be applied.
 *
 *  _LPI
 *  ----
 *  The state of CpuIdleWfi.asl, whose text says why Windows needs one.  Core
 *  power-down is out: the boot core answers the PCC commands.
 *
 *  Thermal
 *  -------
 *  _PSV 85.0 C on TZ01 (big cores) and TZ02 (little cores), mainline's
 *  passive trip points: above it the OS lowers those cores' performance.
 *  _CRT (115 C) and the TSADC's own reset (120 C) stay as they are.  A zone
 *  that cannot read the TSADC reports 100.0 C and so throttles.
 *
 *  Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#define NO_REGISTER  ResourceTemplate () { Register (SystemMemory, 0, 0, 0, 0) }

//
// Offsets into the subspace's communication space (rk3576_cppc.c).
// 23 entries, revision 3, in the order of ACPI 6.5, 8.4.6.1: highest,
// nominal, lowest nonlinear, lowest; guaranteed, desired, minimum, maximum,
// reduction tolerance, time window, wraparound time, reference counter,
// delivered counter, limited, enable, autonomous selection, activity window,
// energy preference; reference performance, lowest and nominal frequency.
//
#define CPC_PACKAGE(Top, Low, Desired, Limited, Reference, Delivered)  \
    Name (_CPC, Package () {                                           \
      23, 3, Top, Top, Low, Low,                                       \
      NO_REGISTER,                                                     \
      ResourceTemplate () { Register (PCC, 32, 0, Desired, 0) },       \
      NO_REGISTER, NO_REGISTER, NO_REGISTER, NO_REGISTER, NO_REGISTER, \
      ResourceTemplate () { Register (PCC, 64, 0, Reference, 0) },     \
      ResourceTemplate () { Register (PCC, 64, 0, Delivered, 0) },     \
      ResourceTemplate () { Register (PCC, 32, 0, Limited, 0) },       \
      NO_REGISTER, 0, NO_REGISTER, NO_REGISTER,                        \
      Top, Low, Top                                                    \
    })

#define LIT_CPU                                                          \
    Method (_LPI, 0, NotSerialized) { Return (PLPI) }                    \
    CPC_PACKAGE (LIT_TOP, CPPC_LIT_LOWEST_MHZ, 0x00, 0x04, 0x08, 0x10)   \
    Name (_PSD, Package () { Package () { 5, 0, 0, 0xFD, 4 } })

#define BIG_CPU                                                          \
    Method (_LPI, 0, NotSerialized) { Return (PLPI) }                    \
    CPC_PACKAGE (BIG_TOP, CPPC_BIG_LOWEST_MHZ, 0x20, 0x24, 0x28, 0x30)   \
    Name (_PSD, Package () { Package () { 5, 0, 1, 0xFD, 4 } })

  External (\_SB.PKG0, DeviceObj)
  External (\_SB.PKG0.CLU0.CPU0, DeviceObj)
  External (\_SB.PKG0.CLU0.CPU1, DeviceObj)
  External (\_SB.PKG0.CLU0.CPU2, DeviceObj)
  External (\_SB.PKG0.CLU0.CPU3, DeviceObj)
  External (\_SB.PKG0.CLU1.CPU4, DeviceObj)
  External (\_SB.PKG0.CLU1.CPU5, DeviceObj)
  External (\_SB.PKG0.CLU1.CPU6, DeviceObj)
  External (\_SB.PKG0.CLU1.CPU7, DeviceObj)
  External (\_SB.TZ01, ThermalZoneObj)
  External (\_SB.TZ02, ThermalZoneObj)

  Scope (\_SB)
  {
    //
    // Platform-wide _OSC (ACPI 6.5, 6.2.11.2): grant bit 5 (_CPC), bit 6
    // (CPPC revision 2 and later) and bit 7 (platform coordinated _LPI).
    //
    Method (_OSC, 4, NotSerialized)
    {
      CreateDWordField (Arg3, 0x00, STS0)
      If (Arg0 == ToUUID ("0811b06e-4a27-44f9-8d60-3cbbc22e7b48"))
      {
        If (Arg1 != One)
        {
          STS0 |= 0x0A          // unrecognized revision
          Return (Arg3)
        }

        If (SizeOf (Arg3) < 8)
        {
          STS0 |= 0x02          // _OSC failure
          Return (Arg3)
        }

        CreateDWordField (Arg3, 0x04, CAP0)
        If ((CAP0 & ~0xE0) != Zero)
        {
          STS0 |= 0x10          // capabilities masked
        }

        CAP0 &= 0xE0
        Return (Arg3)
      }

      STS0 |= 0x06              // unrecognized UUID
      Return (Arg3)
    }

    Scope (PKG0)
    {
      Name (PLPI, Package () {
        0,                      // Version
        0,                      // Level Index
        1,                      // Count
        Package () {            // State 0: WFI
          1,                    // Min Residency (us)
          1,                    // Worst Case Wakeup Latency (us)
          1,                    // Flags: enabled
          0,                    // Arch Context Lost Flags: none
          0,                    // Residency Counter Frequency
          0,                    // Enabled Parent State: none
          ResourceTemplate () { // Entry Method: FFH, WFI
            Register (FFixedHW, 0x20, 0x00, 0xFFFFFFFF, 0x03)
          },
          NO_REGISTER,          // Residency Counter
          NO_REGISTER,          // Usage Counter
          "WFI"
        }
      })
    }
  }

  Scope (\_SB.PKG0.CLU0.CPU0) { LIT_CPU }
  Scope (\_SB.PKG0.CLU0.CPU1) { LIT_CPU }
  Scope (\_SB.PKG0.CLU0.CPU2) { LIT_CPU }
  Scope (\_SB.PKG0.CLU0.CPU3) { LIT_CPU }
  Scope (\_SB.PKG0.CLU1.CPU4) { BIG_CPU }
  Scope (\_SB.PKG0.CLU1.CPU5) { BIG_CPU }
  Scope (\_SB.PKG0.CLU1.CPU6) { BIG_CPU }
  Scope (\_SB.PKG0.CLU1.CPU7) { BIG_CPU }

  Scope (\_SB.TZ01)
  {
    Method (_PSV, 0, NotSerialized) { Return (3582) }   // 85.0 C
    Name (_PSL, Package () { \_SB.PKG0.CLU1.CPU4, \_SB.PKG0.CLU1.CPU5, \_SB.PKG0.CLU1.CPU6, \_SB.PKG0.CLU1.CPU7 })
    Name (_TC1, 2)
    Name (_TC2, 3)
    Name (_TSP, 10)                                     // 1.0 s
  }

  Scope (\_SB.TZ02)
  {
    Method (_PSV, 0, NotSerialized) { Return (3582) }   // 85.0 C
    Name (_PSL, Package () { \_SB.PKG0.CLU0.CPU0, \_SB.PKG0.CLU0.CPU1, \_SB.PKG0.CLU0.CPU2, \_SB.PKG0.CLU0.CPU3 })
    Name (_TC1, 2)
    Name (_TC2, 3)
    Name (_TSP, 10)                                     // 1.0 s
  }
