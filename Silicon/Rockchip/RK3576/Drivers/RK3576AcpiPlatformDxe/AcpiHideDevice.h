/** @file
 *
 *  Hide a device of the DSDT from the OS: make its _STA say 0.
 *
 *  Works on the table in place, on the bytes iasl makes of a plain
 *  "Name (_STA, 0xF)" or "Method (_STA) { Return (0xF) }", so the source
 *  needs nothing prepared and the table is unchanged until this runs.
 *  Allocates nothing; usable at ExitBootServices.  The caller updates the
 *  table's checksum.
 *
 *  The same file is in edk2-rk3576 and quartz64_uefi.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef ACPI_HIDE_DEVICE_H_
#define ACPI_HIDE_DEVICE_H_

/**
  @param[in,out]  Table   The table, header included.
  @param[in]      Length  Its length in bytes.
  @param[in]      Name    The device's own name, 4 characters ("GPU0").  Its
                          _STA has to come before any _STA of a device in it.

  @retval TRUE   The device's _STA now gives 0.
  @retval FALSE  No such device, or a _STA of another form: nothing changed.
**/
STATIC
BOOLEAN
AcpiHideDevice (
  IN OUT UINT8        *Table,
  IN     UINT32       Length,
  IN     CONST CHAR8  *Name
  )
{
  UINT32  At;
  UINT32  Follow;
  UINT32  Size;
  UINT32  End;
  UINT32  Body;
  UINT32  Index;

  for (At = 0; (Length >= 10) && (At <= Length - 10); At++) {
    //
    // DefDevice: 5B 82 PkgLength NameSeg ...
    //
    if ((Table[At] != 0x5B) || (Table[At + 1] != 0x82)) {
      continue;
    }

    Follow = Table[At + 2] >> 6;                  // bytes of PkgLength after the first
    Size   = Table[At + 2] & ((Follow == 0) ? 0x3F : 0x0F);
    for (Index = 0; Index < Follow; Index++) {
      Size |= (UINT32)Table[At + 3 + Index] << (4 + 8 * Index);
    }

    Body = At + 3 + Follow;
    if (  (Size > Length - (At + 2)) || (Body + 4 > Length)
       || (Table[Body] != (UINT8)Name[0]) || (Table[Body + 1] != (UINT8)Name[1])
       || (Table[Body + 2] != (UINT8)Name[2]) || (Table[Body + 3] != (UINT8)Name[3]))
    {
      continue;
    }

    End = At + 2 + Size;
    for (Index = Body + 4; Index + 4 < End; Index++) {
      if (  (Table[Index] != '_') || (Table[Index + 1] != 'S')
         || (Table[Index + 2] != 'T') || (Table[Index + 3] != 'A'))
      {
        continue;
      }

      //
      // Name (_STA, 0xF): 08 _STA 0A 0F
      //
      if ((Table[Index - 1] == 0x08) && (Index + 5 < End) && (Table[Index + 4] == 0x0A)) {
        Table[Index + 5] = 0;
        return TRUE;
      }

      //
      // Method (_STA) { Return (0xF) }: 14 09 _STA flags A4 0A 0F
      //
      if (  (Table[Index - 2] == 0x14) && (Table[Index - 1] == 0x09) && (Index + 7 < End)
         && (Table[Index + 5] == 0xA4) && (Table[Index + 6] == 0x0A))
      {
        Table[Index + 7] = 0;
        return TRUE;
      }

      return FALSE;
    }

    return FALSE;
  }

  return FALSE;
}

#endif // ACPI_HIDE_DEVICE_H_
