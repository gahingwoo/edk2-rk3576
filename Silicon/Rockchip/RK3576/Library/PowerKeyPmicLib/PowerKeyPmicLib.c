/** @file
 *
 *  edk2-extras' PowerKeyDxe reaches the RK806 on I2C here.
 *
 *  I2cDxe does a whole request at the highest TPL.  Rk806I2cPowerOffDxe and
 *  the NPU's power code drive the same controller themselves; while one of
 *  them is in the middle of a transfer the controller is enabled, and then
 *  nothing is done.  They also take the bus timing from I2C_CON, which I2cDxe
 *  leaves at zero, so it is put back.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PowerKeyPmicLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/I2cMaster.h>
#include <Protocol/RockchipI2cMasterProtocol.h>

#define I2C_CON     0x000
#define I2C_CON_EN  BIT0

typedef struct {
  UINTN                OperationCount;
  EFI_I2C_OPERATION    Operation[2];
} RK806_I2C_REQUEST;

STATIC EFI_I2C_MASTER_PROTOCOL  *mI2c;

EFI_STATUS
EFIAPI
PowerKeyPmicInit (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_HANDLE                    *Handles;
  UINTN                         Count;
  UINTN                         Index;
  ROCKCHIP_I2C_MASTER_PROTOCOL  *Bus;

  if (mI2c != NULL) {
    return EFI_SUCCESS;
  }

  if (FixedPcdGet32 (PcdRk806I2cBase) == 0) {
    return EFI_UNSUPPORTED;
  }

  Status = gBS->LocateHandleBuffer (ByProtocol, &gRockchipI2cMasterProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return EFI_NOT_READY;
  }

  for (Index = 0; (Index < Count) && (mI2c == NULL); Index++) {
    if (!EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gRockchipI2cMasterProtocolGuid, (VOID **)&Bus)) &&
        (Bus->Bus == FixedPcdGet8 (PcdRk806I2cBus)) &&
        EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiI2cMasterProtocolGuid, (VOID **)&mI2c)))
    {
      mI2c = NULL;
    }
  }

  FreePool (Handles);
  return (mI2c != NULL) ? EFI_SUCCESS : EFI_NOT_READY;
}

EFI_STATUS
EFIAPI
PowerKeyPmicRead (
  IN  UINT8  Register,
  OUT UINT8  *Value
  )
{
  RK806_I2C_REQUEST  Request;
  EFI_STATUS         Status;
  EFI_STATUS         I2cStatus;
  EFI_TPL            Tpl;
  UINT32             Con;

  if (mI2c == NULL) {
    return EFI_NOT_READY;
  }

  Tpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  Con = MmioRead32 (FixedPcdGet32 (PcdRk806I2cBase) + I2C_CON);
  if ((Con & I2C_CON_EN) != 0) {
    gBS->RestoreTPL (Tpl);
    return EFI_NOT_READY;
  }

  //
  // The first operation sends the register number, the second reads it.
  //
  Request.OperationCount             = 2;
  Request.Operation[0].Flags         = 0;
  Request.Operation[0].LengthInBytes = 1;
  Request.Operation[0].Buffer        = &Register;
  Request.Operation[1].Flags         = I2C_FLAG_READ;
  Request.Operation[1].LengthInBytes = 1;
  Request.Operation[1].Buffer        = Value;

  I2cStatus = EFI_SUCCESS;
  Status    = mI2c->StartRequest (
                      mI2c,
                      FixedPcdGet8 (PcdRk806I2cAddress),
                      (EFI_I2C_REQUEST_PACKET *)&Request,
                      NULL,
                      &I2cStatus
                      );
  MmioWrite32 (FixedPcdGet32 (PcdRk806I2cBase) + I2C_CON, Con);
  gBS->RestoreTPL (Tpl);
  return EFI_ERROR (Status) ? Status : I2cStatus;
}
