/** @file
 *
 *  Copyright (c) 2021, Jared McNeill <jmcneill@invisible.ca>
 *  Copyright (c) 2017-2021, Andrey Warkentin <andrey.warkentin@gmail.com>
 *  Copyright (c) 2019, Pete Batard <pete@akeo.ie>
 *  Copyright (c) 2014, Linaro Limited. All rights reserved.
 *  Copyright (c) 2013-2018, ARM Limited. All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Library/ArmPlatformLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/Rk3576Mem.h>
#include <Library/SdramLib.h>
#include <Library/SerialPortLib.h>

//
// Single-letter UART checkpoints for locating a hang in the pre-MMU window,
// where DEBUG() output is not yet available.  Unconditional SerialPortWrite,
// so it costs bytes on the wire on every boot. Off by default, and worth
// leaving off for anything that measures boot behaviour.
//
#define RK_MEM_CHECKPOINTS  0

#if RK_MEM_CHECKPOINTS
#define CHKPT(c)  do { UINT8 _ck[3] = { '[', (c), ']' }; SerialPortWrite (_ck, 3); } while (0)
#else
#define CHKPT(c)  do { } while (0)
#endif

UINT64         mSystemMemoryBase = FixedPcdGet64 (PcdSystemMemoryBase);
STATIC UINT64  mSystemMemorySize = FixedPcdGet64 (PcdSystemMemorySize);

// The total number of descriptors, including the final "end-of-table" descriptor.
#define MAX_VIRTUAL_MEMORY_MAP_DESCRIPTORS  16

STATIC BOOLEAN                    VirtualMemoryInfoInitialized = FALSE;
STATIC RK3576_MEMORY_REGION_INFO  VirtualMemoryInfo[MAX_VIRTUAL_MEMORY_MAP_DESCRIPTORS];

#define VariablesBase  FixedPcdGet64(PcdFlashNvStorageVariableBase64)

#define VariablesSize  (FixedPcdGet32(PcdFlashNvStorageVariableSize)   +\
                       FixedPcdGet32(PcdFlashNvStorageFtwWorkingSize) + \
                       FixedPcdGet32(PcdFlashNvStorageFtwSpareSize))

/**
  Return the Virtual Memory Map of your platform

  This Virtual Memory Map is used by MemoryInitPei Module to initialize the MMU
  on your platform.

  @param[out]   VirtualMemoryMap    Array of ARM_MEMORY_REGION_DESCRIPTOR
                                    describing a Physical-to-Virtual Memory
                                    mapping. This array must be ended by a
                                    zero-filled entry

**/
VOID
ArmPlatformGetVirtualMemoryMap (
  IN ARM_MEMORY_REGION_DESCRIPTOR  **VirtualMemoryMap
  )
{
  UINTN                         Index = 0;
  ARM_MEMORY_REGION_DESCRIPTOR  *VirtualMemoryTable;
  // ROCK4D-DEBUG: static fallback table to bypass AllocatePages entirely
  // while we instrument the early HOB heap. AllocatePages hung on RK3576
  // ROCK 4D between SdramGetMemorySize and the table allocation; using a
  // BSS-resident table eliminates the HOB allocator from the critical path.
  STATIC ARM_MEMORY_REGION_DESCRIPTOR  mStaticVmt[MAX_VIRTUAL_MEMORY_MAP_DESCRIPTORS];

  CHKPT ('1');
  mSystemMemorySize = SdramGetMemorySize ();
  CHKPT ('2');
  // ROCK4D-DEBUG: skip DEBUG() between [2] and [3] entirely to rule out
  // any possibility of the print itself stalling (the macro could expand
  // even in RELEASE under certain Pcd configurations).
  // DEBUG ((DEBUG_INFO, "RAM: 0x%ll08X (Size 0x%ll08X)\n", mSystemMemoryBase, mSystemMemorySize));

  VirtualMemoryTable = mStaticVmt;
  CHKPT ('3');

  //
  // TF-A Region
  // Must be unmapped for the shared memory to retain its attributes.
  //
  VirtualMemoryTable[Index].PhysicalBase = 0x00000000;
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = 0x200000;
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_UNCACHED_UNBUFFERED;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_UNMAPPED_REGION;
  VirtualMemoryInfo[Index++].Name        = L"TF-A + Shared Memory";

  //
  // SoC layout dispatch.
  //
  // RK3588: FV/NV in low DRAM (FvBase=0x00200000, NV ~0x007Cxxxx), MMIO at
  // 0xF0000000-0xFFFFFFFF.
  //
  // RK3576 (e.g. ROCK 4D): FV is loaded by TF-A as BL33 directly into
  // mid-DRAM (FvBase=0x40800000), so VariablesBase lands above OP-TEE.
  // RK3576 MMIO is at 0x20000000-0x2FFFFFFF (UART0=0x2AD40000,
  // GIC=0x2A701000, USB=0x23000000, CRU=0x27200000, ...). The 0xF0000000
  // region used by RK3588 is *DRAM* on RK3576 and must NOT be mapped as
  // DEVICE.
  //
  // We discriminate on the FV/NV layout (cleanly avoids needing a separate
  // SoC ifdef inside this generic mem map).
  //
  if ((VariablesBase + VariablesSize) > 0x08400000) {
    //
    // ===== RK3576-style layout (BL33 loaded into mid-DRAM) =====
    //
    // RK3576 physical DRAM starts at 0x40000000, NOT at 0.
    //
    // Authority: TF-A plat/rockchip/rk3576/rk3576_def.h
    //     #define RK_DRAM_BASE  0x40000000
    //     #define TZRAM_BASE    RK_DRAM_BASE
    //     #define TZRAM_SIZE    SZ_1M
    //     #define BL31_BASE     (TZRAM_BASE + 0x40000)   -> 0x40040000
    // and BL31_BASE matches the atf-2 load address in our own FIT. With 4 GB
    // detected, DRAM is [0x40000000 .. 0x140000000), which is exactly what
    // vendor U-Boot hands to Linux ("Adding bank: 0x40200000 - 0x100000000"
    // plus "0x100000000 - 0x140000000").
    //
    // Everything below 0x40000000 is SoC address space, not DRAM. The map
    // used to declare three chunks of it as System RAM (inherited from the
    // RK3588 layout, where DRAM really does start at 0):
    //     [0x00200000 .. 0x08400000)   [0x09400000 .. 0x20000000)
    //     [0x30000000 .. 0x40000000)
    // Any access to those takes a synchronous external abort. Confirmed on
    // hardware: `dmem 0x30000000` in the UEFI Shell gives
    //     ESR=0x96000010 (DFSC 0b010000, sync external abort) FAR=0x30000000
    // and the Windows boot manager died the same way, because its preferred
    // ImageBase is 0x10000000 (inside the bogus "mid" region), so
    // PeCoffLoaderLoadImage memcpy'd .text straight into nothing.
    //
    // MMIO at [0x20000000 .. 0x30000000) is correct and stays (UART0
    // 0x2AD40000, GIC 0x2A701000, USB 0x23000000/0x23400000, GRF 0x26040000,
    // VOP2 0x27D00000, HDMI 0x27DA0000).
    //
    // Layout produced below:
    //   [0x20000000 .. 0x30000000)   RK3576 MMIO                   (DEVICE)
    //   [0x40200000 .. LowTop)       DRAM                          (WB)
    //
    // Deliberately left out, each for its own reason:
    //   [0x40000000 .. 0x40200000)   TF-A: TZRAM (BL31) + DDR_SHARE_MEM.
    //   [0xF0000000 .. 0x100000000)  Real DRAM on this SoC, but the previous
    //                                author observed an abort here. That was
    //                                most likely the same low-memory bug
    //                                misattributed, yet it is unverified, so
    //                                it stays excluded until someone probes
    //                                it with `dmem`.
    //   [0x100000000 .. 0x140000000) Real DRAM, 1 GB, never mapped because the
    //                                old `> 0x100000000` test compared a
    //                                *size* against an *address*. Adding it
    //                                needs the >32-bit MMU/GCD span checked
    //                                first; separate change.
    //
    #define RK3576_DRAM_BASE      0x40000000ULL
    #define RK3576_DRAM_SAFE_BASE 0x40200000ULL  /* above TZRAM + share mem */
    #define RK3576_LOW_DRAM_TOP   0xF0000000ULL

    /*
     * Reclaiming the last 1.25 GB.
     *
     * With DRAM at [0x40000000 .. 0x140000000) the region
     * [0xF0000000 .. 0x140000000) is ordinary DRAM: 256 MB that the old code
     * carved out as a "TZASC firewall hole" plus the 1 GB the dead
     * `> 0x100000000` test never reached. Both exclusions were reasoned from
     * the RK3588 layout, where 0xF0000000 really is an MMIO hole.
     *
     * The `dmem` probe this comment used to prescribe cannot answer the
     * question, and was tried on 2026-09-16 to make sure:
     *
     *   dmem 0xF0000000 0x20
     *   -> Data abort: Translation fault, second level
     *      ESR=0x96000006  FAR=0x00000000F0000000
     *
     * DFSC 0b000110 is a *translation* fault: the address is not in the page
     * tables. It could not have been, because this flag is what keeps it out
     * of them. The access never reached the bus, so it says nothing about
     * whether DRAM answers there. The distinguishing code would have been
     * DFSC 0b010000, a synchronous external abort (access issued, nobody
     * home). Probing an unmapped region to decide whether it is backed is
     * circular.
     *
     * So the only real test is to map it and use it: flip this to 1, boot,
     * and read `memmap`. Usable DRAM shows up as conventional memory and the
     * board runs; unbacked space shows up as an external abort the moment
     * anything touches it.  Done on 2026-09-17, no abort.
     *
     * Up to the last byte: the top 256 MB used to be left out as "a secure
     * pool of BL31 (OP-TEE TA memory, SCMI mailbox)".  There is none:
     *   - TF-A v2.14.0, the BL31 packed here, makes one DDR range secure,
     *     1024 to 1025 MB, its own TZRAM (plat/rockchip/rk3576/drivers/
     *     secure/firewall.c, fw_region_init).  The SCMI mailbox is at
     *     0x4010F000.  No OP-TEE is packed.
     *   - Under Rockchip's BL31 (binaries/rk3576_bl31_vendor.elf), U-Boot
     *     hands Linux everything up to 0x140000000 on a 4 GB board, and
     *     Linux 7.4 puts its first node data there (TaishanPi 3M, serial log
     *     of 2026-12-23: NODE_DATA(0) at 0x13f6e9700).
     */
    #define RK3576_MAP_FULL_DRAM      1

    //
    // SCMI shared memory, one page.
    //
    // This sits inside [0x40000000 .. 0x40200000), which is otherwise left
    // unmapped above as "TF-A: TZRAM (BL31) + DDR_SHARE_MEM".  TZRAM is
    // secure and must stay unmapped, but the share-memory half exists
    // precisely so the non-secure world can use it: rk3576.dtsi has
    //
    //     scmi_shmem: scmi-shmem@4010f000 { reg = <0x0 0x4010f000 0x0 0x100>; };
    //
    // and RkMtlLib writes the SCMI message there before ringing the SMC
    // doorbell.  Without this entry the first access faults:
    //
    //     Synchronous Exception at 0x12ECD3C3C   [ArmScmiDxe]
    //     ESR=0x96000006 FAR=0x4010F004        EC 0x25, ISS 0x06
    //
    // That is an EC 0x25 data abort, DFSC 0b000110, a level-2 translation fault, at
    // the shared memory + 4.  Measured on CM5-IO 2026-09-19, the first boot
    // with ArmScmiDxe enabled.
    //
    // Non-cacheable on purpose: BL31 reads and writes the same buffer, and
    // nothing here invalidates a cache line before looking at it.  The page
    // granularity is the MMU's, not the DT's 0x100.
    //
    VirtualMemoryTable[Index].PhysicalBase = FixedPcdGet64 (PcdRkMtlMailBoxBase) & ~(UINT64)EFI_PAGE_MASK;
    VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
    VirtualMemoryTable[Index].Length       = EFI_PAGE_SIZE;
    VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_UNCACHED_UNBUFFERED;
    VirtualMemoryInfo[Index].Type          = RK3576_MEM_RESERVED_REGION;
    VirtualMemoryInfo[Index++].Name        = L"SCMI Shared Memory";

    // RK3576 MMIO aperture (UART, GIC, SDHCI, SFC, CRU, USB, ...)
    VirtualMemoryTable[Index].PhysicalBase = 0x20000000;
    VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
    VirtualMemoryTable[Index].Length       = 0x10000000;
    VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_DEVICE;
    VirtualMemoryInfo[Index].Type          = RK3576_MEM_UNMAPPED_REGION;
    VirtualMemoryInfo[Index++].Name        = L"RK3576 MMIO";

    // DRAM. Note mSystemMemorySize is a *size*, so the top has to be
    // BASE + SIZE; the old code compared it against an address directly, which
    // only worked because RK3588's DRAM base is 0.
    //
    // The FV and the NV variable store sit inside this DRAM range (TF-A loads
    // the whole FD to 0x40600000), so, exactly as the RK3588 branch below
    // does, they get their own descriptors and are carved out of the System
    // RAM the allocator is allowed to hand out. Without that they are ordinary
    // free Conventional Memory, and nothing stops DXE from allocating over the
    // running firmware volume or the variable store.
    {
 #if RK3576_MAP_FULL_DRAM
      UINT64  DramTop = RK3576_DRAM_BASE + mSystemMemorySize;
 #else
      UINT64  DramTop = MIN (RK3576_DRAM_BASE + mSystemMemorySize,
                             RK3576_LOW_DRAM_TOP);
 #endif
      UINT64  FvBase  = FixedPcdGet64 (PcdFvBaseAddress);
      UINT64  FvSize  = FixedPcdGet32 (PcdFvSize);
      UINT64  RtStoreBase = FixedPcdGet64 (PcdRkFvbRuntimeStoreBase);
      UINT64  RtStoreSize = FixedPcdGet32 (PcdRkFvbRuntimeStoreSize);

      ASSERT (DramTop > RK3576_DRAM_SAFE_BASE);
      ASSERT (FvBase >= RK3576_DRAM_SAFE_BASE);
      ASSERT (FvBase + FvSize <= DramTop);

      // System RAM below the FV
      VirtualMemoryTable[Index].PhysicalBase = RK3576_DRAM_SAFE_BASE;
      VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
      VirtualMemoryTable[Index].Length       = FvBase - RK3576_DRAM_SAFE_BASE;
      VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
      VirtualMemoryInfo[Index].Type          = RK3576_MEM_BASIC_REGION;
      VirtualMemoryInfo[Index++].Name        = L"System RAM (< FV)";

      // Firmware Volume: allocated, because nothing else claims it and the
      // DXE allocator would otherwise be free to hand out the pages the
      // running firmware volume lives in.  As boot services data, like
      // ArmPlatformPkg's MemoryInitPeiLib does it: no runtime driver reads
      // the volume, so the OS gets the memory back after ExitBootServices.
      VirtualMemoryTable[Index].PhysicalBase = FvBase;
      VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
      VirtualMemoryTable[Index].Length       = FvSize;
      VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
      VirtualMemoryInfo[Index].Type          = RK3576_MEM_BOOT_REGION;
      VirtualMemoryInfo[Index++].Name        = L"UEFI FV";

      //
      // The NV variable store is deliberately NOT carved out here, even though
      // it sits just above the FV and the RK3588 branch below does reserve it.
      //
      // On RK3576 the store has an owner already: RkFvbDxe allocates it with
      // AllocatePages(AllocateAddress, EfiRuntimeServicesData) at exactly
      // PcdFlashNvStorageVariableBase64, because VariableRuntimeDxe locates the
      // FVB by matching that address. Reserving it here makes DxeCore consider
      // the pages allocated before RkFvbDxe runs, that AllocateAddress fails,
      // and RkFvbDxe falls back to AllocatePool at some heap address that no
      // longer matches the PCD. VariableRuntimeDxe then finds no valid store
      // and ASSERTs, and since PcdDebugPropertyMask has ASSERT_DEADLOOP set,
      // the board hangs before the display path ever runs.
      //
      // Verified on hardware: reserving it produced
      //   "Firmware Volume for Variable Store is corrupted"
      //   ASSERT [VariableRuntimeDxe] VariableDxe.c(548)
      // where the same firmware without the reservation boots through.
      //
      // So: leave it as ordinary System RAM and let RkFvbDxe claim it.
      //

      //
      // The runtime variable store (RK3576.fdf, RUNTIME_VARIABLE_STORE) is
      // carved out, unlike the NV store.  It is what RkFvbDxe reads first
      // thing on the next boot to recover variable writes an OS made, so no
      // allocation before RkFvbDxe may land on it, and RkFvbDxe does not
      // claim it itself: it uses it at this address.  Runtime data, so the
      // OS keeps its hands off it and maps it for runtime services.
      //
      ASSERT (RtStoreBase >= FvBase + FvSize);
      ASSERT (RtStoreBase + RtStoreSize <= VariablesBase);

      // System RAM between the FV and the runtime variable store
      VirtualMemoryTable[Index].PhysicalBase = FvBase + FvSize;
      VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
      VirtualMemoryTable[Index].Length       = RtStoreBase - (FvBase + FvSize);
      VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
      VirtualMemoryInfo[Index].Type          = RK3576_MEM_BASIC_REGION;
      VirtualMemoryInfo[Index++].Name        = L"System RAM (FV..RT store)";

      // Runtime variable store
      VirtualMemoryTable[Index].PhysicalBase = RtStoreBase;
      VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
      VirtualMemoryTable[Index].Length       = RtStoreSize;
      VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
      VirtualMemoryInfo[Index].Type          = RK3576_MEM_RUNTIME_REGION;
      VirtualMemoryInfo[Index++].Name        = L"Runtime Variable Store";

      // System RAM above it: the bulk of DRAM, including the NV store.
      VirtualMemoryTable[Index].PhysicalBase = RtStoreBase + RtStoreSize;
      VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
      VirtualMemoryTable[Index].Length       = DramTop - (RtStoreBase + RtStoreSize);
      VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
      VirtualMemoryInfo[Index].Type          = RK3576_MEM_BASIC_REGION;
      VirtualMemoryInfo[Index++].Name        = L"System RAM";
    }


    // End of Table
    VirtualMemoryTable[Index].PhysicalBase = 0;
    VirtualMemoryTable[Index].VirtualBase  = 0;
    VirtualMemoryTable[Index].Length       = 0;
    VirtualMemoryTable[Index++].Attributes = (ARM_MEMORY_REGION_ATTRIBUTES)0;

    ASSERT (Index <= MAX_VIRTUAL_MEMORY_MAP_DESCRIPTORS);

    *VirtualMemoryMap            = VirtualMemoryTable;
    VirtualMemoryInfoInitialized = TRUE;
    return;
  }

  //
  // ===== RK3588-style layout (FV/NV in low DRAM) =====
  //

  // Firmware Volume
  VirtualMemoryTable[Index].PhysicalBase = FixedPcdGet64 (PcdFvBaseAddress);
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = FixedPcdGet32 (PcdFvSize);
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_RESERVED_REGION;
  VirtualMemoryInfo[Index++].Name        = L"UEFI FV";

  // Variable Volume
  VirtualMemoryTable[Index].PhysicalBase = VariablesBase;
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = VariablesSize;
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_RUNTIME_REGION;
  VirtualMemoryInfo[Index++].Name        = L"Variable Store";

  // Base System RAM (< OP-TEE)
  VirtualMemoryTable[Index].PhysicalBase = VariablesBase + VariablesSize;
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = MIN (mSystemMemorySize, 0x08400000 - VirtualMemoryTable[Index].PhysicalBase);
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_BASIC_REGION;
  VirtualMemoryInfo[Index++].Name        = L"System RAM (< OP-TEE)";

  // OP-TEE Region
  VirtualMemoryTable[Index].PhysicalBase = 0x08400000;
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = 0x1000000;
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_RESERVED_REGION;
  VirtualMemoryInfo[Index++].Name        = L"OP-TEE";

  // Base System RAM (< 4GB)
  VirtualMemoryTable[Index].PhysicalBase = 0x08400000 + 0x1000000;
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = MIN (mSystemMemorySize, 0xF0000000 - VirtualMemoryTable[Index].PhysicalBase);
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_BASIC_REGION;
  VirtualMemoryInfo[Index++].Name        = L"System RAM (< 4GB)";

  // MMIO
  VirtualMemoryTable[Index].PhysicalBase = 0xF0000000;
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = 0x10000000;
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_DEVICE;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_UNMAPPED_REGION;
  VirtualMemoryInfo[Index++].Name        = L"MMIO";

  if (mSystemMemorySize > 0x100000000UL) {
    // Base System RAM >= 4GB
    VirtualMemoryTable[Index].PhysicalBase = 0x100000000;
    VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
    VirtualMemoryTable[Index].Length       = mSystemMemorySize - 0x100000000;
    VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
    VirtualMemoryInfo[Index].Type          = RK3576_MEM_BASIC_REGION;
    VirtualMemoryInfo[Index++].Name        = L"System RAM >= 4GB";
  }

  // MMIO > 32GB
  VirtualMemoryTable[Index].PhysicalBase = 0x0000000900000000UL;
  VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
  VirtualMemoryTable[Index].Length       = 0x0000000141400000UL;
  VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_DEVICE;
  VirtualMemoryInfo[Index].Type          = RK3576_MEM_UNMAPPED_REGION;
  VirtualMemoryInfo[Index++].Name        = L"MMIO > 32GB";

  if (mSystemMemoryBase + mSystemMemorySize > 0x3fc000000UL) {
    // Bad memory range 1
    VirtualMemoryTable[Index].PhysicalBase = 0x3fc000000;
    VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
    VirtualMemoryTable[Index].Length       = 0x500000;
    VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_UNCACHED_UNBUFFERED;
    VirtualMemoryInfo[Index].Type          = RK3576_MEM_RESERVED_REGION;
    VirtualMemoryInfo[Index++].Name        = L"BAD1";

    // Bad memory range 2
    VirtualMemoryTable[Index].PhysicalBase = 0x3fff00000;
    VirtualMemoryTable[Index].VirtualBase  = VirtualMemoryTable[Index].PhysicalBase;
    VirtualMemoryTable[Index].Length       = 0x100000;
    VirtualMemoryTable[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_UNCACHED_UNBUFFERED;
    VirtualMemoryInfo[Index].Type          = RK3576_MEM_RESERVED_REGION;
    VirtualMemoryInfo[Index++].Name        = L"BAD2";
  }

  // End of Table
  VirtualMemoryTable[Index].PhysicalBase = 0;
  VirtualMemoryTable[Index].VirtualBase  = 0;
  VirtualMemoryTable[Index].Length       = 0;
  VirtualMemoryTable[Index++].Attributes = (ARM_MEMORY_REGION_ATTRIBUTES)0;

  ASSERT (Index <= MAX_VIRTUAL_MEMORY_MAP_DESCRIPTORS);

  *VirtualMemoryMap            = VirtualMemoryTable;
  VirtualMemoryInfoInitialized = TRUE;
}

/**
  Return additional memory info not populated by the above call.

  This call should follow the one to ArmPlatformGetVirtualMemoryMap ().

**/
VOID
Rk3576PlatformGetVirtualMemoryInfo (
  IN RK3576_MEMORY_REGION_INFO  **MemoryInfo
  )
{
  ASSERT (VirtualMemoryInfo != NULL);

  if (!VirtualMemoryInfoInitialized) {
    DEBUG ((
      DEBUG_ERROR,
      "ArmPlatformGetVirtualMemoryMap must be called before Rk3576PlatformGetVirtualMemoryInfo.\n"
      ));
    return;
  }

  *MemoryInfo = VirtualMemoryInfo;
}
