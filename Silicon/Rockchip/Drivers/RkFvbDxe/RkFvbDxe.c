/** @file
 *
 *  Firmware Volume Block driver for non-volatile data storage on
 *  SPI NOR (persistent at runtime) or SD/eMMC (persistent only at boot time).
 *
 *  Copyright (c) 2011 - 2014, ARM Ltd. All rights reserved.
 *  Copyright (c) 2017 Marvell International Ltd.
 *  Copyright (c) 2021-2022 Rockchip Electronics Co., Ltd.
 *  Copyright (c) 2023, Jared McNeill <jmcneill@invisible.ca>
 *  Copyright (c) 2023-2024, Mario Bălănică <mariobalanica02@gmail.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/FdtLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/RkAtagsLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeLib.h>
#include <Protocol/DiskHandover.h>
#include <Protocol/DiskIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/ResetNotification.h>
#include <Guid/NvVarStoreFormatted.h>
#include <Guid/SystemNvDataGuid.h>
#include <Guid/VariableFormat.h>
#include <Guid/EventGroup.h>
#include <Guid/FullResetRequest.h>

#include "RkFvbDxe.h"

STATIC RKATAG_BOOTDEV_TYPE  mBootDeviceType;

// This matches the expected SPL boot order.
STATIC FVB_RK_BOOT_DEVICE  mFvbSecondaryRkBootDevices[] = {
  { RkAtagBootDevTypeSd0,  FixedPcdGet32 (PcdRkSdmmcBaseAddress)  },
  { RkAtagBootDevTypeEmmc, FixedPcdGet32 (PcdDwcSdhciBaseAddress) },
};

STATIC EFI_EVENT         mFvbVirtualAddrChangeEvent;
STATIC BOOLEAN           mFvbNvFromFit;     // FvbOffset is the FIT's nvdata image
STATIC FVB_DEVICE        *mFvbDevice;
STATIC CONST FVB_DEVICE  mRkFvbFlashInstanceTemplate = {
  NULL,  // SpiFlashProtocol ... NEED TO BE FILLED
  FALSE, // IsSpiFlashAvailable ... NEED TO BE FILLED
  FALSE, // IsFvbHeaderValid ... NEED TO BE FILLED

  NULL,  // DiskDevice ... NEED TO BE FILLED
  0,     // DiskMediaId ... NEED TO BE FILLED
  FALSE, // DiskDataInvalidated ... NEED TO BE FILLED
  FALSE, // DiskHandedOver

  NULL, // Handle ... NEED TO BE FILLED

  FVB_FLASH_SIGNATURE, // Signature

  0,          // DeviceBaseAddress ... NEED TO BE FILLED
  0,          // RegionBaseAddress ... NEED TO BE FILLED
  SIZE_256KB, // Size
  0,          // FvbOffset ... NEED TO BE FILLED
  0,          // FvbSize ... NEED TO BE FILLED
  0,          // StartLba

  {
    0,     // MediaId ... NEED TO BE FILLED
    FALSE, // RemovableMedia
    TRUE,  // MediaPresent
    FALSE, // LogicalPartition
    FALSE, // ReadOnly
    FALSE, // WriteCaching;
    0,     // BlockSize ... NEED TO BE FILLED
    4,     // IoAlign
    0,     // LastBlock ... NEED TO BE FILLED
    0,     // LowestAlignedLba
    1,     // LogicalBlocksPerPhysicalBlock
  }, // Media;

  {
    FvbGetAttributes,       // GetAttributes
    FvbSetAttributes,       // SetAttributes
    FvbGetPhysicalAddress,  // GetPhysicalAddress
    FvbGetBlockSize,        // GetBlockSize
    FvbRead,                // Read
    FvbWrite,               // Write
    FvbEraseBlocks,         // EraseBlocks
    NULL,                   // ParentHandle
  }, //  FvbProtocol;

  {
    {
      {
        HARDWARE_DEVICE_PATH,
        HW_VENDOR_DP,
        {
          (UINT8)sizeof (VENDOR_DEVICE_PATH),
          (UINT8)((sizeof (VENDOR_DEVICE_PATH)) >> 8)
        }
      },
      { 0xfc0cb972,                        0x21df, 0x44d2, { 0x92, 0xa5, 0x78, 0x98, 0x99, 0xcb, 0xf6, 0x61 }
      }
    },
    {
      END_DEVICE_PATH_TYPE,
      END_ENTIRE_DEVICE_PATH_SUBTYPE,
      { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 }
    }
  } // DevicePath
};

//
// The Firmware Volume Block Protocol is the low-level interface
// to a firmware volume. File-level access to a firmware volume
// should not be done using the Firmware Volume Block Protocol.
// Normal access to a firmware volume must use the Firmware
// Volume Protocol. Typically, only the file system driver that
// produces the Firmware Volume Protocol will bind to the
// Firmware Volume Block Protocol.
//

/**
  Initialises the FV Header and Variable Store Header
  to support variable operations.

  @param[in]  Ptr - Location to initialise the headers

**/
STATIC
EFI_STATUS
FvbInitFvAndVariableStoreHeaders (
  IN FVB_DEVICE  *FlashInstance
  )
{
  EFI_FIRMWARE_VOLUME_HEADER  *FirmwareVolumeHeader;
  VARIABLE_STORE_HEADER       *VariableStoreHeader;
  EFI_STATUS                  Status;
  VOID                        *Headers;
  UINTN                       HeadersLength;
  UINTN                       BlockSize;

  HeadersLength = sizeof (EFI_FIRMWARE_VOLUME_HEADER) +
                  sizeof (EFI_FV_BLOCK_MAP_ENTRY) +
                  sizeof (VARIABLE_STORE_HEADER);
  Headers = AllocateZeroPool (HeadersLength);

  BlockSize = FlashInstance->Media.BlockSize;

  //
  // FirmwareVolumeHeader->FvLength is declared to have the Variable area
  // AND the FTW working area AND the FTW Spare contiguous.
  //
  ASSERT (
    PcdGet64 (PcdFlashNvStorageVariableBase64) +
    PcdGet32 (PcdFlashNvStorageVariableSize) ==
    PcdGet64 (PcdFlashNvStorageFtwWorkingBase64)
    );
  ASSERT (
    PcdGet64 (PcdFlashNvStorageFtwWorkingBase64) +
    PcdGet32 (PcdFlashNvStorageFtwWorkingSize) ==
    PcdGet64 (PcdFlashNvStorageFtwSpareBase64)
    );

  // Check if the size of the area is at least one block size
  ASSERT (
    (PcdGet32 (PcdFlashNvStorageVariableSize) > 0) &&
    (PcdGet32 (PcdFlashNvStorageVariableSize) / BlockSize > 0)
    );
  ASSERT (
    (PcdGet32 (PcdFlashNvStorageFtwWorkingSize) > 0) &&
    (PcdGet32 (PcdFlashNvStorageFtwWorkingSize) / BlockSize > 0)
    );
  ASSERT (
    (PcdGet32 (PcdFlashNvStorageFtwSpareSize) > 0) &&
    (PcdGet32 (PcdFlashNvStorageFtwSpareSize) / BlockSize > 0)
    );

  // Ensure the Variable areas are aligned on block size boundaries
  // ASSERT ((PcdGet64 (PcdFlashNvStorageVariableBase64) % BlockSize) == 0);
  ASSERT ((PcdGet64 (PcdFlashNvStorageFtwWorkingBase64) % BlockSize) == 0);
  ASSERT ((PcdGet64 (PcdFlashNvStorageFtwSpareBase64) % BlockSize) == 0);

  //
  // EFI_FIRMWARE_VOLUME_HEADER
  //
  FirmwareVolumeHeader = (EFI_FIRMWARE_VOLUME_HEADER *)Headers;
  CopyGuid (&FirmwareVolumeHeader->FileSystemGuid, &gEfiSystemNvDataFvGuid);
  FirmwareVolumeHeader->FvLength   = FlashInstance->FvbSize;
  FirmwareVolumeHeader->Signature  = EFI_FVH_SIGNATURE;
  FirmwareVolumeHeader->Attributes = EFI_FVB2_READ_ENABLED_CAP |
                                     EFI_FVB2_READ_STATUS |
                                     EFI_FVB2_STICKY_WRITE |
                                     EFI_FVB2_ERASE_POLARITY |
                                     EFI_FVB2_WRITE_STATUS |
                                     EFI_FVB2_WRITE_ENABLED_CAP |
                                     EFI_FVB2_MEMORY_MAPPED;

  FirmwareVolumeHeader->HeaderLength = sizeof (EFI_FIRMWARE_VOLUME_HEADER) +
                                       sizeof (EFI_FV_BLOCK_MAP_ENTRY);
  FirmwareVolumeHeader->Revision              = EFI_FVH_REVISION;
  FirmwareVolumeHeader->BlockMap[0].NumBlocks = FlashInstance->Media.LastBlock + 1;
  FirmwareVolumeHeader->BlockMap[0].Length    = FlashInstance->Media.BlockSize;
  FirmwareVolumeHeader->BlockMap[1].NumBlocks = 0;
  FirmwareVolumeHeader->BlockMap[1].Length    = 0;
  FirmwareVolumeHeader->Checksum              = CalculateCheckSum16 (
                                                  (UINT16 *)FirmwareVolumeHeader,
                                                  FirmwareVolumeHeader->HeaderLength
                                                  );

  //
  // VARIABLE_STORE_HEADER
  //
  VariableStoreHeader = (VOID *)((UINTN)Headers +
                                 FirmwareVolumeHeader->HeaderLength);
  CopyGuid (&VariableStoreHeader->Signature, &gEfiAuthenticatedVariableGuid);
  VariableStoreHeader->Size = PcdGet32 (PcdFlashNvStorageVariableSize) -
                              FirmwareVolumeHeader->HeaderLength;
  VariableStoreHeader->Format = VARIABLE_STORE_FORMATTED;
  VariableStoreHeader->State  = VARIABLE_STORE_HEALTHY;

  // Install the combined super-header in the flash device
  Status = FvbWrite (&FlashInstance->FvbProtocol, 0, 0, &HeadersLength, Headers);

  FreePool (Headers);

  return Status;
}

/**
  Check the integrity of firmware volume header.

  @param[in] FwVolHeader - A pointer to a firmware volume header

  @retval  EFI_SUCCESS   - The firmware volume is consistent
  @retval  EFI_NOT_FOUND - The firmware volume has been corrupted.

**/
STATIC
EFI_STATUS
FvbValidateFvHeaderAt (
  IN  FVB_DEVICE  *FlashInstance,
  IN  UINTN       Address
  )
{
  UINT16                      Checksum;
  EFI_FIRMWARE_VOLUME_HEADER  *FwVolHeader;
  VARIABLE_STORE_HEADER       *VariableStoreHeader;
  UINTN                       VariableStoreLength;

  FwVolHeader = (EFI_FIRMWARE_VOLUME_HEADER *)Address;

  // Verify the header revision, header signature, length
  if ((FwVolHeader->Revision  != EFI_FVH_REVISION) ||
      (FwVolHeader->Signature != EFI_FVH_SIGNATURE) ||
      (FwVolHeader->FvLength  != FlashInstance->FvbSize))
  {
    DEBUG ((
      DEBUG_ERROR,
      "%a: No Firmware Volume header present\n",
      __FUNCTION__
      ));
    return EFI_NOT_FOUND;
  }

  // Check the Firmware Volume Guid
  if (!CompareGuid (&FwVolHeader->FileSystemGuid, &gEfiSystemNvDataFvGuid)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Firmware Volume Guid non-compatible\n",
      __FUNCTION__
      ));
    return EFI_NOT_FOUND;
  }

  // Verify the header checksum
  Checksum = CalculateSum16 ((UINT16 *)FwVolHeader, FwVolHeader->HeaderLength);
  if (Checksum != 0) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: FV checksum is invalid (Checksum:0x%x)\n",
      __FUNCTION__,
      Checksum
      ));
    return EFI_NOT_FOUND;
  }

  VariableStoreHeader = (VOID *)((UINTN)FwVolHeader + FwVolHeader->HeaderLength);

  // Check the Variable Store Guid
  if (!CompareGuid (&VariableStoreHeader->Signature, &gEfiVariableGuid) &&
      !CompareGuid (
         &VariableStoreHeader->Signature,
         &gEfiAuthenticatedVariableGuid
         ))
  {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Variable Store Guid non-compatible\n",
      __FUNCTION__
      ));
    return EFI_NOT_FOUND;
  }

  VariableStoreLength = PcdGet32 (PcdFlashNvStorageVariableSize) -
                        FwVolHeader->HeaderLength;
  if (VariableStoreHeader->Size != VariableStoreLength) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Variable Store Length does not match\n",
      __FUNCTION__
      ));
    return EFI_NOT_FOUND;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
FvbValidateFvHeader (
  IN  FVB_DEVICE  *FlashInstance
  )
{
  return FvbValidateFvHeaderAt (FlashInstance, FlashInstance->RegionBaseAddress);
}

/**
 The GetAttributes() function retrieves the attributes and
 current settings of the block.

 @param This         Indicates the EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL instance.

 @param Attributes   Pointer to EFI_FVB_ATTRIBUTES_2 in which the attributes and
                     current settings are returned.
                     Type EFI_FVB_ATTRIBUTES_2 is defined in
                     EFI_FIRMWARE_VOLUME_HEADER.

 @retval EFI_SUCCESS The firmware volume attributes were returned.

 **/
EFI_STATUS
EFIAPI
FvbGetAttributes (
  IN CONST  EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  OUT       EFI_FVB_ATTRIBUTES_2                 *Attributes
  )
{
  EFI_FIRMWARE_VOLUME_HEADER  *FwVolHeader;
  EFI_FVB_ATTRIBUTES_2        *FlashFvbAttributes;
  FVB_DEVICE                  *FlashInstance;

  FlashInstance = INSTANCE_FROM_FVB_THIS (This);

  FwVolHeader        = (EFI_FIRMWARE_VOLUME_HEADER *)FlashInstance->RegionBaseAddress;
  FlashFvbAttributes = (EFI_FVB_ATTRIBUTES_2 *)&(FwVolHeader->Attributes);

  *Attributes = *FlashFvbAttributes;

  return EFI_SUCCESS;
}

/**
 The SetAttributes() function sets configurable firmware volume attributes
 and returns the new settings of the firmware volume.


 @param This                     EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL instance.

 @param Attributes               On input, Attributes is a pointer to
                                 EFI_FVB_ATTRIBUTES_2 that contains the desired
                                 firmware volume settings.
                                 On successful return, it contains the new
                                 settings of the firmware volume.

 @retval EFI_SUCCESS             The firmware volume attributes were returned.

 @retval EFI_INVALID_PARAMETER   The attributes requested are in conflict with
                                 the capabilities as declared in the firmware
                                 volume header.

 **/
EFI_STATUS
EFIAPI
FvbSetAttributes (
  IN CONST  EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN OUT    EFI_FVB_ATTRIBUTES_2                 *Attributes
  )
{
  EFI_FVB_ATTRIBUTES_2  OldAttributes;
  EFI_FVB_ATTRIBUTES_2  FlashFvbAttributes;
  EFI_FVB_ATTRIBUTES_2  UnchangedAttributes;
  FVB_DEVICE            *FlashInstance;
  UINT32                Capabilities;
  UINT32                OldStatus;
  UINT32                NewStatus;

  FlashInstance = INSTANCE_FROM_FVB_THIS (This);

  //
  // Obtain attributes from FVB header
  //
  FvbGetAttributes (This, &FlashFvbAttributes);

  OldAttributes = FlashFvbAttributes;
  Capabilities  = OldAttributes & EFI_FVB2_CAPABILITIES;
  OldStatus     = OldAttributes & EFI_FVB2_STATUS;
  NewStatus     = *Attributes & EFI_FVB2_STATUS;

  UnchangedAttributes = EFI_FVB2_READ_DISABLED_CAP  | \
                        EFI_FVB2_READ_ENABLED_CAP   | \
                        EFI_FVB2_WRITE_DISABLED_CAP | \
                        EFI_FVB2_WRITE_ENABLED_CAP  | \
                        EFI_FVB2_LOCK_CAP           | \
                        EFI_FVB2_STICKY_WRITE       | \
                        EFI_FVB2_ERASE_POLARITY     | \
                        EFI_FVB2_READ_LOCK_CAP      | \
                        EFI_FVB2_WRITE_LOCK_CAP     | \
                        EFI_FVB2_ALIGNMENT          | \
                        EFI_FVB2_MEMORY_MAPPED;

  //
  // Some attributes of FV is read only can *not* be set
  //
  if ((OldAttributes & UnchangedAttributes) ^
      (*Attributes & UnchangedAttributes))
  {
    return EFI_INVALID_PARAMETER;
  }

  //
  // If firmware volume is locked, no status bit can be updated
  //
  if (OldAttributes & EFI_FVB2_LOCK_STATUS) {
    if (OldStatus ^ NewStatus) {
      return EFI_ACCESS_DENIED;
    }
  }

  //
  // Test read disable
  //
  if ((Capabilities & EFI_FVB2_READ_DISABLED_CAP) == 0) {
    if ((NewStatus & EFI_FVB2_READ_STATUS) == 0) {
      return EFI_INVALID_PARAMETER;
    }
  }

  //
  // Test read enable
  //
  if ((Capabilities & EFI_FVB2_READ_ENABLED_CAP) == 0) {
    if (NewStatus & EFI_FVB2_READ_STATUS) {
      return EFI_INVALID_PARAMETER;
    }
  }

  //
  // Test write disable
  //
  if ((Capabilities & EFI_FVB2_WRITE_DISABLED_CAP) == 0) {
    if ((NewStatus & EFI_FVB2_WRITE_STATUS) == 0) {
      return EFI_INVALID_PARAMETER;
    }
  }

  //
  // Test write enable
  //
  if ((Capabilities & EFI_FVB2_WRITE_ENABLED_CAP) == 0) {
    if (NewStatus & EFI_FVB2_WRITE_STATUS) {
      return EFI_INVALID_PARAMETER;
    }
  }

  //
  // Test lock
  //
  if ((Capabilities & EFI_FVB2_LOCK_CAP) == 0) {
    if (NewStatus & EFI_FVB2_LOCK_STATUS) {
      return EFI_INVALID_PARAMETER;
    }
  }

  FlashFvbAttributes = FlashFvbAttributes & (0xFFFFFFFF & (~EFI_FVB2_STATUS));
  FlashFvbAttributes = FlashFvbAttributes | NewStatus;
  *Attributes        = FlashFvbAttributes;

  return EFI_SUCCESS;
}

/**
 The GetPhysicalAddress() function retrieves the base address of
 a memory-mapped firmware volume. This function should be called
 only for memory-mapped firmware volumes.

 @param This               EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL instance.

 @param Address            Pointer to a caller-allocated
                           EFI_PHYSICAL_ADDRESS that, on successful
                           return from GetPhysicalAddress(), contains the
                           base address of the firmware volume.

 @retval EFI_SUCCESS       The firmware volume base address was returned.

 @retval EFI_NOT_SUPPORTED The firmware volume is not memory mapped.

 **/
EFI_STATUS
EFIAPI
FvbGetPhysicalAddress (
  IN CONST  EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  OUT       EFI_PHYSICAL_ADDRESS                 *Address
  )
{
  FVB_DEVICE  *FlashInstance;

  ASSERT (Address != NULL);

  FlashInstance = INSTANCE_FROM_FVB_THIS (This);

  *Address = FlashInstance->RegionBaseAddress;

  return EFI_SUCCESS;
}

/**
 The GetBlockSize() function retrieves the size of the requested
 block. It also returns the number of additional blocks with
 the identical size. The GetBlockSize() function is used to
 retrieve the block map (see EFI_FIRMWARE_VOLUME_HEADER).


 @param This                     EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL instance.

 @param Lba                      Indicates the block whose size to return

 @param BlockSize                Pointer to a caller-allocated UINTN in which
                                 the size of the block is returned.

 @param NumberOfBlocks           Pointer to a caller-allocated UINTN in
                                 which the number of consecutive blocks,
                                 starting with Lba, is returned. All
                                 blocks in this range have a size of
                                 BlockSize.


 @retval EFI_SUCCESS             The firmware volume base address was returned.

 @retval EFI_INVALID_PARAMETER   The requested LBA is out of range.

 **/
EFI_STATUS
EFIAPI
FvbGetBlockSize (
  IN CONST  EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN        EFI_LBA                              Lba,
  OUT       UINTN                                *BlockSize,
  OUT       UINTN                                *NumberOfBlocks
  )
{
  FVB_DEVICE  *FlashInstance;

  FlashInstance = INSTANCE_FROM_FVB_THIS (This);

  if (Lba > FlashInstance->Media.LastBlock) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Error: Requested LBA %ld is beyond the last available LBA (%ld).\n",
      __FUNCTION__,
      Lba,
      FlashInstance->Media.LastBlock
      ));
    return EFI_INVALID_PARAMETER;
  } else {
    // Assume equal sized blocks in all flash devices
    *BlockSize      = (UINTN)FlashInstance->Media.BlockSize;
    *NumberOfBlocks = (UINTN)(FlashInstance->Media.LastBlock - Lba + 1);

    return EFI_SUCCESS;
  }
}

/**
 Reads the specified number of bytes into a buffer from the specified block.

 The Read() function reads the requested number of bytes from the
 requested block and stores them in the provided buffer.
 Implementations should be mindful that the firmware volume
 might be in the ReadDisabled state. If it is in this state,
 the Read() function must return the status code
 EFI_ACCESS_DENIED without modifying the contents of the
 buffer. The Read() function must also prevent spanning block
 boundaries. If a read is requested that would span a block
 boundary, the read must read up to the boundary but not
 beyond. The output parameter NumBytes must be set to correctly
 indicate the number of bytes actually read. The caller must be
 aware that a read may be partially completed.

 @param This                 EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL instance.

 @param Lba                  The starting logical block index from which to read

 @param Offset               Offset into the block at which to begin reading.

 @param NumBytes             Pointer to a UINTN.
                             At entry, *NumBytes contains the total size of the
                             buffer.
                             At exit, *NumBytes contains the total number of
                             bytes read.

 @param Buffer               Pointer to a caller-allocated buffer that will be
                             used to hold the data that is read.

 @retval EFI_SUCCESS         The firmware volume was read successfully, and
                             contents are in Buffer.

 @retval EFI_BAD_BUFFER_SIZE Read attempted across an LBA boundary.
                             On output, NumBytes contains the total number of
                             bytes returned in Buffer.

 @retval EFI_ACCESS_DENIED   The firmware volume is in the ReadDisabled state.

 @retval EFI_DEVICE_ERROR    The block device is not functioning correctly and
                             could not be read.

 **/
EFI_STATUS
EFIAPI
FvbRead (
  IN CONST  EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN        EFI_LBA                              Lba,
  IN        UINTN                                Offset,
  IN OUT    UINTN                                *NumBytes,
  IN OUT    UINT8                                *Buffer
  )
{
  FVB_DEVICE  *FlashInstance;
  UINTN       BlockSize;
  UINTN       DataOffset;

  FlashInstance = INSTANCE_FROM_FVB_THIS (This);

  // Cache the block size to avoid de-referencing pointers all the time
  BlockSize = FlashInstance->Media.BlockSize;

  //
  // The read must not span block boundaries.
  // We need to check each variable individually because adding two large
  // values together overflows.
  //
  if ((Offset               >= BlockSize) ||
      (*NumBytes            >  BlockSize) ||
      ((Offset + *NumBytes) >  BlockSize))
  {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Wrong buffer size: (Offset=0x%x + NumBytes=0x%x) > BlockSize=0x%x\n",
      __FUNCTION__,
      Offset,
      *NumBytes,
      BlockSize
      ));
    return EFI_BAD_BUFFER_SIZE;
  }

  // No bytes to read
  if (*NumBytes == 0) {
    return EFI_SUCCESS;
  }

  DataOffset = GET_DATA_OFFSET (
                 FlashInstance->RegionBaseAddress + Offset,
                 FlashInstance->StartLba + Lba,
                 FlashInstance->Media.BlockSize
                 );

  // Read the memory-mapped data
  CopyMem (Buffer, (UINTN *)DataOffset, *NumBytes);

  return EFI_SUCCESS;
}

/*
 * Runtime variable store (SD and eMMC only).
 *
 * After ExitBootServices the OS owns the SD/eMMC controller, so SetVariable()
 * cannot write the store back to the medium: driving the controller from a
 * runtime service would interleave with the OS's own commands on it.  Until
 * now those writes reached only the in-memory store, which the SPL replaced
 * with the copy on the medium at the next boot.  That is why boot entries
 * written by efibootmgr and bcdboot never appeared.
 *
 * Instead, every NV write made after ExitBootServices (and any write the
 * firmware itself had not dumped yet when the OS took over) leaves a full,
 * checksummed image of the store in PcdRkFvbRuntimeStoreBase: DRAM that the
 * memory map reserves as runtime data and that the boot chain does not load
 * anything into.  On the next boot RkFvbDxe takes that image instead of the
 * one the SPL loaded, before the variable driver starts, and the ordinary
 * EndOfDxe dump writes it to the medium.  The record is dropped once that
 * dump succeeds.
 *
 * This needs DRAM to keep its contents across the reset.  A warm reset
 * (PSCI SYSTEM_RESET, a CRU global soft reset on RK3576) does not remove
 * DRAM power; a power cut does, and loses whatever had not been committed.
 * Either way the CRCs decide: a damaged record is dropped, never applied.
 *
 * The record also carries the CRC32 of the store on the medium that the
 * writes were made on top of.  It is applied only if the SPL loaded exactly
 * that store, so a reflashed or different medium is never overwritten with
 * an old record.
 */

STATIC
UINT32
FvbRuntimeStoreHeaderCrc (
  IN FVB_RUNTIME_STORE_HEADER  *Header
  )
{
  FVB_RUNTIME_STORE_HEADER  Copy;

  CopyMem (&Copy, Header, sizeof (Copy));
  Copy.Signature = 0;
  Copy.HeaderCrc = 0;
  return CalculateCrc32 (&Copy, sizeof (Copy));
}

//
// Runtime store diagnostics (see FVB_RT_DIAG in RkFvbDxe.h).  Everything up
// to FvbRtReport() is called after ExitBootServices too, so the same rules
// apply as for FvbRuntimeStoreUpdate(): no boot services, no DEBUG().
//
STATIC UINT32  mRtDiagBoot;

STATIC
FVB_RT_DIAG *
FvbRtDiag (
  IN FVB_DEVICE  *FlashInstance
  )
{
  return (FVB_RT_DIAG *)(FlashInstance->RuntimeStoreBase + FVB_RT_DIAG_OFFSET);
}

STATIC
VOID
FvbRtDiagSeal (
  IN FVB_RT_DIAG  *Diag
  )
{
  Diag->Crc = 0;
  Diag->Crc = CalculateCrc32 (Diag, sizeof (*Diag));
  WriteBackDataCacheRange (Diag, sizeof (*Diag));
}

STATIC
VOID
FvbRtDiagEvent (
  IN FVB_DEVICE  *FlashInstance,
  IN UINT32      Events
  )
{
  FVB_RT_DIAG  *Diag;

  if (FlashInstance->RuntimeStoreBase == 0) {
    return;
  }

  Diag          = FvbRtDiag (FlashInstance);
  Diag->Events |= Events;
  if ((Events & FVB_RT_EV_RT_WRITE) != 0) {
    Diag->RtWrites++;
  }

  FvbRtDiagSeal (Diag);
}

STATIC
VOID
FvbRtCanaryPut (
  IN UINT64  Address,
  IN UINT64  Signature
  )
{
  FVB_RT_CANARY  *Canary;

  Canary            = (FVB_RT_CANARY *)(UINTN)Address;
  Canary->Signature = Signature;
  Canary->Address   = Address;
  Canary->Boot      = mRtDiagBoot;
  Canary->Crc       = CalculateCrc32 (Canary, OFFSET_OF (FVB_RT_CANARY, Crc));
  WriteBackDataCacheRange (Canary, sizeof (*Canary));
}

/**
  NULL if the canary at Address is intact, else what is wrong with it.
  Boot 0 accepts any boot generation.
**/
STATIC
CONST CHAR8 *
FvbRtCanaryCheck (
  IN UINT64  Address,
  IN UINT64  Signature,
  IN UINT32  Boot
  )
{
  FVB_RT_CANARY  *Canary;

  Canary = (FVB_RT_CANARY *)(UINTN)Address;
  if (Canary->Signature != Signature) {
    return "absent";
  }

  if (Canary->Crc != CalculateCrc32 (Canary, OFFSET_OF (FVB_RT_CANARY, Crc))) {
    return "damaged";
  }

  if (Canary->Address != Address) {
    return "moved";
  }

  if ((Boot != 0) && (Canary->Boot != Boot)) {
    return "stale";
  }

  return NULL;
}

/**
  The two canaries inside the runtime store range, past the record.  Only
  called in physical mode (ExitBootServices, reset notify).
**/
STATIC
VOID
FvbRtCanariesPut (
  IN FVB_DEVICE  *FlashInstance
  )
{
  if (FlashInstance->RuntimeStoreBase == 0) {
    return;
  }

  FvbRtCanaryPut (FlashInstance->RuntimeStoreBase + FVB_RT_CANARY_MID, FVB_RT_CANARY_SIGNATURE);
  FvbRtCanaryPut (FlashInstance->RuntimeStoreBase + FVB_RT_CANARY_TAIL, FVB_RT_CANARY_SIGNATURE);
}

/**
  Record the current in-memory store in the runtime store.

  Called from FvbWrite()/FvbEraseBlocks() after ExitBootServices, so it must
  stay runtime-safe: only converted pointers, no boot services, no DEBUG().
**/
STATIC
VOID
FvbRuntimeStoreUpdate (
  IN FVB_DEVICE  *FlashInstance
  )
{
  FVB_RUNTIME_STORE_HEADER  *Header;
  UINT8                     *Data;
  UINT32                    Updates;

  Header = (FVB_RUNTIME_STORE_HEADER *)FlashInstance->RuntimeStoreBase;
  Data   = (UINT8 *)FlashInstance->RuntimeStoreBase + FVB_RUNTIME_STORE_DATA_OFFSET;

  Updates = (Header->Signature == FVB_RUNTIME_STORE_SIGNATURE) ? Header->Updates + 1 : 1;

  //
  // Invalidate first and validate last, with each step cleaned to DRAM, so
  // that a reset in the middle leaves no valid record rather than a mix.
  //
  Header->Signature = 0;
  WriteBackDataCacheRange (Header, sizeof (*Header));

  CopyMem (Data, (VOID *)FlashInstance->RegionBaseAddress, FlashInstance->FvbSize);

  Header->HeaderSize = sizeof (*Header);
  Header->DataSize   = (UINT32)FlashInstance->FvbSize;
  Header->BaseCrc    = FlashInstance->DiskCrc;
  Header->DataCrc    = CalculateCrc32 (Data, FlashInstance->FvbSize);
  Header->Updates    = Updates;
  Header->BootDev    = (UINT32)mBootDeviceType;
  Header->Reserved   = 0;
  Header->HeaderCrc  = FvbRuntimeStoreHeaderCrc (Header);
  WriteBackDataCacheRange (Data, FlashInstance->FvbSize);
  WriteBackDataCacheRange (Header, sizeof (*Header));

  Header->Signature = FVB_RUNTIME_STORE_SIGNATURE;
  WriteBackDataCacheRange (Header, sizeof (*Header));

  FvbRtDiag (FlashInstance)->RecordUpdates++;
  FvbRtDiag (FlashInstance)->LastDataCrc   = Header->DataCrc;
  FvbRtDiag (FlashInstance)->LastHeaderCrc = Header->HeaderCrc;
  FvbRtDiagEvent (FlashInstance, FVB_RT_EV_RECORD);
}

STATIC
VOID
FvbRuntimeStoreDrop (
  IN FVB_DEVICE  *FlashInstance
  )
{
  FVB_RUNTIME_STORE_HEADER  *Header;

  Header            = (FVB_RUNTIME_STORE_HEADER *)FlashInstance->RuntimeStoreBase;
  Header->Signature = 0;
  WriteBackDataCacheRange (Header, sizeof (*Header));
}

/**
 Writes the specified number of bytes from the input buffer to the block.

 The Write() function writes the specified number of bytes from
 the provided buffer to the specified block and offset. If the
 firmware volume is sticky write, the caller must ensure that
 all the bits of the specified range to write are in the
 EFI_FVB_ERASE_POLARITY state before calling the Write()
 function, or else the result will be unpredictable. This
 unpredictability arises because, for a sticky-write firmware
 volume, a write may negate a bit in the EFI_FVB_ERASE_POLARITY
 state but cannot flip it back again.  Before calling the
 Write() function,  it is recommended for the caller to first call
 the EraseBlocks() function to erase the specified block to
 write. A block erase cycle will transition bits from the
 (NOT)EFI_FVB_ERASE_POLARITY state back to the
 EFI_FVB_ERASE_POLARITY state. Implementations should be
 mindful that the firmware volume might be in the WriteDisabled
 state. If it is in this state, the Write() function must
 return the status code EFI_ACCESS_DENIED without modifying the
 contents of the firmware volume. The Write() function must
 also prevent spanning block boundaries. If a write is
 requested that spans a block boundary, the write must store up
 to the boundary but not beyond. The output parameter NumBytes
 must be set to correctly indicate the number of bytes actually
 written. The caller must be aware that a write may be
 partially completed. All writes, partial or otherwise, must be
 fully flushed to the hardware before the Write() service
 returns.

 @param This                 EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL instance.

 @param Lba                  The starting logical block index to write to.

 @param Offset               Offset into the block at which to begin writing.

 @param NumBytes             The pointer to a UINTN.
                             At entry, *NumBytes contains the total size of the
                             buffer.
                             At exit, *NumBytes contains the total number of
                             bytes actually written.

 @param Buffer               The pointer to a caller-allocated buffer that
                             contains the source for the write.

 @retval EFI_SUCCESS         The firmware volume was written successfully.

 @retval EFI_BAD_BUFFER_SIZE The write was attempted across an LBA boundary.
                             On output, NumBytes contains the total number of
                             bytes actually written.

 @retval EFI_ACCESS_DENIED   The firmware volume is in the WriteDisabled state.

 @retval EFI_DEVICE_ERROR    The block device is malfunctioning and could not be
                             written.


 **/
EFI_STATUS
EFIAPI
FvbWrite (
  IN CONST  EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN        EFI_LBA                              Lba,
  IN        UINTN                                Offset,
  IN OUT    UINTN                                *NumBytes,
  IN        UINT8                                *Buffer
  )
{
  EFI_STATUS  Status;
  FVB_DEVICE  *FlashInstance;
  UINTN       DataOffset;

  FlashInstance = INSTANCE_FROM_FVB_THIS (This);

  DataOffset = GET_DATA_OFFSET (
                 FlashInstance->FvbOffset + Offset,
                 FlashInstance->StartLba + Lba,
                 FlashInstance->Media.BlockSize
                 );

  if (FlashInstance->IsSpiFlashAvailable) {
    Status = FlashInstance->SpiFlashProtocol->Write (
                                                FlashInstance->SpiFlashProtocol,
                                                DataOffset,
                                                Buffer,
                                                *NumBytes
                                                );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "%a: Failed to write to Spi device\n", __FUNCTION__));
      return Status;
    }
  }

  // Update shadow buffer
  DataOffset = GET_DATA_OFFSET (
                 FlashInstance->RegionBaseAddress + Offset,
                 FlashInstance->StartLba + Lba,
                 FlashInstance->Media.BlockSize
                 );

  CopyMem ((UINTN *)DataOffset, Buffer, *NumBytes);

  // Must sync the data if it's on a disk
  FlashInstance->DiskDataInvalidated = TRUE;

  // ...and after ExitBootServices the disk is the OS's: keep it for the next boot.
  if (FlashInstance->RuntimeStoreActive) {
    FvbRtDiagEvent (FlashInstance, FVB_RT_EV_RT_WRITE);
    RkFvbRtMarkDirty ();
    FvbRuntimeStoreUpdate (FlashInstance);
  }

  return EFI_SUCCESS;
}

/**
 Erases and initialises a firmware volume block.

 The EraseBlocks() function erases one or more blocks as denoted
 by the variable argument list. The entire parameter list of
 blocks must be verified before erasing any blocks. If a block is
 requested that does not exist within the associated firmware
 volume (it has a larger index than the last block of the
 firmware volume), the EraseBlocks() function must return the
 status code EFI_INVALID_PARAMETER without modifying the contents
 of the firmware volume. Implementations should be mindful that
 the firmware volume might be in the WriteDisabled state. If it
 is in this state, the EraseBlocks() function must return the
 status code EFI_ACCESS_DENIED without modifying the contents of
 the firmware volume. All calls to EraseBlocks() must be fully
 flushed to the hardware before the EraseBlocks() service
 returns.

 @param This                     EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL
 instance.

 @param ...                      The variable argument list is a list of tuples.
                                 Each tuple describes a range of LBAs to erase
                                 and consists of the following:
                                 - An EFI_LBA that indicates the starting LBA
                                 - A UINTN that indicates the number of blocks
                                   to erase.

                                 The list is terminated with an
                                 EFI_LBA_LIST_TERMINATOR.

 @retval EFI_SUCCESS             The erase request successfully completed.

 @retval EFI_ACCESS_DENIED       The firmware volume is in the WriteDisabled
                                 state.

 @retval EFI_DEVICE_ERROR        The block device is not functioning correctly
                                 and could not be written.
                                 The firmware device may have been partially
                                 erased.

 @retval EFI_INVALID_PARAMETER   One or more of the LBAs listed in the variable
                                 argument list do not exist in the firmware
                                 volume.

 **/
EFI_STATUS
EFIAPI
FvbEraseBlocks (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  ...
  )
{
  EFI_FVB_ATTRIBUTES_2  FlashFvbAttributes;
  FVB_DEVICE            *FlashInstance;
  EFI_STATUS            Status;
  VA_LIST               Args;
  UINTN                 BlockAddress;  // Physical address of Lba to erase
  EFI_LBA               StartingLba;   // Lba from which we start erasing
  UINTN                 NumOfLba;      // Number of Lba blocks to erase

  FlashInstance = INSTANCE_FROM_FVB_THIS (This);

  Status = EFI_SUCCESS;

  if (FlashInstance->IsFvbHeaderValid == TRUE) {
    // Detect WriteDisabled state
    FvbGetAttributes (This, &FlashFvbAttributes);
    if ((FlashFvbAttributes & EFI_FVB2_WRITE_STATUS) == 0) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Device is in WriteDisabled state.\n",
        __FUNCTION__
        ));
      return EFI_ACCESS_DENIED;
    }
  }

  //
  // Before erasing, check the entire list of parameters to ensure
  // all specified blocks are valid.
  //
  VA_START (Args, This);
  do {
    // Get the Lba from which we start erasing
    StartingLba = VA_ARG (Args, EFI_LBA);

    // Have we reached the end of the list?
    if (StartingLba == EFI_LBA_LIST_TERMINATOR) {
      // Exit the while loop
      break;
    }

    // How many Lba blocks are we requested to erase?
    NumOfLba = VA_ARG (Args, UINT32);

    // All blocks must be within range
    if ((NumOfLba == 0) ||
        ((FlashInstance->StartLba + StartingLba + NumOfLba - 1) >
         FlashInstance->Media.LastBlock))
    {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Error: Requested LBA are beyond the last available LBA (%ld).\n",
        __FUNCTION__,
        FlashInstance->Media.LastBlock
        ));

      VA_END (Args);

      return EFI_INVALID_PARAMETER;
    }
  } while (TRUE);

  VA_END (Args);

  //
  // Start erasing
  //
  VA_START (Args, This);
  do {
    // Get the Lba from which we start erasing
    StartingLba = VA_ARG (Args, EFI_LBA);

    // Have we reached the end of the list?
    if (StartingLba == EFI_LBA_LIST_TERMINATOR) {
      // Exit the while loop
      break;
    }

    // How many Lba blocks are we requested to erase?
    NumOfLba = VA_ARG (Args, UINT32);

    // Go through each one and erase it
    while (NumOfLba > 0) {
      // Get the physical address of Lba to erase
      BlockAddress = GET_DATA_OFFSET (
                       FlashInstance->FvbOffset,
                       FlashInstance->StartLba + StartingLba,
                       FlashInstance->Media.BlockSize
                       );
      // Erase single block
      if (FlashInstance->IsSpiFlashAvailable) {
        Status = FlashInstance->SpiFlashProtocol->Erase (
                                                    FlashInstance->SpiFlashProtocol,
                                                    BlockAddress,
                                                    FlashInstance->Media.BlockSize
                                                    );
        if (EFI_ERROR (Status)) {
          VA_END (Args);
          return EFI_DEVICE_ERROR;
        }
      }

      // Update shadow buffer
      BlockAddress = GET_DATA_OFFSET (
                       FlashInstance->RegionBaseAddress,
                       FlashInstance->StartLba + StartingLba,
                       FlashInstance->Media.BlockSize
                       );

      SetMem ((UINTN *)BlockAddress, FlashInstance->Media.BlockSize, 0xFF);

      // Must sync the data if it's on a disk
      FlashInstance->DiskDataInvalidated = TRUE;

      // Move to the next Lba
      StartingLba++;
      NumOfLba--;
    }
  } while (TRUE);

  VA_END (Args);

  if (FlashInstance->RuntimeStoreActive) {
    FvbRtDiagEvent (FlashInstance, FVB_RT_EV_RT_WRITE);
    RkFvbRtMarkDirty ();
    FvbRuntimeStoreUpdate (FlashInstance);
  }

  return EFI_SUCCESS;
}

/**
  Fixup internal data so that EFI can be call in virtual mode.
  Call the passed in Child Notify event and convert any pointers in
  lib to virtual mode.

  @param[in]    Event   The Event that is being processed
  @param[in]    Context Event Context
**/
STATIC
VOID
EFIAPI
FvbVirtualNotifyEvent (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  // Convert SPI memory mapped region
  EfiConvertPointer (0x0, (VOID **)&mFvbDevice->RegionBaseAddress);

  // Convert SPI device description
  // EfiConvertPointer (0x0, (VOID**)&mFvbDevice->SpiDevice.Info);
  // EfiConvertPointer (0x0, (VOID**)&mFvbDevice->SpiDevice.HostRegisterBaseAddress);
  // EfiConvertPointer (0x0, (VOID**)&mFvbDevice->SpiDevice);

  RkFvbRtVirtualAddressChange ();

  if (mFvbDevice->RuntimeStoreBase != 0) {
    // Still physical here: SetVirtualAddressMap() runs in physical mode.
    FvbRtDiagEvent (mFvbDevice, FVB_RT_EV_SVAM);
    EfiConvertPointer (0x0, (VOID **)&mFvbDevice->RuntimeStoreBase);
  }

  //
  // Convert SpiFlashProtocol.  It is NULL when NorFlashDxe is not built,
  // and dereferencing it here would fault inside SetVirtualAddressMap().
  //
  if (mFvbDevice->SpiFlashProtocol != NULL) {
    EfiConvertPointer (0x0, (VOID **)&mFvbDevice->SpiFlashProtocol->Erase);
    EfiConvertPointer (0x0, (VOID **)&mFvbDevice->SpiFlashProtocol->Write);
    EfiConvertPointer (0x0, (VOID **)&mFvbDevice->SpiFlashProtocol->Read);
    EfiConvertPointer (0x0, (VOID **)&mFvbDevice->SpiFlashProtocol->GetSize);
    EfiConvertPointer (0x0, (VOID **)&mFvbDevice->SpiFlashProtocol);
  }

  return;
}

/**
  Look for the one-shot full reset request (Guid/FullResetRequest.h) in the
  store as loaded, without the variable driver, which has not started yet.

  Only a store with a valid header is searched, and only variables in the
  "added" state count, which is how the variable driver itself decides what
  is live.
**/
STATIC
BOOLEAN
FvbFullResetRequested (
  IN FVB_DEVICE  *FlashInstance
  )
{
  STATIC CONST CHAR16         Name[] = FULL_RESET_REQUEST_NAME;
  EFI_FIRMWARE_VOLUME_HEADER  *FwVolHeader;
  VARIABLE_STORE_HEADER       *StoreHeader;
  BOOLEAN                     AuthFormat;
  UINTN                       HeaderSize;
  UINTN                       Ptr;
  UINTN                       End;
  UINT16                      StartId;
  UINT8                       State;
  UINT32                      Attributes;
  UINTN                       NameSize;
  UINTN                       DataSize;
  EFI_GUID                    *VendorGuid;
  UINTN                       NamePtr;
  UINTN                       DataPtr;
  UINT32                      Value;

  if (EFI_ERROR (FvbValidateFvHeader (FlashInstance))) {
    return FALSE;
  }

  FwVolHeader = (EFI_FIRMWARE_VOLUME_HEADER *)FlashInstance->RegionBaseAddress;
  StoreHeader = (VARIABLE_STORE_HEADER *)((UINTN)FwVolHeader + FwVolHeader->HeaderLength);
  AuthFormat  = CompareGuid (&StoreHeader->Signature, &gEfiAuthenticatedVariableGuid);
  HeaderSize  = AuthFormat ? sizeof (AUTHENTICATED_VARIABLE_HEADER) : sizeof (VARIABLE_HEADER);

  Ptr = HEADER_ALIGN ((UINTN)(StoreHeader + 1));
  End = (UINTN)StoreHeader + StoreHeader->Size;

  while (Ptr + HeaderSize <= End) {
    if (AuthFormat) {
      AUTHENTICATED_VARIABLE_HEADER  *Var = (AUTHENTICATED_VARIABLE_HEADER *)Ptr;

      StartId    = Var->StartId;
      State      = Var->State;
      Attributes = Var->Attributes;
      NameSize   = Var->NameSize;
      DataSize   = Var->DataSize;
      VendorGuid = &Var->VendorGuid;
    } else {
      VARIABLE_HEADER  *Var = (VARIABLE_HEADER *)Ptr;

      StartId    = Var->StartId;
      State      = Var->State;
      Attributes = Var->Attributes;
      NameSize   = Var->NameSize;
      DataSize   = Var->DataSize;
      VendorGuid = &Var->VendorGuid;
    }

    if (StartId != VARIABLE_DATA) {
      break;        // the end of the variables: erased space follows
    }

    NamePtr = Ptr + HeaderSize;
    if ((NameSize > End - NamePtr) || (DataSize > End - NamePtr - NameSize - GET_PAD_SIZE (NameSize))) {
      break;        // damaged; the variable driver will deal with it
    }

    DataPtr = NamePtr + NameSize + GET_PAD_SIZE (NameSize);

    if (  ((State == VAR_ADDED) || (State == (VAR_ADDED & VAR_IN_DELETED_TRANSITION)))
       && (Attributes == FULL_RESET_REQUEST_ATTRIBUTES)
       && CompareGuid (VendorGuid, &gRockchipFullResetRequestGuid)
       && (NameSize == sizeof (Name))
       && (CompareMem ((VOID *)NamePtr, Name, NameSize) == 0)
       && (DataSize == sizeof (Value)))
    {
      CopyMem (&Value, (VOID *)DataPtr, sizeof (Value));
      if (Value == FULL_RESET_REQUEST_VALUE) {
        return TRUE;
      }
    }

    Ptr = HEADER_ALIGN (DataPtr + DataSize);
  }

  return FALSE;
}

STATIC
EFI_STATUS
FvbPrepareFvHeader (
  IN FVB_DEVICE  *FlashInstance
  )
{
  EFI_BOOT_MODE  BootMode;
  EFI_STATUS     Status;

  // Check if it is required to use default environment
  BootMode = GetBootModeHob ();
  if (BootMode == BOOT_WITH_DEFAULT_SETTINGS) {
    Status = EFI_INVALID_PARAMETER;
  } else {
    // Validate header at the beginning of FV region
    Status = FvbValidateFvHeader (FlashInstance);
  }

  // Install the default FVB header if required
  if (EFI_ERROR (Status)) {
    // There is no valid header, so time to install one.
    DEBUG ((DEBUG_ERROR, "%a: The FVB Header is not valid.\n", __FUNCTION__));
    DEBUG ((
      DEBUG_ERROR,
      "%a: Installing a correct one for this volume.\n",
      __FUNCTION__
      ));

    FlashInstance->IsFvbHeaderValid = FALSE;

    // Erase entire region that is reserved for variable storage
    Status = FvbEraseBlocks (
               &FlashInstance->FvbProtocol,
               (EFI_LBA)0,
               FlashInstance->FvbSize / FlashInstance->Media.BlockSize,
               EFI_LBA_LIST_TERMINATOR
               );
    if (EFI_ERROR (Status)) {
      return Status;
    }

    // Install all appropriate headers
    Status = FvbInitFvAndVariableStoreHeaders (FlashInstance);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  } else {
    FlashInstance->IsFvbHeaderValid = TRUE;
  }

  return EFI_SUCCESS;
}

/**
  Get the memory map.  The caller frees *Map.
**/
STATIC
EFI_STATUS
FvbRtGetMemoryMap (
  OUT EFI_MEMORY_DESCRIPTOR  **Map,
  OUT UINTN                  *MapSize,
  OUT UINTN                  *DescSize
  )
{
  EFI_STATUS  Status;
  UINTN       MapKey;
  UINT32      DescVersion;

  *Map     = NULL;
  *MapSize = 0;
  Status   = gBS->GetMemoryMap (MapSize, NULL, &MapKey, DescSize, &DescVersion);
  while (Status == EFI_BUFFER_TOO_SMALL) {
    if (*Map != NULL) {
      FreePool (*Map);
    }

    *MapSize += 8 * sizeof (EFI_MEMORY_DESCRIPTOR);
    *Map      = AllocatePool (*MapSize);
    if (*Map == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Status = gBS->GetMemoryMap (MapSize, *Map, &MapKey, DescSize, &DescVersion);
  }

  if (EFI_ERROR (Status) && (*Map != NULL)) {
    FreePool (*Map);
    *Map = NULL;
  }

  return Status;
}

/**
  Put a canary every FVB_RT_GRID_STEP in free DRAM.  Reset notify only: the
  pages are free and the system is about to reset, so nothing reads them.
**/
STATIC
UINT32
FvbRtGridPut (
  VOID
  )
{
  EFI_TPL                OldTpl;
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *Desc;
  UINTN                  MapSize;
  UINTN                  DescSize;
  UINTN                  Offset;
  UINT64                 Address;
  UINT64                 End;
  UINT32                 Count;

  //
  // GetMemoryMap() takes a lock that must not be taken above TPL_NOTIFY.
  //
  OldTpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  gBS->RestoreTPL (OldTpl);
  if (OldTpl > TPL_NOTIFY) {
    return 0;
  }

  if (EFI_ERROR (FvbRtGetMemoryMap (&Map, &MapSize, &DescSize))) {
    return 0;
  }

  Count = 0;
  for (Offset = 0; Offset < MapSize; Offset += DescSize) {
    Desc = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Offset);
    if (Desc->Type != EfiConventionalMemory) {
      continue;
    }

    End = Desc->PhysicalStart + EFI_PAGES_TO_SIZE (Desc->NumberOfPages);
    for (Address = ALIGN_VALUE (Desc->PhysicalStart, FVB_RT_GRID_STEP);
         (Address + sizeof (FVB_RT_CANARY) <= End) && (Address < FVB_RT_GRID_MAX);
         Address += FVB_RT_GRID_STEP)
    {
      if (Address >= FVB_RT_GRID_MIN) {
        FvbRtCanaryPut (Address, FVB_RT_GRID_SIGNATURE);
        Count++;
      }
    }
  }

  FreePool (Map);
  return Count;
}

/**
  Read back the grid the last boot's reset notify put down.  Only memory
  that is free again now is judged: memory this boot already used says
  nothing about the reset.  Prints runs of intact and lost canaries.
**/
STATIC
VOID
FvbRtGridCheck (
  IN UINT32  Boot
  )
{
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *Desc;
  UINTN                  MapSize;
  UINTN                  DescSize;
  UINTN                  Offset;
  UINT64                 Address;
  UINT64                 End;
  UINT32                 Intact;
  UINT32                 Lost;
  UINT32                 Runs;
  INTN                   RunState;    // -1 none, 0 lost, 1 intact
  UINT64                 RunStart;
  UINT64                 RunLast;
  INTN                   State;

  if (EFI_ERROR (FvbRtGetMemoryMap (&Map, &MapSize, &DescSize))) {
    return;
  }

  Intact   = 0;
  Lost     = 0;
  Runs     = 0;
  RunState = -1;
  RunStart = 0;
  RunLast  = 0;

  for (Offset = 0; Offset <= MapSize; Offset += DescSize) {
    Desc = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Offset);
    if ((Offset < MapSize) && (Desc->Type != EfiConventionalMemory)) {
      continue;
    }

    Address = 0;
    End     = 0;
    if (Offset < MapSize) {
      Address = ALIGN_VALUE (Desc->PhysicalStart, FVB_RT_GRID_STEP);
      End     = Desc->PhysicalStart + EFI_PAGES_TO_SIZE (Desc->NumberOfPages);
    }

    for ( ; ; Address += FVB_RT_GRID_STEP) {
      BOOLEAN  Done;

      Done = (Offset >= MapSize) ||
             (Address + sizeof (FVB_RT_CANARY) > End) ||
             (Address >= FVB_RT_GRID_MAX);
      State = -1;
      if (!Done && (Address >= FVB_RT_GRID_MIN)) {
        State = (FvbRtCanaryCheck (Address, FVB_RT_GRID_SIGNATURE, Boot) == NULL) ? 1 : 0;
        if (State == 1) {
          Intact++;
        } else {
          Lost++;
        }
      }

      if ((RunState != -1) &&
          ((State != RunState) || (Address != RunLast + FVB_RT_GRID_STEP)))
      {
        if (Runs < 48) {
          DEBUG ((
            DEBUG_INFO,
            "FvbRtDiag:   grid %a 0x%lx-0x%lx\n",
            (RunState == 1) ? "intact" : "lost  ",
            RunStart,
            RunLast + FVB_RT_GRID_STEP - 1
            ));
        }

        Runs++;
        RunState = -1;
      }

      if (State != -1) {
        if (RunState == -1) {
          RunState = State;
          RunStart = Address;
        }

        RunLast = Address;
      }

      if (Done) {
        break;
      }
    }
  }

  DEBUG ((
    DEBUG_INFO,
    "FvbRtDiag: grid in now-free DRAM: %u intact, %u lost (%u runs%a)\n",
    Intact,
    Lost,
    Runs,
    (Runs > 48) ? ", first 48 shown" : ""
    ));

  FreePool (Map);
}

/**
  Say what is in the runtime store range as this boot finds it, valid or
  not, then start this boot's diagnostic block.
**/
STATIC
VOID
FvbRtReport (
  IN FVB_DEVICE  *FlashInstance
  )
{
  UINT64       *Raw;
  FVB_RT_DIAG  *Diag;
  FVB_RT_DIAG  Copy;
  BOOLEAN      DiagValid;
  CONST CHAR8  *Mid;
  CONST CHAR8  *Tail;

  Raw = (UINT64 *)FlashInstance->RuntimeStoreBase;
  DEBUG ((
    DEBUG_INFO,
    "FvbRtDiag: header @0x%lx: %016lx %016lx %016lx %016lx %016lx\n",
    (UINT64)FlashInstance->RuntimeStoreBase,
    Raw[0],
    Raw[1],
    Raw[2],
    Raw[3],
    Raw[4]
    ));

  Diag = FvbRtDiag (FlashInstance);
  CopyMem (&Copy, Diag, sizeof (Copy));
  Copy.Crc  = 0;
  DiagValid = (Diag->Signature == FVB_RT_DIAG_SIGNATURE) &&
              (Diag->Crc == CalculateCrc32 (&Copy, sizeof (Copy)));

  if (DiagValid) {
    DEBUG ((
      DEBUG_INFO,
      "FvbRtDiag: last boot #%u: events 0x%x (EBS %u, RT write %u, record %u, SVAM %u, boot-time reset %u, grid %u)"
      " rt-writes %u records %u last-data-crc 0x%08x last-header-crc 0x%08x grid-written %u\n",
      Diag->Boot,
      Diag->Events,
      (Diag->Events & FVB_RT_EV_EBS) != 0,
      (Diag->Events & FVB_RT_EV_RT_WRITE) != 0,
      (Diag->Events & FVB_RT_EV_RECORD) != 0,
      (Diag->Events & FVB_RT_EV_SVAM) != 0,
      (Diag->Events & FVB_RT_EV_BOOT_RESET) != 0,
      (Diag->Events & FVB_RT_EV_GRID) != 0,
      Diag->RtWrites,
      Diag->RecordUpdates,
      Diag->LastDataCrc,
      Diag->LastHeaderCrc,
      Diag->GridWritten
      ));
  } else {
    Raw = (UINT64 *)Diag;
    DEBUG ((
      DEBUG_INFO,
      "FvbRtDiag: no valid diagnostic block from the last boot (signature %a, raw %016lx %016lx %016lx)\n",
      (Diag->Signature == FVB_RT_DIAG_SIGNATURE) ? "ok, CRC bad" : "absent",
      Raw[0],
      Raw[1],
      Raw[2]
      ));
  }

  Mid  = FvbRtCanaryCheck (FlashInstance->RuntimeStoreBase + FVB_RT_CANARY_MID, FVB_RT_CANARY_SIGNATURE, DiagValid ? Diag->Boot : 0);
  Tail = FvbRtCanaryCheck (FlashInstance->RuntimeStoreBase + FVB_RT_CANARY_TAIL, FVB_RT_CANARY_SIGNATURE, DiagValid ? Diag->Boot : 0);
  DEBUG ((
    DEBUG_INFO,
    "FvbRtDiag: canaries +0x%x %a, +0x%x %a\n",
    FVB_RT_CANARY_MID,
    (Mid == NULL) ? "intact" : Mid,
    FVB_RT_CANARY_TAIL,
    (Tail == NULL) ? "intact" : Tail
    ));

  FvbRtGridCheck (DiagValid ? Diag->Boot : 0);

  mRtDiagBoot = DiagValid ? Diag->Boot + 1 : 1;

  ZeroMem (Diag, sizeof (*Diag));
  Diag->Signature = FVB_RT_DIAG_SIGNATURE;
  Diag->Boot      = mRtDiagBoot;
  FvbRtDiagSeal (Diag);
  DEBUG ((DEBUG_INFO, "FvbRtDiag: this is boot #%u\n", mRtDiagBoot));
}

/**
  Take the variable writes the last boot could not commit, if there are any
  and they apply to the store the SPL just loaded.  Runs before the variable
  driver, on SD/eMMC only.
**/
STATIC
VOID
FvbRuntimeStoreRecover (
  IN FVB_DEVICE  *FlashInstance
  )
{
  FVB_RUNTIME_STORE_HEADER  *Header;
  UINT8                     *Data;
  CONST CHAR8               *Reason;

  Header = (FVB_RUNTIME_STORE_HEADER *)FlashInstance->RuntimeStoreBase;
  Data   = (UINT8 *)FlashInstance->RuntimeStoreBase + FVB_RUNTIME_STORE_DATA_OFFSET;

  if (Header->Signature != FVB_RUNTIME_STORE_SIGNATURE) {
    //
    // The usual case: the last boot made no NV writes after
    // ExitBootServices, or this is a cold boot and DRAM holds noise.
    //
    DEBUG ((DEBUG_INFO, "%a: no variable writes left over from the last boot\n", __func__));
    return;
  }

  if (  (Header->HeaderSize != sizeof (*Header))
     || (Header->HeaderCrc != FvbRuntimeStoreHeaderCrc (Header)))
  {
    Reason = "its header is damaged";
  } else if (Header->BootDev != (UINT32)mBootDeviceType) {
    //
    // Two media can hold byte-identical stores, most often two freshly
    // flashed ones, so the BaseCrc check alone cannot tell an SD card from
    // the eMMC.
    //
    Reason = "it was made while booted from a different medium";
  } else if (Header->DataSize != FlashInstance->FvbSize) {
    Reason = "it is for a store of a different size";
  } else if (Header->DataCrc != CalculateCrc32 (Data, Header->DataSize)) {
    Reason = "its data does not match its CRC (DRAM did not hold it across the reset?)";
  } else if (Header->BaseCrc != FlashInstance->DiskCrc) {
    Reason = "the store on the boot medium is not the one those writes were made to";
  } else if (EFI_ERROR (FvbValidateFvHeaderAt (FlashInstance, (UINTN)Data))) {
    Reason = "it does not hold a valid variable store";
  } else {
    Reason = NULL;
  }

  if (Reason != NULL) {
    DEBUG ((
      DEBUG_WARN,
      "%a: dropping variable writes from the last boot: %a\n",
      __func__,
      Reason
      ));
    FvbRuntimeStoreDrop (FlashInstance);
    return;
  }

  CopyMem ((VOID *)FlashInstance->RegionBaseAddress, Data, FlashInstance->FvbSize);
  FlashInstance->DiskDataInvalidated = TRUE;

  //
  // The record stays until a dump to the medium succeeds (see
  // FvbRuntimeStoreCommitted), so a failed dump this boot gets another try
  // on the next one.
  //
  DEBUG ((
    DEBUG_INFO,
    "%a: recovered %u variable write(s) made after ExitBootServices last boot; they go to the boot medium with the next NV dump\n",
    __func__,
    Header->Updates
    ));
}

/**
  The in-memory store has just been written to the medium in full.
**/
STATIC
VOID
FvbRuntimeStoreCommitted (
  IN FVB_DEVICE  *FlashInstance
  )
{
  FVB_RUNTIME_STORE_HEADER  *Header;

  FlashInstance->DiskCrc = CalculateCrc32 ((VOID *)FlashInstance->RegionBaseAddress, FlashInstance->FvbSize);
  RkFvbRtMediumUpdated ();

  if (FlashInstance->RuntimeStoreBase == 0) {
    return;
  }

  Header = (FVB_RUNTIME_STORE_HEADER *)FlashInstance->RuntimeStoreBase;
  if (Header->Signature == FVB_RUNTIME_STORE_SIGNATURE) {
    FvbRuntimeStoreDrop (FlashInstance);
    DEBUG ((DEBUG_INFO, "%a: variable writes from the last boot are on the boot medium now\n", __func__));
  }
}

/**
  From here on the boot medium belongs to the OS.  Anything the firmware has
  not dumped yet (variables an OS loader set at boot time, after the last
  image load) goes to the runtime store now, and every later write follows.
**/
STATIC
VOID
EFIAPI
FvbRuntimeStoreExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  FvbRtCanariesPut (mFvbDevice);
  FvbRtDiagEvent (mFvbDevice, FVB_RT_EV_EBS);

  if (mFvbDevice->DiskDataInvalidated) {
    FvbRuntimeStoreUpdate (mFvbDevice);
    RkFvbRtMarkDirty ();    // not on the medium yet either
  }

  RkFvbRtExitBootServices ();
  mFvbDevice->RuntimeStoreActive = TRUE;
}

STATIC
VOID
FvbRuntimeStoreInit (
  IN FVB_DEVICE  *FlashInstance
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;
  UINTN       Base;
  UINTN       Size;

  Base = (UINTN)FixedPcdGet64 (PcdRkFvbRuntimeStoreBase);
  Size = FixedPcdGet32 (PcdRkFvbRuntimeStoreSize);

  if (  (Base == 0)
     || (Size < FVB_RUNTIME_STORE_DATA_OFFSET + FlashInstance->FvbSize)
     || (FlashInstance->RegionBaseAddress != (UINTN)FixedPcdGet64 (PcdFlashNvStorageVariableBase64)))
  {
    //
    // No reserved DRAM, or the store is not the one the SPL loads (the
    // AllocatePool fallback above), so there is nothing a record could be
    // checked against.  Runtime writes stay in memory only, as before.
    //
    DEBUG ((DEBUG_WARN, "%a: runtime variable store not available; variables set by an OS will not persist\n", __func__));
    return;
  }

  FlashInstance->RuntimeStoreBase = Base;

  FvbRtReport (FlashInstance);
  FvbRuntimeStoreRecover (FlashInstance);

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  FvbRuntimeStoreExitBootServices,
                  NULL,
                  &gEfiEventExitBootServicesGuid,
                  &Event
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot hook ExitBootServices (%r); variables set by an OS will not persist\n", __func__, Status));
    FlashInstance->RuntimeStoreBase = 0;
  }
}

STATIC
EFI_STATUS
FvbConfigureFlashInstance (
  IN OUT FVB_DEVICE  *FlashInstance
  )
{
  EFI_STATUS  Status;
  UINTN       VariableSize, FtwWorkingSize, FtwSpareSize;

  // Locate SPI protocols
  Status = gBS->LocateProtocol (
                  &gUniNorFlashProtocolGuid,
                  NULL,
                  (VOID **)&FlashInstance->SpiFlashProtocol
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: Cannot locate SpiFlash protocol\n", __FUNCTION__));
  } else {
    // Probe the SPI flash
    if (FlashInstance->SpiFlashProtocol->GetSize (FlashInstance->SpiFlashProtocol)) {
      FlashInstance->IsSpiFlashAvailable = TRUE;
    } else {
      DEBUG ((DEBUG_WARN, "%a: SPI flash not present.\n", __FUNCTION__));
    }
  }

  // Fill remaining flash description
  VariableSize   = PcdGet32 (PcdFlashNvStorageVariableSize);
  FtwWorkingSize = PcdGet32 (PcdFlashNvStorageFtwWorkingSize);
  FtwSpareSize   = PcdGet32 (PcdFlashNvStorageFtwSpareSize);

  FlashInstance->FvbSize   = VariableSize + FtwWorkingSize + FtwSpareSize;
  //
  // PcdFlashNvStorageVariableBase64 is computed by the FDF tool as:
  //   FdBaseAddress + NvsRegionOffset
  // PcdRkFvbNvStorageSpiOffset: when non-zero, use it directly as the SPI
  // NOR byte offset for the NV variable store.  This is needed on platforms
  // where FdBase is a DRAM address (e.g. RK3576 FdBase = 0x40600000), so
  // the legacy formula PcdFlashNvStorageVariableBase64 - PcdFdBaseAddress
  // gives the wrong offset (0x1C0000 instead of 0x7C0000 on RK3576).
  // On legacy platforms (RK3588, FdBase = 0) the PCD defaults to 0 and the
  // original formula is used unchanged.
  //
  if (FixedPcdGet64 (PcdRkFvbNvStorageSpiOffset) != 0) {
    FlashInstance->FvbOffset = FixedPcdGet64 (PcdRkFvbNvStorageSpiOffset);
  } else {
    FlashInstance->FvbOffset = PcdGet64 (PcdFlashNvStorageVariableBase64)
                               - FixedPcdGet64 (PcdFdBaseAddress);
  }

  FlashInstance->Media.MediaId   = 0;
  FlashInstance->Media.BlockSize = SIZE_4KB;// FlashInstance->SpiDevice.Info->SectorSize;
  FlashInstance->Media.LastBlock = FlashInstance->Size /
                                   FlashInstance->Media.BlockSize - 1;

  //
  // Allocate the NVS shadow buffer at PcdFlashNvStorageVariableBase64 so
  // VariableRuntimeDxe can find us via GetPhysicalAddress().
  //
  // Background: VariableRuntimeDxe iterates all FVB2 protocols, calls
  // GetPhysicalAddress() on each, and locates the one whose address matches
  // PcdFlashNvStorageVariableBase64. With FdBase = 0x40600000 on RK3576,
  // PcdFlashNvStorageVariableBase64 = 0x40600000 + NV_FD_offset (e.g. 0x415C0000).
  //
  // The previous approach used AllocatePool() which returns an arbitrary heap
  // address that never matches the PCD, causing "Firmware Volume for Variable
  // Store is corrupted" from VariableRuntimeDxe.
  //
  // The original Rockchip design (FdBase = 0) relied on the proprietary SPL
  // pre-copying NVS to DRAM at address == SPI NOR offset. That assumption
  // doesn't hold on mainline (RK3576), so we must explicitly allocate at the
  // PCD address and read SPI NOR content there.
  //
  {
    EFI_PHYSICAL_ADDRESS  NvBase;

    NvBase = FixedPcdGet64 (PcdFlashNvStorageVariableBase64);
    Status = gBS->AllocatePages (
                    AllocateAddress,
                    EfiRuntimeServicesData,
                    EFI_SIZE_TO_PAGES (FlashInstance->FvbSize),
                    &NvBase
                    );
    if (EFI_ERROR (Status)) {
      //
      // AllocateAddress failed (address already reserved / not in free DRAM).
      // Fall back to AllocatePool. VariableRuntimeDxe won't find the FVB by
      // address, so variables will not persist, but the system won't crash.
      //
      DEBUG ((
        DEBUG_WARN,
        "%a: AllocatePages(AllocateAddress, %lx, %x) failed (%r),"
        " falling back to pool; runtime variables will NOT persist\n",
        __FUNCTION__,
        NvBase,
        FlashInstance->FvbSize,
        Status
        ));
      FlashInstance->RegionBaseAddress = (UINTN)AllocatePool (FlashInstance->FvbSize);
    } else {
      FlashInstance->RegionBaseAddress = (UINTN)NvBase;
    }
  }

  if ((VOID *)FlashInstance->RegionBaseAddress == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  //
  // What the SPL loaded is what is on the boot medium.  Take its CRC before
  // anything below changes the buffer: a runtime record from the last boot
  // is applied only on top of exactly this.
  //
  FlashInstance->DiskCrc = CalculateCrc32 ((VOID *)FlashInstance->RegionBaseAddress, FlashInstance->FvbSize);

  //
  // Do not wipe a store that is already there.
  //
  // When the firmware boots from SD or eMMC, the SPL loads the FIT image
  // "nvdata" to PcdFlashNvStorageVariableBase64 before EDK2 runs (see
  // scripts/package.sh), so this buffer already holds what the last boot
  // saved.  This used to be an unconditional ZeroMem, followed further down by
  // a dump of the now-empty buffer to the boot disk as soon as the disk was
  // found.  Nothing ever read the disk copy back, so every boot started from
  // an empty store and then overwrote the saved one with it: variables could
  // not survive a reset on any board that boots from SD or eMMC.
  //
  // The SPI NOR path below reads the flash into the buffer and is unaffected.
  //
  if (  (FlashInstance->RegionBaseAddress == (UINTN)FixedPcdGet64 (PcdFlashNvStorageVariableBase64))
     && !EFI_ERROR (FvbValidateFvHeader (FlashInstance)))
  {
    DEBUG ((
      DEBUG_INFO,
      "%a: variable store preloaded at 0x%lx is valid, keeping it\n",
      __FUNCTION__,
      (UINT64)FlashInstance->RegionBaseAddress
      ));
  } else {
    ZeroMem ((VOID *)FlashInstance->RegionBaseAddress, FlashInstance->FvbSize);
  }

  if (FlashInstance->IsSpiFlashAvailable) {
    if (  (mBootDeviceType != RkAtagBootDevTypeSpiNor)
       && (mBootDeviceType != RkAtagBootDevTypeMtdBlkSpiNor)
       && !FixedPcdGetBool (PcdNvStoragePreferSpiFlash))
    {
      //
      // Not booted from SPI NOR and user prefers boot device for NVS.
      // Disable SPI flash path; rely on boot device disk dump.
      //
      FlashInstance->IsSpiFlashAvailable = FALSE;
    } else {
      //
      // Read current NVS content from SPI NOR into the shadow buffer.
      // Covers both direct-SPI-boot and prefer-SPI-flash cases uniformly.
      //
      Status = FlashInstance->SpiFlashProtocol->Read (
                                                  FlashInstance->SpiFlashProtocol,
                                                  FlashInstance->FvbOffset,
                                                  (VOID *)FlashInstance->RegionBaseAddress,
                                                  FlashInstance->FvbSize
                                                  );
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_WARN,
                "%a: Failed to pre-load NVS from SPI flash (%r), starting fresh\n",
                __FUNCTION__, Status));
        ZeroMem ((VOID *)FlashInstance->RegionBaseAddress, FlashInstance->FvbSize);
      }
    }
  }

  //
  // SPI NOR is written directly at runtime.  SD and eMMC are not, so their
  // runtime writes go through the runtime store; pick up the last boot's.
  //
  if (!FlashInstance->IsSpiFlashAvailable) {
    RkFvbRtInit (FlashInstance);
    FvbRuntimeStoreInit (FlashInstance);
  }

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &FlashInstance->Handle,
                  &gEfiDevicePathProtocolGuid,
                  &FlashInstance->DevicePath,
                  &gEfiFirmwareVolumeBlockProtocolGuid,
                  &FlashInstance->FvbProtocol,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // Reset All Settings asked for an empty store.  Erasing the buffer makes
  // its header invalid, so FvbPrepareFvHeader() below erases the store
  // region (on SPI NOR, the flash too) and formats it, exactly as on the
  // first boot of a freshly flashed board.  On SD/eMMC the empty store is
  // written back to the medium at EndOfDxe, over the "nvdata" image and
  // nothing else.  The request is erased with the rest, so it fires once;
  // should that write fail, the medium still carries the request and the
  // next boot tries again.
  //
  if (FvbFullResetRequested (FlashInstance)) {
    DEBUG ((DEBUG_WARN, "%a: full reset requested: erasing the UEFI variable store\n", __func__));
    SetMem ((VOID *)FlashInstance->RegionBaseAddress, FlashInstance->FvbSize, 0xFF);
  }

  Status = FvbPrepareFvHeader (FlashInstance);
  if (EFI_ERROR (Status)) {
    gBS->UninstallMultipleProtocolInterfaces (
           &FlashInstance->Handle,
           &gEfiDevicePathProtocolGuid,
           &gEfiFirmwareVolumeBlockProtocolGuid,
           NULL
           );
  }

  return Status;
}

STATIC
EFI_STATUS
FvbDiskDumpNvData (
  IN EFI_DEVICE_PATH_PROTOCOL  *Device,
  IN UINT32                    MediaId
  )
{
  EFI_STATUS            Status;
  EFI_DISK_IO_PROTOCOL  *DiskIo = NULL;
  EFI_HANDLE            Handle;
  UINTN                 DataOffset;

  Status = gBS->LocateDevicePath (&gEfiDiskIoProtocolGuid, &Device, &Handle);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->HandleProtocol (Handle, &gEfiDiskIoProtocolGuid, (VOID **)&DiskIo);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  DataOffset = GET_DATA_OFFSET (
                 mFvbDevice->FvbOffset,
                 mFvbDevice->StartLba,
                 mFvbDevice->Media.BlockSize
                 );

  //
  // Source is the in-memory NV shadow buffer, not FvbOffset, which is a byte
  // offset on the medium (see the DataOffset computation just above), so passing
  // it as a pointer wrote from whatever happens to live at address 0x1600000.
  // This path had never executed before: the boot disk was never adopted
  // because PcdFitImageFlashAddress defaulted to 0, so the bug was latent.
  //
  Status = DiskIo->WriteDisk (
                     DiskIo,
                     MediaId,
                     DataOffset,
                     mFvbDevice->FvbSize,
                     (VOID *)mFvbDevice->RegionBaseAddress
                     );

  return Status;
}

STATIC
VOID
FvbDiskNvDumpHandler (
  VOID
  )
{
  EFI_STATUS  Status;

  if (mFvbDevice->DiskDevice == NULL) {
    //
    // Disk fallback path is only used when SPI flash is unavailable (eg.
    // booted from eMMC/SD with no SPI nor preference).  When SPI flash is
    // active, every WriteBlocks/EraseBlocks already commits to SPI in-line,
    // so the absence of a disk device here is normal and expected. Do not
    // spam the log with a misleading warning that NV is "not found".
    //
    if (!mFvbDevice->IsSpiFlashAvailable) {
      DEBUG ((DEBUG_WARN, "%a: NV disk device not found (yet?)\n", __FUNCTION__));
    }
    return;
  }

  if (!mFvbDevice->DiskDataInvalidated) {
    return;
  }

  if (mFvbDevice->DiskHandedOver) {
    DEBUG ((DEBUG_INFO, "%a: a PC owns the disk, variables of this boot are not saved\n", __FUNCTION__));
    return;
  }

  Status = FvbDiskDumpNvData (mFvbDevice->DiskDevice, mFvbDevice->DiskMediaId);
  if (EFI_ERROR (Status)) {
    CHAR16  *DevicePathText = ConvertDevicePathToText (mFvbDevice->DiskDevice, FALSE, FALSE);
    DEBUG ((
      DEBUG_ERROR,
      "%a: Couldn't dump NV data to disk [%s]: %r. Variables changed this boot "
      "will not persist; continuing.\n",
      __FUNCTION__,
      DevicePathText,
      Status
      ));
    if (DevicePathText != NULL) {
      gBS->FreePool (DevicePathText);
    }

    //
    // Deliberately no ASSERT_EFI_ERROR here.
    //
    // This is a device condition, not a broken invariant: the eMMC on RK3576
    // does not answer reliably on the first boot after a flash
    // (project_rk3576_rkfvb_intermittent_cmd25), and with
    // PcdDebugPropertyMask 0x2F an assert is a deadloop.  So a failed NV dump
    // used to leave the board hung with a blank screen, needing a power cycle,
    // every time, while the code right here has always treated the failure
    // as recoverable and simply returned.  The assert was the only thing
    // stopping the boot.
    //
    // Losing this boot's variable writes is worth strictly less than booting.
    //
    return;
  }

  DEBUG ((DEBUG_INFO, "NV data dumped!\n"));

  mFvbDevice->DiskDataInvalidated = FALSE;
  FvbRuntimeStoreCommitted (mFvbDevice);
}

STATIC
VOID
EFIAPI
FvbDiskNvDumpEventHandler (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  FvbDiskNvDumpHandler ();
}

STATIC
VOID
EFIAPI
FvbDiskNvDumpResetHandler (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  FvbDiskNvDumpHandler ();

  //
  // A reset before ExitBootServices whose dump did not reach the medium
  // (no boot disk found yet, or the write failed) would lose this boot's
  // variable writes, including a Reset All Settings request.  Keep them in
  // the runtime store, exactly as for a reset an OS makes: the next boot
  // applies them on top of the same store, or drops them by the same rules.
  //
  // Not after a PC owned the disk: what it wrote there wins.
  //
  if (  mFvbDevice->DiskDataInvalidated && (mFvbDevice->RuntimeStoreBase != 0)
     && !mFvbDevice->DiskHandedOver)
  {
    FvbRuntimeStoreUpdate (mFvbDevice);
  }

  if (mFvbDevice->RuntimeStoreBase != 0) {
    FvbRtCanariesPut (mFvbDevice);
    FvbRtDiag (mFvbDevice)->GridWritten = FvbRtGridPut ();
    FvbRtDiagEvent (mFvbDevice, FVB_RT_EV_BOOT_RESET | FVB_RT_EV_GRID);
  }
}

STATIC
VOID
FvbReadyToBootEventHandler (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   ImageInstallEvent;
  VOID        *ImageRegistration;

  Status = gBS->CreateEvent (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  FvbDiskNvDumpEventHandler,
                  NULL,
                  &ImageInstallEvent
                  );
  ASSERT_EFI_ERROR (Status);

  Status = gBS->RegisterProtocolNotify (
                  &gEfiLoadedImageProtocolGuid,
                  ImageInstallEvent,
                  &ImageRegistration
                  );
  ASSERT_EFI_ERROR (Status);

  FvbDiskNvDumpEventHandler (NULL, NULL);

  Status = gBS->CloseEvent (Event);
  ASSERT_EFI_ERROR (Status);
}

STATIC
BOOLEAN
FvbCheckRkBootDeviceSupported (
  IN EFI_HANDLE          Handle,
  IN FVB_RK_BOOT_DEVICE  *BootDevice
  )
{
  EFI_STATUS                         Status;
  EFI_DEVICE_PATH_PROTOCOL           *DevicePath;
  EFI_HANDLE                         DeviceHandle;
  NON_DISCOVERABLE_DEVICE            *Device;
  EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR  *Descriptor;

  DevicePath = DevicePathFromHandle (Handle);

  if (  (DevicePath == NULL)
     || (DevicePath->Type != HARDWARE_DEVICE_PATH)
     || (DevicePath->SubType != HW_VENDOR_DP))
  {
    return FALSE;
  }

  Status = gBS->LocateDevicePath (
                  &gEdkiiNonDiscoverableDeviceProtocolGuid,
                  &DevicePath,
                  &DeviceHandle
                  );
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Status = gBS->HandleProtocol (
                  DeviceHandle,
                  &gEdkiiNonDiscoverableDeviceProtocolGuid,
                  (VOID **)&Device
                  );
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Descriptor = &Device->Resources[0];

  if ((Descriptor->Desc != ACPI_ADDRESS_SPACE_DESCRIPTOR) ||
      (Descriptor->ResType != ACPI_ADDRESS_SPACE_TYPE_MEM))
  {
    return FALSE;
  }

  return Descriptor->AddrRangeMin == BootDevice->ControllerBaseAddress;
}

STATIC
BOOLEAN
FvbCheckBootDiskDeviceHasFirmware (
  IN  EFI_HANDLE  Handle,
  IN  UINT32      MediaId,
  IN  CHAR16      *DevicePathText,
  OUT UINT64      *NvDataOffset
  )
{
  EFI_STATUS            Status;
  EFI_DISK_IO_PROTOCOL  *DiskIo;
  UINT64                Offset;
  UINTN                 Size;
  FDT_HEADER            FdtHeader;
  VOID                  *Fdt = NULL;
  INT32                 Ret;
  INT32                 Node;
  INT32                 Len;
  CONST UINT32          *Prop;
  UINT64                NvPosition;
  BOOLEAN               Found = FALSE;

  *NvDataOffset = 0;

  Status = gBS->HandleProtocol (Handle, &gEfiDiskIoProtocolGuid, (VOID **)&DiskIo);
  ASSERT_EFI_ERROR (Status);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  Offset = FixedPcdGet64 (PcdFitImageFlashAddress);

  Size   = sizeof (FdtHeader);
  Status = DiskIo->ReadDisk (DiskIo, MediaId, Offset, Size, &FdtHeader);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: [%s] Failed to read %u bytes at 0x%lx. Status=%r\n",
      __FUNCTION__,
      DevicePathText,
      Size,
      Offset,
      Status
      ));
    goto Exit;
  }

  Ret = FdtCheckHeader (&FdtHeader);
  if (Ret) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: [%s] FIT has an invalid header! Ret=%a\n",
      __FUNCTION__,
      DevicePathText,
      FdtStrerror (Ret)
      ));
    goto Exit;
  }

  Size = FdtTotalSize (&FdtHeader);
  Fdt  = AllocatePool (Size);

  Status = DiskIo->ReadDisk (DiskIo, MediaId, Offset, Size, Fdt);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: [%s] Failed to read %u bytes at 0x%lx. Status=%r\n",
      __FUNCTION__,
      DevicePathText,
      Size,
      Offset,
      Status
      ));
    goto Exit;
  }

  Node = FdtPathOffset (Fdt, "/images/edk2");
  if (Node < 0) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: [%s] FIT: Couldn't locate '/images/edk2' node! Ret=%a\n",
      __FUNCTION__,
      DevicePathText,
      FdtStrerror (Node)
      ));
    goto Exit;
  }

  Found = TRUE;

  //
  // Where the SPL reads "nvdata" from is where the store has to be written
  // back to.  mkimage -E records it either as an absolute data-position or as
  // a data-offset from the end of the (4-byte aligned) FIT header.
  //
  Node = FdtPathOffset (Fdt, "/images/nvdata");
  if (Node >= 0) {
    NvPosition = 0;
    Prop       = FdtGetProp (Fdt, Node, "data-position", &Len);
    if ((Prop != NULL) && (Len == sizeof (UINT32))) {
      NvPosition = Fdt32ToCpu (*Prop);
    } else {
      Prop = FdtGetProp (Fdt, Node, "data-offset", &Len);
      if ((Prop != NULL) && (Len == sizeof (UINT32))) {
        NvPosition = ALIGN_VALUE ((UINT64)FdtTotalSize (&FdtHeader), 4) + Fdt32ToCpu (*Prop);
      }
    }

    Prop = FdtGetProp (Fdt, Node, "data-size", &Len);
    if (  (NvPosition != 0)
       && (Prop != NULL) && (Len == sizeof (UINT32))
       && (Fdt32ToCpu (*Prop) == mFvbDevice->FvbSize))
    {
      *NvDataOffset = Offset + NvPosition;
    } else {
      DEBUG ((
        DEBUG_WARN,
        "%a: [%s] FIT: '/images/nvdata' is unusable (position 0x%lx, size %a)\n",
        __FUNCTION__,
        DevicePathText,
        NvPosition,
        (Prop != NULL) ? "mismatch" : "missing"
        ));
    }
  }

Exit:
  if (Fdt != NULL) {
    FreePool (Fdt);
  }

  return Found;
}

STATIC
VOID
FvbProcessBootDiskDeviceHandle (
  IN EFI_HANDLE          Handle,
  IN FVB_RK_BOOT_DEVICE  *BootDevice
  )
{
  EFI_STATUS                Status;
  EFI_BLOCK_IO_PROTOCOL     *BlkIo;
  EFI_DEVICE_PATH_PROTOCOL  *Device         = NULL;
  CHAR16                    *DevicePathText = NULL;
  UINT64                    NvDataOffset;

  if (!FvbCheckRkBootDeviceSupported (Handle, BootDevice)) {
    return;
  }

  Status = gBS->HandleProtocol (Handle, &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo);
  ASSERT_EFI_ERROR (Status);
  if (EFI_ERROR (Status)) {
    return;
  }

  Device = DuplicateDevicePath (DevicePathFromHandle (Handle));
  if (Device == NULL) {
    ASSERT (FALSE);
    return;
  }

  DevicePathText = ConvertDevicePathToText (Device, FALSE, FALSE);

  if (!BlkIo->Media->MediaPresent) {
    DEBUG ((DEBUG_ERROR, "%a: [%s] Media not present!\n", __FUNCTION__, DevicePathText));
    goto Exit;
  }

  if (BlkIo->Media->ReadOnly) {
    DEBUG ((DEBUG_ERROR, "%a: [%s] Media is read-only!\n", __FUNCTION__, DevicePathText));
    goto Exit;
  }

  Status = gBS->ConnectController (Handle, NULL, NULL, FALSE);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: [%s] ConnectController failed. Status=%r\n", __FUNCTION__, DevicePathText, Status));
    goto Exit;
  }

  if (!FvbCheckBootDiskDeviceHasFirmware (Handle, BlkIo->Media->MediaId, DevicePathText, &NvDataOffset)) {
    DEBUG ((DEBUG_INFO, "%a: [%s] No compatible firmware found. Skipping.\n", __FUNCTION__, DevicePathText));
    goto Exit;
  }

  if (NvDataOffset != 0) {
    mFvbDevice->FvbOffset = NvDataOffset;
    mFvbNvFromFit         = TRUE;
    DEBUG ((
      DEBUG_INFO,
      "%a: [%s] NV store is the FIT's nvdata image at 0x%lx\n",
      __FUNCTION__,
      DevicePathText,
      NvDataOffset
      ));
  } else {
    DEBUG ((
      DEBUG_WARN,
      "%a: [%s] FIT has no nvdata image: the SPL will not load the store"
      " back, so variables will not survive a reset\n",
      __FUNCTION__,
      DevicePathText
      ));
  }

  Status = FvbDiskDumpNvData (Device, BlkIo->Media->MediaId);
  if (EFI_ERROR (Status)) {
    //
    // Not fatal.  Failing to seed the NV store on the boot medium costs
    // variable persistence, which docs/FLASHING.md documented as this
    // board's behaviour when this was written ("EFI variables are volatile
    // on SD card boot"); the store has been saved on SD and eMMC since.
    // Asserting here instead loses the entire boot, which is a much worse
    // outcome than a variable that does not survive a power cycle.
    //
    // It fires on CM5-IO's eMMC every time, and the cause is not the amount
    // of data: writing the store one 4 KB block at a time fails identically,
    // with the SD/MMC pass-thru packet reporting TransactionStatus Success
    // while DiskIo->WriteDisk returns Device Error.  So the fault is in the
    // block-I/O layer for this medium, not here.  Reads of the same eMMC are
    // fine (the firmware boots from it) and the identical path on SD
    // works.  That board caps eMMC at 26 MHz legacy SDR deliberately
    // (PcdDwcSdhciForceDefaultSpeed) and everything ever verified about this
    // eMMC has been a read.
    //
    DEBUG ((
      DEBUG_WARN,
      "%a: [%s] Couldn't update NV data (%r); variables will not persist\n",
      __FUNCTION__, DevicePathText, Status
      ));
    goto Exit;
  }

  DEBUG ((DEBUG_INFO, "%a: [%s] Found boot disk for NV storage!\n", __FUNCTION__, DevicePathText));

  FvbRuntimeStoreCommitted (mFvbDevice);

  mFvbDevice->DiskDevice  = Device;
  mFvbDevice->DiskMediaId = BlkIo->Media->MediaId;

Exit:
  if ((Device != NULL) && (mFvbDevice->DiskDevice != Device)) {
    FreePool (Device);
  }

  if (DevicePathText != NULL) {
    FreePool (DevicePathText);
  }
}

STATIC
VOID
FvbFindBootDiskDevice (
  VOID
  )
{
  EFI_STATUS          Status;
  EFI_HANDLE          *Handles = NULL;
  UINTN               NoHandles;
  UINTN               DevIndex;
  UINTN               HandleIndex;
  EFI_HANDLE          Handle;
  FVB_RK_BOOT_DEVICE  *RkBootDevice;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiBlockIoProtocolGuid,
                  NULL,
                  &NoHandles,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Failed to locate block devices. Status=%r\n", __FUNCTION__, Status));
    goto Fail;
  }

  ASSERT (NoHandles > 0);

  for (DevIndex = 0; DevIndex < ARRAY_SIZE (mFvbSecondaryRkBootDevices); DevIndex++) {
    RkBootDevice = &mFvbSecondaryRkBootDevices[DevIndex];

    for (HandleIndex = 0; HandleIndex < NoHandles; HandleIndex++) {
      Handle = Handles[HandleIndex];

      FvbProcessBootDiskDeviceHandle (Handle, RkBootDevice);

      if (mFvbDevice->DiskDevice != NULL) {
        if ((mBootDeviceType != RkAtagBootDevTypeUnknown) &&
            (mBootDeviceType != RkBootDevice->AtagBootDevType))
        {
          DEBUG ((
            DEBUG_WARN,
            "%a: WARNING: Found boot device type (0x%x) does not match SPL (0x%x)!\n",
            __FUNCTION__,
            RkBootDevice->AtagBootDevType,
            mBootDeviceType
            ));
          DEBUG ((DEBUG_WARN, "%a: WARNING: Variable store might be using the wrong device!\n", __FUNCTION__));
          DEBUG ((
            DEBUG_WARN,
            "%a: WARNING: Consider erasing any firmware present on other devices (SPI/EMMC/SD)!\n",
            __FUNCTION__
            ));
        }

        //
        // On the eMMC the store can also be written from the ResetSystem()
        // an OS makes (RkFvbRt.c), if the setup option is on.
        //
        if (  mFvbNvFromFit
           && (RkBootDevice->ControllerBaseAddress == FixedPcdGet32 (PcdDwcSdhciBaseAddress))
           && ((mFvbDevice->FvbOffset % 512) == 0))
        {
          RkFvbRtSetEmmcTarget (mFvbDevice->FvbOffset / 512);
        }

        Status = gBS->InstallMultipleProtocolInterfaces (
                        &Handle,
                        &gRockchipFirmwareBootDeviceProtocolGuid,
                        NULL,
                        NULL
                        );
        ASSERT_EFI_ERROR (Status);

        goto Done;
      }
    }
  }

Fail:
  //
  // The "boot disk" lookup is a SECONDARY fallback used when SPI flash is
  // either absent or the user opted to persist NV on the boot device (eMMC
  // / SD).  When IsSpiFlashAvailable=TRUE we already write/erase NV in-line
  // through SpiFlashProtocol, so a missing disk device is harmless and the
  // "will NOT persist" warning was misleading users into thinking variables
  // are lost when they are in fact stored on SPI NOR.
  //
  if (mFvbDevice->IsSpiFlashAvailable) {
    DEBUG ((
      DEBUG_INFO,
      "%a: No secondary boot disk located; SPI NOR will be used as the\n"
      "    primary persistent store (this is normal for SPI-NOR boot).\n",
      __FUNCTION__
      ));
  } else {
    DEBUG ((DEBUG_WARN, "%a: WARNING: Boot disk device not found!\n", __FUNCTION__));
    DEBUG ((DEBUG_WARN, "%a: WARNING: Variable store changes will NOT persist!\n", __FUNCTION__));
  }

Done:
  if (Handles != NULL) {
    gBS->FreePool (Handles);
  }
}

STATIC
VOID
EFIAPI
NotifyEndOfDxeEvent (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  FvbFindBootDiskDevice ();
}

//
// ExtrasPkg Protocol/DiskHandover.h: USB disk mode asks what is on a disk,
// and has the writes to it stop.
//

/**
  Whether Disk is the one the variables are dumped to, which is the one the
  firmware was loaded from.
**/
STATIC
BOOLEAN
FvbIsBootDisk (
  IN EFI_HANDLE  Disk
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Path;
  UINTN                     Size;

  Path = DevicePathFromHandle (Disk);
  if ((Path == NULL) || (mFvbDevice->DiskDevice == NULL)) {
    return FALSE;
  }

  Size = GetDevicePathSize (Path);
  return (BOOLEAN)(  (Size == GetDevicePathSize (mFvbDevice->DiskDevice))
                  && (CompareMem (Path, mFvbDevice->DiskDevice, Size) == 0));
}

STATIC
EFI_STATUS
EFIAPI
FvbHandoverQuery (
  IN  EXTRAS_DISK_HANDOVER_PROTOCOL  *This,
  IN  EFI_HANDLE                     Disk,
  OUT UINT32                         *Flags
  )
{
  EFI_STATUS             Status;
  EFI_BLOCK_IO_PROTOCOL  *BlkIo;
  UINT8                  *Buffer;

  *Flags = 0;
  if (FvbIsBootDisk (Disk)) {
    *Flags |= EXTRAS_DISK_RUNNING_FIRMWARE | EXTRAS_DISK_SETTINGS;
  }

  Status = gBS->HandleProtocol (Disk, &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // What the BootROM looks for: an ID block at 32 KiB, "RKNS".
  //
  Buffer = AllocatePages (1);
  if (Buffer == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = BlkIo->ReadBlocks (
                    BlkIo,
                    BlkIo->Media->MediaId,
                    SIZE_32KB / BlkIo->Media->BlockSize,
                    SIZE_4KB,
                    Buffer
                    );
  if (!EFI_ERROR (Status) && (CompareMem (Buffer, "RKNS", 4) == 0)) {
    *Flags |= EXTRAS_DISK_BOOT_LOADER;
  }

  FreePages (Buffer, 1);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FvbHandoverRelease (
  IN EXTRAS_DISK_HANDOVER_PROTOCOL  *This,
  IN EFI_HANDLE                     Disk
  )
{
  if (!FvbIsBootDisk (Disk)) {
    return EFI_SUCCESS;                  // the store is elsewhere and stays in use
  }

  FvbDiskNvDumpHandler ();
  if (mFvbDevice->DiskDataInvalidated) {
    return EFI_DEVICE_ERROR;             // the dump failed; the log says why
  }

  mFvbDevice->DiskHandedOver = TRUE;
  DEBUG ((DEBUG_INFO, "%a: variables saved, no more writes to the boot disk until the reset\n", __FUNCTION__));
  return EFI_SUCCESS;
}

STATIC EXTRAS_DISK_HANDOVER_PROTOCOL  mFvbHandover = {
  EXTRAS_DISK_HANDOVER_REVISION,
  FvbHandoverQuery,
  FvbHandoverRelease
};

STATIC
VOID
FvbInstallDiskNvDumpEventHandlers (
  VOID
  )
{
  EFI_STATUS                       Status;
  EFI_RESET_NOTIFICATION_PROTOCOL  *ResetNotify;
  EFI_EVENT                        ReadyToBootEvent;

  Status = gBS->LocateProtocol (
                  &gEfiResetNotificationProtocolGuid,
                  NULL,
                  (VOID **)&ResetNotify
                  );
  ASSERT_EFI_ERROR (Status);
  if (!EFI_ERROR (Status)) {
    Status = ResetNotify->RegisterResetNotify (
                            ResetNotify,
                            FvbDiskNvDumpResetHandler
                            );
    ASSERT_EFI_ERROR (Status);
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  FvbReadyToBootEventHandler,
                  NULL,
                  &gEfiEventReadyToBootGuid,
                  &ReadyToBootEvent
                  );
  ASSERT_EFI_ERROR (Status);
}

STATIC
VOID
FvbInstallDiskNotifyHandler (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,                  // Type
                  TPL_CALLBACK,                       // NotifyTpl
                  NotifyEndOfDxeEvent,                // NotifyFunction
                  NULL,                               // NotifyContext
                  &gEfiEndOfDxeEventGroupGuid,        // EventGroup
                  &Event                              // Event
                  );
  ASSERT_EFI_ERROR (Status);
}

EFI_STATUS
EFIAPI
RkFvbEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS      Status = 0;
  RKATAG_BOOTDEV  *BootDevice;

  BootDevice = RkAtagsGetBootDev ();
  if (BootDevice != NULL) {
    mBootDeviceType = BootDevice->DevType;
    DEBUG ((DEBUG_INFO, "%a: BootDevice->DevType = 0x%x\n", __FUNCTION__, mBootDeviceType));
  } else {
    DEBUG ((DEBUG_ERROR, "%a: Couldn't identify boot device.\n", __FUNCTION__));
    mBootDeviceType = RkAtagBootDevTypeUnknown;
  }

  //
  // Create FVB flash device
  //
  mFvbDevice = AllocateRuntimeCopyPool (
                 sizeof (mRkFvbFlashInstanceTemplate),
                 &mRkFvbFlashInstanceTemplate
                 );
  if (mFvbDevice == NULL) {
    DEBUG ((DEBUG_ERROR, "%a: Cannot allocate memory\n", __FUNCTION__));
    return EFI_OUT_OF_RESOURCES;
  }

  //
  // Detect and configure flash device
  //
  Status = FvbConfigureFlashInstance (mFvbDevice);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Fail to configure Fvb device\n", __FUNCTION__));
    goto ErrorConfigureFlash;
  }

  //
  // The driver implementing the variable read service can now be dispatched;
  // the varstore headers are in place.
  //
  Status = gBS->InstallProtocolInterface (
                  &gImageHandle,
                  &gEdkiiNvVarStoreFormattedGuid,
                  EFI_NATIVE_INTERFACE,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Failed to install gEdkiiNvVarStoreFormattedGuid\n",
      __FUNCTION__
      ));
    goto ErrorInstallNvVarStoreFormatted;
  }

  //
  // Register for the virtual address change event
  //

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  FvbVirtualNotifyEvent,
                  NULL,
                  &gEfiEventVirtualAddressChangeGuid,
                  &mFvbVirtualAddrChangeEvent
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Failed to register VA change event\n", __FUNCTION__));
    goto ErrorSetMemAttr;
  }

  //
  // If SPI flash isn't available (or preferred), attempt to identify
  // and set up persistent NV storage on the boot device.
  //
  if (!mFvbDevice->IsSpiFlashAvailable) {
    FvbInstallDiskNotifyHandler ();
    FvbInstallDiskNvDumpEventHandlers ();
  }

  //
  // On SPI NOR too, where it says that no disk has the variables.
  //
  gBS->InstallProtocolInterface (
         &mFvbDevice->Handle,
         &gExtrasDiskHandoverProtocolGuid,
         EFI_NATIVE_INTERFACE,
         &mFvbHandover
         );

  return Status;
ErrorSetMemAttr:
  gBS->UninstallProtocolInterface (
         gImageHandle,
         &gEdkiiNvVarStoreFormattedGuid,
         NULL
         );

ErrorInstallNvVarStoreFormatted:
  gBS->UninstallMultipleProtocolInterfaces (
         &mFvbDevice->Handle,
         &gEfiDevicePathProtocolGuid,
         &gEfiFirmwareVolumeBlockProtocolGuid,
         NULL
         );

ErrorConfigureFlash:
  FreePool (mFvbDevice);

  return Status;
}
