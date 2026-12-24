/** @file
 *
 *  The boot logo and the BGRT for an OS loader on a screen the firmware
 *  draws rotated (BgrtNative.h).  The same file is in edk2-rk3576 and
 *  edk2-rk3588.
 *
 *  The logo stands the way the OS loader draws, in the panel's own scan.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <IndustryStandard/Acpi.h>
#include <IndustryStandard/Bmp.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>

#include "BgrtNative.h"

VOID
BgrtDrawNative (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop
  )
{
  EFI_ACPI_5_0_BOOT_GRAPHICS_RESOURCE_TABLE  *Bgrt;
  BMP_IMAGE_HEADER                           *Bmp;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL              *Line;
  UINT8                                      *Source;
  UINTN                                      Pitch;
  UINT32                                     X;
  UINT32                                     Y;
  UINT32                                     Left;
  UINT32                                     Top;

  Bgrt = (VOID *)EfiLocateFirstAcpiTable (EFI_ACPI_5_0_BOOT_GRAPHICS_RESOURCE_TABLE_SIGNATURE);
  if ((Bgrt == NULL) ||
      (Bgrt->Status != EFI_ACPI_5_0_BGRT_STATUS_VALID) ||
      (Bgrt->ImageType != EFI_ACPI_5_0_BGRT_IMAGE_TYPE_BMP) ||
      (Bgrt->ImageAddress == 0))
  {
    return;
  }

  //
  // BootGraphicsResourceTableDxe makes 24 bit bitmaps, last line first.
  //
  Bmp  = (BMP_IMAGE_HEADER *)(UINTN)Bgrt->ImageAddress;
  Line = NULL;
  if ((Bmp->CharB == 'B') && (Bmp->CharM == 'M') && (Bmp->BitPerPixel == 24) && (Bmp->CompressionType == 0) &&
      (Bmp->PixelWidth != 0) && (Bmp->PixelWidth <= Gop->Mode->Info->HorizontalResolution) &&
      (Bmp->PixelHeight != 0) && (Bmp->PixelHeight <= Gop->Mode->Info->VerticalResolution))
  {
    Line = AllocateZeroPool ((UINTN)Bmp->PixelWidth * sizeof (*Line));
  }

  if (Line == NULL) {
    Bgrt->Status = EFI_ACPI_5_0_BGRT_STATUS_INVALID;
  } else {
    Left  = (Gop->Mode->Info->HorizontalResolution - Bmp->PixelWidth) / 2;
    Top   = (Gop->Mode->Info->VerticalResolution - Bmp->PixelHeight) / 2;
    Pitch = ALIGN_VALUE ((UINTN)Bmp->PixelWidth * 3, 4);
    for (Y = 0; Y < Bmp->PixelHeight; Y++) {
      Source = (UINT8 *)Bmp + Bmp->ImageOffset + (Bmp->PixelHeight - 1 - Y) * Pitch;
      for (X = 0; X < Bmp->PixelWidth; X++) {
        Line[X].Blue  = Source[X * 3];
        Line[X].Green = Source[X * 3 + 1];
        Line[X].Red   = Source[X * 3 + 2];
      }

      Gop->Blt (Gop, Line, EfiBltBufferToVideo, 0, 0, Left, Top + Y, Bmp->PixelWidth, 1, (UINTN)Bmp->PixelWidth * sizeof (*Line));
    }

    FreePool (Line);
    Bgrt->ImageOffsetX = Left;
    Bgrt->ImageOffsetY = Top;
  }

  Bgrt->Header.Checksum = 0;
  Bgrt->Header.Checksum = CalculateCheckSum8 ((UINT8 *)Bgrt, Bgrt->Header.Length);
  DEBUG ((
    DEBUG_INFO,
    "%a: BGRT status %u, logo at %u,%u\n",
    __func__,
    Bgrt->Status,
    Bgrt->ImageOffsetX,
    Bgrt->ImageOffsetY
    ));
}
