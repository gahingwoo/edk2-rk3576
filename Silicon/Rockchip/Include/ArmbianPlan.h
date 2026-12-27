/** @file
 *
 *  The decisions about the drives with an Armbian (or another Linux) that
 *  U-Boot starts: which of them the list of systems shows, which one is the
 *  default, and what U-Boot is told so that it starts that one and no other.
 *
 *  Plain C with no EDK2 header, so that the armbian-plan-host test checks it
 *  on a PC.  The device tree comes from a card or a disk and is bounds-checked.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef ARMBIAN_PLAN_H_
#define ARMBIAN_PLAN_H_

typedef unsigned char       ap_u8;
typedef unsigned int        ap_u32;
typedef unsigned long long  ap_u64;

/*
 * The kinds of drive: BOOT_ENTRY_DRIVE of BootEntryLib.h, stored in the boot
 * option and in the variable DefaultArmbianDrive.
 */
#define AP_DRIVE_ANY   0u    /* whichever U-Boot finds first; as a system: not known */
#define AP_DRIVE_SD    1u
#define AP_DRIVE_EMMC  2u
#define AP_DRIVE_NVME  3u
#define AP_DRIVE_SATA  4u
#define AP_DRIVE_USB   5u
#define AP_DRIVE_MAX   6u

/*
 * What U-Boot calls a drive: "mmc0", "mmc1".  Which of the two is the SD card
 * is up to the /aliases of that U-Boot's device tree, and differs between
 * boards and between builds for one board.
 */
#define AP_MMC_COUNT    4u
#define AP_MMC_UNKNOWN  0xFFu

typedef struct {
  ap_u8  Sd;
  ap_u8  Emmc;
} AP_MMC;

static inline ap_u32
ApBe32 (const ap_u8 *Data)
{
  return ((ap_u32)Data[0] << 24) | ((ap_u32)Data[1] << 16) | ((ap_u32)Data[2] << 8) | Data[3];
}

/*
 * The address in a path like "/soc/mmc@2a310000" (Size bytes with its NUL),
 * or 0.
 */
static inline ap_u64
ApUnitAddress (const ap_u8 *Path, ap_u32 Size)
{
  ap_u64  Address;
  ap_u32  Index;
  ap_u32  Digits;
  ap_u8   Char;

  if ((Size == 0) || (Path[Size - 1] != 0)) {
    return 0;
  }

  Address = 0;
  Digits  = 0;
  for (Index = Size - 1; (Index > 0) && (Path[Index - 1] != '@'); Index--) {
    if (Path[Index - 1] == '/') {
      return 0;
    }
  }

  for ( ; (Index > 0) && (Path[Index] != 0); Index++, Digits++) {
    Char = Path[Index];
    if ((Char >= '0') && (Char <= '9')) {
      Char = (ap_u8)(Char - '0');
    } else if ((Char >= 'a') && (Char <= 'f')) {
      Char = (ap_u8)(Char - 'a' + 10);
    } else {
      return 0;
    }

    if (Digits == 16) {
      return 0;
    }

    Address = (Address << 4) | Char;
  }

  return Address;
}

/*
 * The numbers of the SD card's and the eMMC's controller (at SdBase and
 * EmmcBase) from /aliases of the device tree in Fdt.  Returns non-zero when at
 * least one was found.
 */
static inline int
ApMmcFromFdt (const ap_u8 *Fdt, ap_u32 Size, ap_u64 SdBase, ap_u64 EmmcBase, AP_MMC *Mmc)
{
  static const char  Aliases[8] = "aliases";
  ap_u32             At, End, Strings, StringsSize;
  ap_u32             Token, Length, Name, Index, Depth;
  int                InAliases;
  ap_u64             Address;

  Mmc->Sd   = AP_MMC_UNKNOWN;
  Mmc->Emmc = AP_MMC_UNKNOWN;
  if ((Size < 40u) || (ApBe32 (Fdt) != 0xD00DFEEDu) || (ApBe32 (Fdt + 4) > Size)) {
    return 0;
  }

  Size        = ApBe32 (Fdt + 4);
  At          = ApBe32 (Fdt + 8);
  Strings     = ApBe32 (Fdt + 12);
  StringsSize = ApBe32 (Fdt + 32);
  End         = ApBe32 (Fdt + 36);
  if (  (At > Size) || (End > Size - At) || ((At & 3u) != 0)
     || (Strings > Size) || (StringsSize > Size - Strings))
  {
    return 0;
  }

  End      += At;
  Depth     = 0;
  InAliases = 0;
  while (End - At >= 4u) {
    Token = ApBe32 (Fdt + At);
    At   += 4;
    if (Token == 1u) {                            /* FDT_BEGIN_NODE */
      for (Length = 0; (Length < End - At) && (Fdt[At + Length] != 0); Length++) {
      }

      if (Length == End - At) {
        break;
      }

      if ((++Depth == 2u) && (Length == 7u)) {
        InAliases = 1;
        for (Index = 0; Index < 7u; Index++) {
          InAliases &= (Fdt[At + Index] == (ap_u8)Aliases[Index]);
        }
      }

      Length++;
    } else if (Token == 2u) {                     /* FDT_END_NODE */
      if (InAliases && (Depth == 2u)) {
        break;
      }

      if (Depth-- == 0) {
        break;
      }

      Length = 0;
    } else if (Token == 3u) {                     /* FDT_PROP */
      if (End - At < 8u) {
        break;
      }

      Length = ApBe32 (Fdt + At);
      Name   = ApBe32 (Fdt + At + 4);
      At    += 8;
      if (Length > End - At) {
        break;
      }

      if (  InAliases && (Depth == 2u) && (Name < StringsSize) && (StringsSize - Name >= 5u)
         && (Fdt[Strings + Name] == 'm') && (Fdt[Strings + Name + 1] == 'm') && (Fdt[Strings + Name + 2] == 'c')
         && (Fdt[Strings + Name + 3] >= '0') && (Fdt[Strings + Name + 3] <= '9')
         && (Fdt[Strings + Name + 4] == 0))
      {
        Address = ApUnitAddress (Fdt + At, Length);
        if ((Address != 0) && (Address == SdBase)) {
          Mmc->Sd = (ap_u8)(Fdt[Strings + Name + 3] - '0');
        } else if ((Address != 0) && (Address == EmmcBase)) {
          Mmc->Emmc = (ap_u8)(Fdt[Strings + Name + 3] - '0');
        }
      }
    } else if (Token == 4u) {                     /* FDT_NOP */
      Length = 0;
    } else {
      break;
    }

    if (Length > End - At) {
      break;
    }

    At += Length;
    if (((4u - (At & 3u)) & 3u) > End - At) {
      break;
    }

    At = (At + 3u) & ~3u;
  }

  return (Mmc->Sd != AP_MMC_UNKNOWN) || (Mmc->Emmc != AP_MMC_UNKNOWN);
}

/*
 * Does U-Boot look at the eMMC before the SD card?  Its boot_targets start
 * "mmc1 mmc0 nvme scsi usb" on every Rockchip board.
 */
static inline int
ApEmmcFirst (const AP_MMC *Mmc)
{
  if (Mmc->Emmc != AP_MMC_UNKNOWN) {
    return Mmc->Emmc == 1u;
  }

  /* The one without an alias gets the next free number. */
  return Mmc->Sd == 0u;
}

/*
 * The place of Drive in the order U-Boot looks at the drives.
 */
static inline ap_u32
ApRank (ap_u32 Drive, const AP_MMC *Mmc)
{
  if (ApEmmcFirst (Mmc)) {
    if (Drive == AP_DRIVE_SD) {
      return AP_DRIVE_EMMC;
    }

    if (Drive == AP_DRIVE_EMMC) {
      return AP_DRIVE_SD;
    }
  }

  return Drive;
}

/*
 * Can this U-Boot be told to look at Drive only?
 */
static inline int
ApCanTarget (ap_u32 Drive, const AP_MMC *Mmc)
{
  if ((Drive == AP_DRIVE_SD) || (Drive == AP_DRIVE_EMMC)) {
    return (Mmc->Sd != AP_MMC_UNKNOWN) || (Mmc->Emmc != AP_MMC_UNKNOWN);
  }

  return (Drive != AP_DRIVE_ANY) && (Drive < AP_DRIVE_MAX);
}

/*
 * The entries for the Count systems on Drive[] (in U-Boot's order; Sure: U-Boot
 * starts it when it gets there) into Entry[], room for AP_DRIVE_MAX: a drive
 * each, or one AP_DRIVE_ANY.
 *
 *   Commands  the SPL takes a command for U-Boot from the request.  An older
 *             one does not, and U-Boot starts what it finds first: one entry.
 *
 * With a system U-Boot surely starts, the drives where it only may find one
 * (a data disk with a file system nobody can read here) get no entry.
 */
static inline ap_u32
ApEntries (const ap_u8 *Drive, const ap_u8 *Sure, ap_u32 Count, int Commands, const AP_MMC *Mmc, ap_u8 *Entry)
{
  ap_u32  Index;
  ap_u32  Found;
  int     AnySure;

  if (Count == 0) {
    return 0;
  }

  AnySure = 0;
  for (Index = 0; Index < Count; Index++) {
    AnySure |= (Sure[Index] != 0);
  }

  Found = 0;
  for (Index = 0; Commands && (Index < Count) && (Found < AP_DRIVE_MAX); Index++) {
    if (AnySure && !Sure[Index]) {
      continue;
    }

    if (Drive[Index] == AP_DRIVE_ANY) {
      continue;                                   /* a kind of drive nobody can name */
    }

    if (!ApCanTarget (Drive[Index], Mmc)) {
      Found = 0;                                  /* all or none can be told apart */
      break;
    }

    Entry[Found++] = Drive[Index];
  }

  if (Found == 0) {
    Entry[Found++] = AP_DRIVE_ANY;
  }

  return Found;
}

/*
 * The entry that is the default while Default System is Armbian: that of the
 * Stored drive, or Count when it is not here.  Nothing stored (AP_DRIVE_ANY,
 * the setting is from a firmware without it): the first, which is what U-Boot
 * started until now.
 */
static inline ap_u32
ApDefault (ap_u32 Stored, const ap_u8 *Entry, ap_u32 Count)
{
  ap_u32  Index;

  if ((Count != 0) && ((Stored == AP_DRIVE_ANY) || (Entry[0] == AP_DRIVE_ANY))) {
    return 0;
  }

  for (Index = 0; (Index < Count) && (Entry[Index] != Stored); Index++) {
  }

  return Index;
}

/*
 * Which of the boot options there are (Have[], their drives) becomes which
 * entry: Use[option] is the entry or AP_UNUSED (delete it), and Made[entry] is
 * non-zero when an option has it.  An option of the same drive first, so that
 * it keeps its number; one that is over takes an entry without an option.
 */
#define AP_UNUSED  0xFFFFFFFFu

static inline void
ApAssign (const ap_u8 *Have, ap_u32 HaveCount, const ap_u8 *Entry, ap_u32 Count, ap_u32 *Use, ap_u8 *Made)
{
  ap_u32  Index;
  ap_u32  Each;

  for (Each = 0; Each < Count; Each++) {
    Made[Each] = 0;
  }

  for (Index = 0; Index < HaveCount; Index++) {
    Use[Index] = AP_UNUSED;
    for (Each = 0; Each < Count; Each++) {
      if (!Made[Each] && (Entry[Each] == Have[Index])) {
        Use[Index] = Each;
        Made[Each] = 1;
        break;
      }
    }
  }

  for (Index = 0; Index < HaveCount; Index++) {
    for (Each = 0; (Each < Count) && (Use[Index] == AP_UNUSED); Each++) {
      if (!Made[Each]) {
        Use[Index] = Each;
        Made[Each] = 1;
      }
    }
  }
}

static inline ap_u32
ApAppend (char *Text, ap_u32 Size, ap_u32 At, const char *More)
{
  for ( ; *More != 0; More++, At++) {
    if (At + 1u < Size) {
      Text[At] = *More;
    }
  }

  if (Size != 0) {
    Text[(At < Size) ? At : Size - 1u] = 0;
  }

  return At;
}

/*
 * The drive in English, for U-Boot's screen and the log.
 */
static inline const char *
ApDriveName (ap_u32 Drive)
{
  static const char  *Names[AP_DRIVE_MAX] = { "drives", "SD card", "eMMC", "NVMe drive", "SATA drive", "USB drive" };

  return (Drive < AP_DRIVE_MAX) ? Names[Drive] : Names[0];
}

#define AP_COMMAND_SIZE  484u  /* the room in the request, with the NUL */

/*
 * The command for U-Boot that starts the system on Drive, or says that there
 * is none and restarts; it looks at no other drive.  Returns 0, and an empty
 * text, when it cannot be said or does not fit.
 *
 * "bootflow scan" goes through boot_targets.  When only the other controller
 * has an alias, the wanted one has any of the other numbers; those without a
 * device are passed over.
 */
static inline int
ApCommand (ap_u32 Drive, const AP_MMC *Mmc, char *Text, ap_u32 Size)
{
  char    Target[8];
  ap_u32  At;
  ap_u32  Index;
  ap_u8   Want;
  ap_u8   Other;

  if (Size == 0) {
    return 0;
  }

  Text[0] = 0;
  if (!ApCanTarget (Drive, Mmc)) {
    return 0;
  }

  At = ApAppend (Text, Size, 0, "setenv bootmeths script extlinux; setenv boot_targets");
  if ((Drive == AP_DRIVE_SD) || (Drive == AP_DRIVE_EMMC)) {
    Want  = (Drive == AP_DRIVE_SD) ? Mmc->Sd : Mmc->Emmc;
    Other = (Drive == AP_DRIVE_SD) ? Mmc->Emmc : Mmc->Sd;
    for (Index = 0; Index < 10u; Index++) {
      if ((Want != AP_MMC_UNKNOWN) ? (Index != Want) : ((Index == Other) || (Index >= AP_MMC_COUNT))) {
        continue;
      }

      ApAppend (Target, sizeof (Target), 0, " mmc0");
      Target[4] = (char)('0' + Index);
      At        = ApAppend (Text, Size, At, Target);
    }
  } else {
    At = ApAppend (Text, Size, At, (Drive == AP_DRIVE_NVME) ? " nvme" : (Drive == AP_DRIVE_SATA) ? " scsi" : " usb");
  }

  At = ApAppend (Text, Size, At, "; bootflow scan -lb; echo No system to start on the ");
  At = ApAppend (Text, Size, At, ApDriveName (Drive));
  At = ApAppend (Text, Size, At, ". Going back to the UEFI firmware.; sleep 5; reset");
  if (At >= Size) {
    Text[0] = 0;
    return 0;
  }

  return 1;
}

#endif
