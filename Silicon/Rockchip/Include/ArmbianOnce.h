/** @file
 *
 *  The request record ArmbianOnce leaves on the eMMC for the SPL.
 *
 *  The SPL side is uboot/v2026.10/0001-rockchip-spl-boot-another-U-Boot-FIT-
 *  once-on-request.patch (arch/arm/mach-rockchip/spl-armbian-once.c).  The
 *  two must agree on everything in this file.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef ARMBIAN_ONCE_H_
#define ARMBIAN_ONCE_H_

//
// eMMC user area, 512-byte sectors.
//
#define ARMBIAN_ONCE_FIT_LBA       0x4000   // where every Rockchip SPL looks for its FIT
#define ARMBIAN_ONCE_REQUEST_LBA   0x3FFF   // the sector just below it
#define ARMBIAN_ONCE_SLOT_LBA      0x10000  // 32 MiB: a copied U-Boot FIT
#define ARMBIAN_ONCE_SLOT_SECTORS  0x8000   // 16 MiB, to 48 MiB

#define ARMBIAN_ONCE_MAGIC    "ARMBONCE"
#define ARMBIAN_ONCE_VERSION  1

#define ARMBIAN_ONCE_TARGET_SD         1    // the FIT at sector 0x4000 of the SD card
#define ARMBIAN_ONCE_TARGET_EMMC_SLOT  2    // the copy at ARMBIAN_ONCE_SLOT_LBA
#define ARMBIAN_ONCE_TARGET_EMMC_FIT   3    // a U-Boot FIT at sector 0x4000 of the eMMC

//
// An RK3576 U-Boot loads into DRAM, which starts at 1 GiB.  A U-Boot built
// for RK3588 or RK356x (DRAM at 0) loads below.
//
#define ARMBIAN_ONCE_UBOOT_LOAD_MIN  0x40000000
#define ARMBIAN_ONCE_UBOOT_LOAD_END  0x50000000

//
// The SPL prints this string, so it is in every SPL that can do it.
//
#define ARMBIAN_ONCE_SPL_TAG  "ArmbianOnce/1"

//
// This one is in an SPL that gives U-Boot the command in the request.  An
// older one has U-Boot go through all drives, and ignores Command.
//
#define ARMBIAN_ONCE_SPL_COMMAND_TAG  "ArmbianCommand/1"

#pragma pack(1)
typedef struct {
  CHAR8     Magic[8];
  UINT32    Version;
  UINT32    Target;
  UINT32    SlotSector;     // ARMBIAN_ONCE_SLOT_LBA for TARGET_EMMC_SLOT, else 0
  UINT32    Reserved;
  CHAR8     Command[484];   // for U-Boot, NUL terminated; empty: the SPL's own
  UINT32    Crc32;          // CRC-32 (IEEE) of the 508 bytes before it
} ARMBIAN_ONCE_REQUEST;

//
// The optional data of an "Armbian (U-Boot)" boot option: the drive it is for
// (AP_DRIVE_*, ArmbianPlan.h).  Without it, whichever U-Boot finds first.
//
typedef struct {
  UINT32    Signature;
  UINT32    Drive;
} ARMBIAN_ONCE_OPTION;
#pragma pack()

#define ARMBIAN_ONCE_OPTION_SIGNATURE  SIGNATURE_32 ('A', 'R', 'M', 'D')

#endif // ARMBIAN_ONCE_H_
