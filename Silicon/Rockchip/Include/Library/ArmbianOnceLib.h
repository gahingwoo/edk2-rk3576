/** @file
 *
 *  Finding a U-Boot for "Armbian (U-Boot)": shared by the ArmbianOnce
 *  application, which acts on it, and PlatformBootManagerLib, which shows
 *  the boot option only when there is something for it to boot.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef ARMBIAN_ONCE_LIB_H_
#define ARMBIAN_ONCE_LIB_H_

#include <Uefi.h>
#include <ArmbianOnce.h>
#include <ArmbianPlan.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/DiskIo.h>

#define ARMBIAN_ONCE_SECTOR          512
#define ARMBIAN_ONCE_FIT_HEADER_MAX  SIZE_64KB

typedef enum {
  ArmbianOnceFitNone,
  ArmbianOnceFitFirmware,   // has /images/edk2: this firmware
  ArmbianOnceFitUBoot,      // another FIT, with an arm64 RK3576 U-Boot image in it
  ArmbianOnceFitOtherSoc    // an arm64 U-Boot for another SoC (RK3588, RK356x)
} ARMBIAN_ONCE_FIT_KIND;

typedef struct {
  EFI_HANDLE                  Handle;
  EFI_DEVICE_PATH_PROTOCOL    *DevicePath;
  EFI_BLOCK_IO_PROTOCOL       *BlockIo;
  EFI_DISK_IO_PROTOCOL        *DiskIo;
} ARMBIAN_ONCE_DISK;

//
// What the SPL can do.
//
typedef enum {
  ArmbianOnceSplNone,
  ArmbianOnceSplRequests,   // takes requests; U-Boot starts what it finds first
  ArmbianOnceSplCommands    // and gives U-Boot the command in the request
} ARMBIAN_ONCE_SPL;

typedef struct {
  CONST CHAR16        *Where;   // where the U-Boot is, for the log, or NULL
  ARMBIAN_ONCE_SPL    Spl;
  AP_MMC              Mmc;      // what that U-Boot calls the SD card and the eMMC
} ARMBIAN_ONCE_FOUND;

/**
  TRUE if Handle is on the Rockchip MMC controller at BaseAddress.
**/
BOOLEAN
EFIAPI
ArmbianOnceIsOnController (
  IN EFI_HANDLE  Handle,
  IN UINT64      BaseAddress
  );

/**
  Open Handle as a whole disk with media in it: not a partition, not an
  eMMC boot or general purpose hardware partition.
**/
BOOLEAN
EFIAPI
ArmbianOnceOpenDisk (
  IN  EFI_HANDLE         Handle,
  OUT ARMBIAN_ONCE_DISK  *Disk
  );

/**
  The whole-disk handle (user data area) on the MMC controller at
  BaseAddress, if it has media.
**/
BOOLEAN
EFIAPI
ArmbianOnceFindMmcDisk (
  IN  UINT64             BaseAddress,
  OUT ARMBIAN_ONCE_DISK  *Disk
  );

EFI_STATUS
EFIAPI
ArmbianOnceDiskRead (
  IN  ARMBIAN_ONCE_DISK  *Disk,
  IN  UINT64             Offset,
  IN  UINTN              Size,
  OUT VOID               *Buffer
  );

/**
  What kind of FIT starts at Header, and how many bytes it spans with its
  external data (rounded up to a sector).  A FIT that is not this firmware's
  counts as a U-Boot only if one of its images is os "u-boot", arch "arm64",
  and no image names another architecture; as one for another SoC when that
  image does not load into RK3576 DRAM.
**/
ARMBIAN_ONCE_FIT_KIND
EFIAPI
ArmbianOnceClassifyFit (
  IN  VOID   *Header,
  IN  UINTN  Size,
  OUT UINTN  *Extent  OPTIONAL
  );

/**
  ArmbianOnceClassifyFit on the FIT_HEADER_MAX bytes at sector Lba of Disk.
**/
ARMBIAN_ONCE_FIT_KIND
EFIAPI
ArmbianOnceClassifyFitOnDisk (
  IN  ARMBIAN_ONCE_DISK  *Disk,
  IN  UINT64             Lba,
  OUT UINTN              *Extent  OPTIONAL
  );

/**
  What U-Boot, whose FIT is at sector Lba of Disk, calls the SD card and the
  eMMC: from the /aliases of its device tree.  FALSE, and both not known, when
  that cannot be read.
**/
BOOLEAN
EFIAPI
ArmbianOnceMmcNumbers (
  IN  ARMBIAN_ONCE_DISK  *Disk,
  IN  UINT64             Lba,
  OUT AP_MMC             *Mmc
  );

/**
  What the SPL in the idbloader at sector 64 of Disk can do.
**/
ARMBIAN_ONCE_SPL
EFIAPI
ArmbianOnceDiskSpl (
  IN ARMBIAN_ONCE_DISK  *Disk
  );

/**
  What the SPL this board starts with can do: the one on the eMMC, or without
  one there that takes requests, the one on the SD card.
**/
ARMBIAN_ONCE_SPL
EFIAPI
ArmbianOnceBoardSpl (
  IN ARMBIAN_ONCE_DISK  *Emmc,
  IN ARMBIAN_ONCE_DISK  *Sd  OPTIONAL
  );

/**
  What the SPL in the idbloader in the SPI NOR (at 0x8000, where package.sh
  writes it) can do.  ArmbianOnceSplNone without a NOR flash driver.
**/
ARMBIAN_ONCE_SPL
EFIAPI
ArmbianOnceSpiSpl (
  VOID
  );

/**
  The kind of drive Handle is on or is, AP_DRIVE_*.
**/
UINT8
EFIAPI
ArmbianOnceDriveOf (
  IN EFI_HANDLE  Handle
  );

/**
  The drive in the optional data of an "Armbian (U-Boot)" boot option, or
  AP_DRIVE_ANY when there is none.
**/
UINT8
EFIAPI
ArmbianOnceOptionDrive (
  IN CONST VOID  *Data  OPTIONAL,
  IN UINTN       Size
  );

/**
  TRUE if the eMMC slot is on the disk and in no partition other than the
  firmware region.  On FALSE because of a partition, its first and last
  sector are returned (both 0 when the disk is too small).
**/
BOOLEAN
EFIAPI
ArmbianOnceSlotIsFree (
  IN  ARMBIAN_ONCE_DISK  *Emmc,
  OUT UINT64             *PartStart  OPTIONAL,
  OUT UINT64             *PartEnd    OPTIONAL
  );

/**
  Connect the SD card controller, so that its disk exists even when the
  boot discovery policy connects nothing.  Cheap when it is connected
  already, and when the slot is empty (the driver has card detect).
**/
VOID
EFIAPI
ArmbianOnceConnectSd (
  VOID
  );

/**
  Whether "Armbian (U-Boot)" has something to boot now:

  - a system that U-Boot can start on any connected disk
    (BootEntryUBootSystemIsHere), looked for last, and
  - an SPL that takes requests on the eMMC or the SD card, and
  - a U-Boot FIT at sector 0x4000 of the SD card, or at sector 0x4000 of
    the eMMC (this firmware then runs from the SD card), or at sector
    0x4000 of another whole disk (USB, NVMe), or already in the eMMC slot.

  With PcdArmbianOnceRequestOnSd (an SPI NOR board without eMMC): an SPL
  in the SPI NOR that takes requests, and a U-Boot FIT at sector 0x4000 of
  the SD card, the only place that SPL boots one from.

  A U-Boot that only exists as /usr/lib/linux-u-boot-<branch>-<board>/u-boot-rockchip.bin
  in a file system is not looked for here; the application still finds it.

  @param[out] Found  what was found

  @retval EFI_SUCCESS     there is a U-Boot to boot, and a system for it
  @retval EFI_NOT_FOUND   there is no U-Boot
  @retval EFI_NO_MEDIA    there is a U-Boot, and no system for it
  @retval EFI_UNSUPPORTED the SPL does not take requests
**/
EFI_STATUS
EFIAPI
ArmbianOnceProbe (
  OUT ARMBIAN_ONCE_FOUND  *Found
  );

/**
  A name for the system on the SD card, from the first file system on it
  that has one: "Armbian <VERSION> <DISTRIBUTION_CODENAME>" from
  /etc/armbian-release, else PRETTY_NAME from /etc/os-release or
  /usr/lib/os-release.

  @retval EFI_SUCCESS    Name holds it
  @retval EFI_NOT_FOUND  no such file on the card
**/
EFI_STATUS
EFIAPI
ArmbianOnceSdSystemName (
  OUT CHAR16  *Name,
  IN  UINTN   NameCount
  );

#endif // ARMBIAN_ONCE_LIB_H_
