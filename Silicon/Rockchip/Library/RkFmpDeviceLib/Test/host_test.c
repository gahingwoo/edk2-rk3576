/*
  Host test of the firmware write order against real images, with a power
  cut at every sector write.

  usage: host_test OLD-from-sector64.bin NEW-from-sector64.bin [stride [unit]]

  Layout: TaishanPi 3M and CM5-IO (idblock at 64 and 1088, FIT A at 16384,
  settings 43648..44031).

  After every cut:
    - the settings are untouched;
    - one idblock place is whole (old or new);
    - FIT A is whole (old or new) or has no FIT mark: never a mark over a
      mixed body;
    - running the update again ends in the new firmware.

  Copyright (c) 2026, gahingwoo
  SPDX-License-Identifier: GPL-2.0-or-later
*/
#include <stdio.h>
#include <stdlib.h>
#include "../SafeWrite.h"

#define SEC      512u
#define TOTAL    65536u
#define IDB_A    64u
#define IDB_B    1088u
#define FIT_A    16384u
#define FIT_N    27264u
#define KEEP     43648u
#define KEEP_N   384u

typedef struct {
  uint8_t  *M;
  long     Written;    /* sectors written so far */
  long     CutAt;      /* -1: never */
  int      Half;       /* the sector at the cut is left as garbage */
  int      Dead;
  long     Calls;
} MEDIUM;

static int
MRead (void *Ctx, uint64_t Lba, uint32_t N, uint8_t *Buf)
{
  MEDIUM  *D = Ctx;

  if (D->Dead) {
    return -1;
  }

  memcpy (Buf, D->M + Lba * SEC, (size_t)N * SEC);
  return 0;
}

static int
MPut (MEDIUM *D, uint64_t Lba, uint32_t N, const uint8_t *Buf)
{
  uint32_t  i;

  if (D->Dead) {
    return -1;
  }

  if ((Lba < IDB_A) || ((Lba + N > KEEP) && (Lba < KEEP + KEEP_N)) || (Lba + N > TOTAL)) {
    fprintf (stderr, "FAIL: write to a forbidden sector %lu+%u\n", (unsigned long)Lba, N);
    exit (1);
  }

  D->Calls++;
  for (i = 0; i < N; i++) {
    if (D->Written == D->CutAt) {
      if (D->Half) {
        memset (D->M + (Lba + i) * SEC, 0xA5, SEC);
      }

      D->Dead = 1;
      return -1;
    }

    if (Buf != NULL) {
      memcpy (D->M + (Lba + i) * SEC, Buf + (size_t)i * SEC, SEC);
    } else {
      memset (D->M + (Lba + i) * SEC, 0, SEC);
    }

    D->Written++;
  }

  return 0;
}

static int
MWrite (void *Ctx, uint64_t Lba, uint32_t N, const uint8_t *Buf)
{
  return MPut (Ctx, Lba, N, Buf);
}

static int
MZero (void *Ctx, uint64_t Lba, uint32_t N)
{
  return MPut (Ctx, Lba, N, NULL);
}

static int
MFlush (void *Ctx)
{
  return ((MEDIUM *)Ctx)->Dead ? -1 : 0;
}

static uint8_t *
Load (const char *Path)
{
  uint8_t  *M = calloc (TOTAL, SEC);
  FILE     *F = fopen (Path, "rb");
  size_t   i;

  if ((M == NULL) || (F == NULL)) {
    perror (Path);
    exit (2);
  }

  if (fread (M + IDB_A * SEC, 1, (size_t)(KEEP - IDB_A) * SEC, F) == 0) {
    perror (Path);
    exit (2);
  }

  fclose (F);
  for (i = 0; i < (size_t)KEEP_N * SEC; i++) {
    M[(size_t)KEEP * SEC + i] = (uint8_t)(i * 7 + 3);   /* the user's settings */
  }

  return M;
}

static int
Same (const uint8_t *A, const uint8_t *B, uint32_t Lba, uint32_t N)
{
  return memcmp (A + (size_t)Lba * SEC, B + (size_t)Lba * SEC, (size_t)N * SEC) == 0;
}

static int
IsFit (const uint8_t *M)
{
  static const uint8_t  Magic[4] = { 0xd0, 0x0d, 0xfe, 0xed };

  return memcmp (M + (size_t)FIT_A * SEC, Magic, 4) == 0;
}

int
main (int argc, char **argv)
{
  uint8_t      *Old, *New, *Want, *Work, *NewIdbAtB;
  uint8_t      Scratch[RKSW_CHUNK_SECTORS * SEC];
  RKSW_STORE   S;
  RKSW_REGION  R[3];
  MEDIUM       D;
  uint32_t     Idb, Unit, n = 0;
  long         Stride, Total, Cut, Boot = 0, NoFit = 0, Cuts = 0;
  int          Half, St;

  if (argc < 3) {
    fprintf (stderr, "usage: %s OLD NEW [stride [unit]]\n", argv[0]);
    return 2;
  }

  Stride = argc > 3 ? atol (argv[3]) : 1;
  Unit   = argc > 4 ? (uint32_t)atol (argv[4]) : 1;
  Old    = Load (argv[1]);
  New    = Load (argv[2]);

  /* The idblock: from 64 to its last sector that is not zero. */
  for (Idb = IDB_B - IDB_A; Idb > 0; Idb--) {
    static const uint8_t  Z[SEC];
    if (memcmp (New + (size_t)(IDB_A + Idb - 1) * SEC, Z, SEC) != 0) {
      break;
    }
  }

  Idb = (Idb + Unit - 1) / Unit * Unit;
  if ((Idb == 0) || (Idb > 960) || memcmp (New + IDB_A * SEC, "RKNS", 4) || !IsFit (New) || !IsFit (Old)) {
    fprintf (stderr, "not a firmware image of this layout\n");
    return 2;
  }

  NewIdbAtB = calloc (Idb, SEC);
  memcpy (NewIdbAtB, New + IDB_A * SEC, (size_t)Idb * SEC);

  memset (R, 0, sizeof (R));
  R[n].Name = "idblock at 1088"; R[n].Lba = IDB_B; R[n].Sectors = Idb; R[n].Image = NewIdbAtB; n++;
  R[n].Name = "idblock at 64";   R[n].Lba = IDB_A; R[n].Sectors = Idb; R[n].Image = New + IDB_A * SEC; n++;
  R[n].Name = "FIT A";           R[n].Lba = FIT_A; R[n].Sectors = FIT_N; R[n].Image = New + (size_t)FIT_A * SEC;
  R[n].KeepLba = KEEP; R[n].KeepSectors = KEEP_N; n++;

  S.Unit = Unit; S.Read = MRead; S.Write = MWrite; S.Zero = MZero; S.Flush = MFlush; S.Ctx = &D;

  /* What the medium must hold in the end. */
  Want = malloc ((size_t)TOTAL * SEC);
  memcpy (Want, Old, (size_t)TOTAL * SEC);
  memcpy (Want + (size_t)IDB_B * SEC, NewIdbAtB, (size_t)Idb * SEC);
  memcpy (Want + (size_t)IDB_A * SEC, New + IDB_A * SEC, (size_t)Idb * SEC);
  memcpy (Want + (size_t)FIT_A * SEC, New + (size_t)FIT_A * SEC, (size_t)(KEEP - FIT_A) * SEC);

  /* A run without a cut. */
  Work = malloc ((size_t)TOTAL * SEC);
  memcpy (Work, Old, (size_t)TOTAL * SEC);
  memset (&D, 0, sizeof (D));
  D.M = Work; D.CutAt = -1;
  St = RkSafeWrite (&S, R, n, Scratch, NULL, NULL);
  if ((St != RKSW_OK) || memcmp (Work, Want, (size_t)TOTAL * SEC)) {
    fprintf (stderr, "FAIL: plain run, status %d\n", St);
    return 1;
  }

  Total = D.Written;
  printf ("plain run: %ld sectors in %ld writes, idblock %u sectors, unit %u\n", Total, D.Calls, Idb, Unit);

  /* Again on the finished medium: nothing is written. */
  D.Written = 0; D.Calls = 0;
  St = RkSafeWrite (&S, R, n, Scratch, NULL, NULL);
  if ((St != RKSW_OK) || (D.Calls != 0)) {
    fprintf (stderr, "FAIL: second run wrote %ld times\n", D.Calls);
    return 1;
  }

  for (Cut = 0; Cut < Total; Cut += Stride) {
    for (Half = 0; Half < 2; Half++) {
      int  IdbOk, FitOld, FitNew;

      memcpy (Work, Old, (size_t)TOTAL * SEC);
      memset (&D, 0, sizeof (D));
      D.M = Work; D.CutAt = Cut; D.Half = Half;
      St = RkSafeWrite (&S, R, n, Scratch, NULL, NULL);
      if (St != RKSW_ERR_IO) {
        fprintf (stderr, "FAIL: cut %ld not seen, status %d\n", Cut, St);
        return 1;
      }

      Cuts++;
      if (!Same (Work, Old, KEEP, KEEP_N)) {
        fprintf (stderr, "FAIL: cut %ld/%d: settings changed\n", Cut, Half);
        return 1;
      }

      IdbOk = Same (Work, Old, IDB_A, Idb) || Same (Work, New, IDB_A, Idb) ||
              (memcmp (Work + (size_t)IDB_B * SEC, NewIdbAtB, (size_t)Idb * SEC) == 0) ||
              (!memcmp (Old + (size_t)IDB_B * SEC, "RKNS", 4) && Same (Work, Old, IDB_B, Idb));
      if (!IdbOk) {
        fprintf (stderr, "FAIL: cut %ld/%d: no whole idblock\n", Cut, Half);
        return 1;
      }

      FitOld = Same (Work, Old, FIT_A, KEEP - FIT_A);
      FitNew = Same (Work, New, FIT_A, KEEP - FIT_A);
      if (FitOld || FitNew) {
        Boot++;
      } else if (IsFit (Work)) {
        fprintf (stderr, "FAIL: cut %ld/%d: FIT mark over a mixed body\n", Cut, Half);
        return 1;
      } else {
        NoFit++;
      }

      /* Power is back: the update runs again. */
      D.Dead = 0; D.CutAt = -1;
      St = RkSafeWrite (&S, R, n, Scratch, NULL, NULL);
      if ((St != RKSW_OK) || memcmp (Work, Want, (size_t)TOTAL * SEC)) {
        fprintf (stderr, "FAIL: cut %ld/%d: the retry did not finish, status %d\n", Cut, Half, St);
        return 1;
      }
    }
  }

  printf ("PASS: %ld cuts (stride %ld): firmware whole %ld, no FIT mark (SPL goes on to the SD card) %ld; "
          "settings never touched, one idblock always whole, every retry finished\n",
          Cuts, Stride, Boot, NoFit);
  return 0;
}
