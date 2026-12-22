/** @file
 *
 *  RK3576 CPU DVFS for an ACPI OS: CPPC registers in a PCC subspace served
 *  by BL31 (tfa/files, rk3576_cppc.c).  These values must match BL31's;
 *  RK3576AcpiPlatformDxe (Cppc.c) compares them with what
 *  RK_SIP_CPPC_ENABLE returns before it installs AcpiTables/Pcct.aslc and
 *  one of AcpiTables/Cppc1608.asl and CppcMax.asl.
 *
 *  Copyright (c) 2026, Ga Hing Woo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef RK3576_CPPC_H_
#define RK3576_CPPC_H_

#define RK_SIP_CPPC_ENABLE  0x82000032
#define RK_SIP_CPPC_STATUS  0x82000033
#define RK_SIP_CPPC_POLL    0x82000034

// Shared memory of PCC subspace 0, and BL31's diagnostics page.
#define RK3576_CPPC_PCC_BASE   0x4010E000
#define RK3576_CPPC_PCC_SIZE   0x100
#define RK3576_CPPC_DIAG_BASE  0x4010D000

// Doorbell: LOAD_COUNT1 of NSTIMER1 channel 1, a register nothing uses.
// BL31 polls for commands; the PCCT only has to name a register.
#define RK3576_CPPC_DOORBELL  0x2ACD1004

// Performance levels in MHz (scripts/tests/cppc-host compares them with
// BL31's operating points).
#define CPPC_LIT_LOWEST_MHZ  816
#define CPPC_LIT_MAX_MHZ     2016
#define CPPC_BIG_LOWEST_MHZ  816
#define CPPC_BIG_MAX_MHZ     2208
#define CPPC_DEFAULT_MHZ     1608

#endif // RK3576_CPPC_H_
