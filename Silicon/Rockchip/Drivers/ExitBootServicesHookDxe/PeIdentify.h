/** @file
 *
 *  Which OS loader a PE image in memory is, with every read kept inside a
 *  range the caller knows is mapped.  No UEFI service, so it also builds on
 *  the host: scripts/tests/osid-host.
 *
 *  Before this, ExitBootServices found the caller's image by walking down
 *  from the return address, one page at a time, until it met "MZ", with no
 *  lower bound.  Under stubble (Ubuntu 25.10+) the kernel is copied section
 *  by section and has no header in memory, so the walk went on below it:
 *  the OS came out Unknown, or the walk reached the unmapped TF-A region at
 *  0x40000000 and faulted.
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef PE_IDENTIFY_H_
#define PE_IDENTIFY_H_

#define PE_ID_PAGE_SIZE  0x1000

//
// How far below the return address the image base may be.  An arm64 distro
// kernel is about 60 MB with its EFI stub in .init.text, past .text and
// .rodata; winload is a few MB.
//
#define PE_ID_MAX_SCAN  (128ULL * 1024 * 1024)

#define PE_ID_LINUX_ARM64_MAGIC  0x644d5241     // "ARM\x64" at 0x38
#define PE_ID_LINUX_PE_MAGIC     0x818223cd     // LINUX_PE_MAGIC at 0x38

#define PE_ID_MAX_SECTIONS  96
#define PE_ID_MAX_LFANEW    0x100000
#define PE_ID_PDB_SCAN      256

typedef enum {
  PeIdUnknown = 0,
  PeIdWindows,
  PeIdLinux,
} PE_ID_TYPE;

/**
  Little-endian reads that never leave [Base, Limit).  Byte by byte: the
  offsets come from the image and need not be aligned.
**/
STATIC
BOOLEAN
PeIdRead (
  IN  UINT64  Base,
  IN  UINT64  Limit,
  IN  UINT64  Offset,
  IN  UINTN   Size,
  OUT UINT32  *Value
  )
{
  CONST volatile UINT8  *Bytes;
  UINTN                 Index;

  *Value = 0;
  if ((Base >= Limit) || (Offset > Limit - Base) || (Size > Limit - Base - Offset) || (Size > 4)) {
    return FALSE;
  }

  Bytes = (CONST volatile UINT8 *)(UINTN)(Base + Offset);
  for (Index = 0; Index < Size; Index++) {
    *Value |= (UINT32)Bytes[Index] << (8 * Index);
  }

  return TRUE;
}

typedef struct {
  UINT64    Base;
  UINT64    Limit;          // end of what may be read: min(region, Base + SizeOfImage)
  UINT32    NtOffset;       // e_lfanew
  UINT32    OptOffset;      // optional header
  BOOLEAN   Pe32Plus;
  UINT32    SizeOfImage;
  UINT32    NumberOfSections;
  UINT32    SectionOffset;  // section table
} PE_ID_IMAGE;

/**
  A PE image header at Base, read inside [Base, Limit).  FALSE for anything
  that is not one, including a stray "MZ".
**/
STATIC
BOOLEAN
PeIdParse (
  IN  UINT64       Base,
  IN  UINT64       Limit,
  OUT PE_ID_IMAGE  *Image
  )
{
  UINT32  Value;
  UINT32  OptSize;

  if (!PeIdRead (Base, Limit, 0, 2, &Value) || (Value != 0x5a4d)) {
    return FALSE;
  }

  if (!PeIdRead (Base, Limit, 0x3c, 4, &Image->NtOffset) ||
      (Image->NtOffset < 0x40) || (Image->NtOffset >= PE_ID_MAX_LFANEW))
  {
    return FALSE;
  }

  if (!PeIdRead (Base, Limit, Image->NtOffset, 4, &Value) || (Value != 0x00004550)) {
    return FALSE;
  }

  if (!PeIdRead (Base, Limit, Image->NtOffset + 6, 2, &Image->NumberOfSections) ||
      !PeIdRead (Base, Limit, Image->NtOffset + 20, 2, &OptSize))
  {
    return FALSE;
  }

  Image->OptOffset = Image->NtOffset + 24;
  if (!PeIdRead (Base, Limit, Image->OptOffset, 2, &Value)) {
    return FALSE;
  }

  if (Value == 0x20b) {
    Image->Pe32Plus = TRUE;
  } else if (Value == 0x10b) {
    Image->Pe32Plus = FALSE;
  } else {
    return FALSE;
  }

  if (!PeIdRead (Base, Limit, Image->OptOffset + 56, 4, &Image->SizeOfImage) ||
      (Image->SizeOfImage < Image->OptOffset + OptSize))
  {
    return FALSE;
  }

  if (Image->NumberOfSections > PE_ID_MAX_SECTIONS) {
    return FALSE;
  }

  Image->Base          = Base;
  Image->Limit         = (Image->SizeOfImage < Limit - Base) ? Base + Image->SizeOfImage : Limit;
  Image->SectionOffset = Image->OptOffset + OptSize;
  return TRUE;
}

/**
  A Linux kernel image (vmlinuz, Image): its magic at 0x38.
**/
STATIC
BOOLEAN
PeIdIsVmlinuz (
  IN CONST PE_ID_IMAGE  *Image
  )
{
  UINT32  Magic;

  if (!PeIdRead (Image->Base, Image->Limit, 0x38, 4, &Magic)) {
    return FALSE;
  }

  return (Magic == PE_ID_LINUX_ARM64_MAGIC) || (Magic == PE_ID_LINUX_PE_MAGIC);
}

/**
  A section called Name (at most 8 characters; the field is zero-padded).
**/
STATIC
BOOLEAN
PeIdHasSection (
  IN CONST PE_ID_IMAGE  *Image,
  IN CONST CHAR8        *Name
  )
{
  UINT32   Section;
  UINT32   Index;
  UINT32   Value;
  BOOLEAN  Ended;
  BOOLEAN  Same;

  for (Section = 0; Section < Image->NumberOfSections; Section++) {
    Ended = FALSE;
    Same  = TRUE;
    for (Index = 0; Index < 8; Index++) {
      if (!PeIdRead (Image->Base, Image->Limit, (UINT64)Image->SectionOffset + 40 * Section + Index, 1, &Value)) {
        return FALSE;
      }

      if (Ended) {
        Same = Same && (Value == 0);
      } else {
        Same  = Same && ((CHAR8)Value == Name[Index]);
        Ended = (Name[Index] == '\0');
      }
    }

    if (Same && (Ended || (Name[8 - 1] != '\0'))) {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  A unified kernel image or stubble: a PE that carries the kernel in a
  .linux section and starts it without LoadImage.
**/
STATIC
BOOLEAN
PeIdIsUki (
  IN CONST PE_ID_IMAGE  *Image
  )
{
  return PeIdHasSection (Image, ".linux");
}

/**
  "winload" in the CodeView PDB path of the debug directory.
**/
STATIC
BOOLEAN
PeIdIsWinLoader (
  IN CONST PE_ID_IMAGE  *Image
  )
{
  STATIC CONST CHAR8  WinLoad[] = "winload";
  UINT32              DirOffset;
  UINT32              Count;
  UINT32              DebugRva;
  UINT32              DebugSize;
  UINT32              Entry;
  UINT32              Type;
  UINT32              DataSize;
  UINT32              DataRva;
  UINT32              Signature;
  UINT32              PdbOffset;
  UINT32              Index;
  UINT32              Match;
  UINT32              Value;

  //
  // NumberOfRvaAndSizes and DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_DEBUG].
  //
  DirOffset = Image->OptOffset + (Image->Pe32Plus ? 108 : 92);
  if (!PeIdRead (Image->Base, Image->Limit, DirOffset, 4, &Count) || (Count <= 6)) {
    return FALSE;
  }

  if (!PeIdRead (Image->Base, Image->Limit, DirOffset + 4 + 6 * 8, 4, &DebugRva) ||
      !PeIdRead (Image->Base, Image->Limit, DirOffset + 4 + 6 * 8 + 4, 4, &DebugSize) ||
      (DebugRva == 0))
  {
    return FALSE;
  }

  for (Entry = 0; Entry + 28 <= DebugSize && Entry < 28 * 16; Entry += 28) {
    if (!PeIdRead (Image->Base, Image->Limit, (UINT64)DebugRva + Entry + 12, 4, &Type) ||
        !PeIdRead (Image->Base, Image->Limit, (UINT64)DebugRva + Entry + 16, 4, &DataSize) ||
        !PeIdRead (Image->Base, Image->Limit, (UINT64)DebugRva + Entry + 20, 4, &DataRva))
    {
      return FALSE;
    }

    if ((Type != 2) || (DataRva == 0)) {
      // Not EFI_IMAGE_DEBUG_TYPE_CODEVIEW.
      continue;
    }

    if (!PeIdRead (Image->Base, Image->Limit, DataRva, 4, &Signature)) {
      return FALSE;
    }

    if (Signature == 0x53445352) {
      PdbOffset = 24;   // "RSDS", GUID, age
    } else if (Signature == 0x3031424e) {
      PdbOffset = 16;   // "NB10"
    } else {
      continue;
    }

    Match = 0;
    for (Index = PdbOffset; Index < PdbOffset + PE_ID_PDB_SCAN && Index < DataSize; Index++) {
      if (!PeIdRead (Image->Base, Image->Limit, (UINT64)DataRva + Index, 1, &Value) || (Value == 0)) {
        break;
      }

      // Case-sensitive, as PeCoffLoaderGetPdbPointer's caller compared.
      Match = ((CHAR8)Value == WinLoad[Match]) ? Match + 1 : (((CHAR8)Value == WinLoad[0]) ? 1 : 0);
      if (Match == sizeof (WinLoad) - 1) {
        return TRUE;
      }
    }
  }

  return FALSE;
}

STATIC
PE_ID_TYPE
PeIdIdentify (
  IN UINT64  Base,
  IN UINT64  Limit
  )
{
  PE_ID_IMAGE  Image;

  if ((Base == 0) || !PeIdParse (Base, Limit, &Image)) {
    return PeIdUnknown;
  }

  if (PeIdIsVmlinuz (&Image) || PeIdIsUki (&Image)) {
    return PeIdLinux;
  }

  if (PeIdIsWinLoader (&Image)) {
    return PeIdWindows;
  }

  return PeIdUnknown;
}

/**
  The base of the PE image around Address: the nearest page at or below it
  that holds a valid PE header, never below Lower nor reading at or above
  Upper.  [Lower, Upper) must be mapped.  0 if there is none.
**/
STATIC
UINT64
PeIdFindImageBase (
  IN UINT64  Address,
  IN UINT64  Lower,
  IN UINT64  Upper
  )
{
  UINT64       Base;
  PE_ID_IMAGE  Image;

  if ((Address < Lower) || (Address >= Upper)) {
    return 0;
  }

  if (Address - Lower > PE_ID_MAX_SCAN) {
    Lower = Address - PE_ID_MAX_SCAN;
  }

  Lower = (Lower + PE_ID_PAGE_SIZE - 1) & ~(UINT64)(PE_ID_PAGE_SIZE - 1);
  Base  = Address & ~(UINT64)(PE_ID_PAGE_SIZE - 1);

  while (Base >= Lower) {
    if (PeIdParse (Base, Upper, &Image)) {
      return Base;
    }

    if (Base < Lower + PE_ID_PAGE_SIZE) {
      break;
    }

    Base -= PE_ID_PAGE_SIZE;
  }

  return 0;
}

#endif
