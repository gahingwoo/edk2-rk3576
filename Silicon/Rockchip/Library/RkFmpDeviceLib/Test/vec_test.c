/*
  Runs SafeWrite.c on one case of safe-write-order.json (fed as text by
  vec_test.py) and prints the steps it takes.

  stdin: "unit U" then per region
    "R lba sectors markzero clear keeplba keepn ndiffer a c a c ..."

  Copyright (c) 2026, gahingwoo
  SPDX-License-Identifier: GPL-2.0-or-later
*/
#include <stdio.h>
#include <stdlib.h>
#include "../SafeWrite.h"

#define SEC    512u
#define TOTAL  (160u * 2048u)
#define MAXR   8

static uint8_t  *M;
static int      Cur;

static int
TRead (void *C, uint64_t L, uint32_t N, uint8_t *B)
{
  (void)C;
  memcpy (B, M + L * SEC, (size_t)N * SEC);
  return 0;
}

static int
TWrite (void *C, uint64_t L, uint32_t N, const uint8_t *B)
{
  (void)C;
  memcpy (M + L * SEC, B, (size_t)N * SEC);
  printf ("write %lu %u %d\n", (unsigned long)L, N, Cur);
  return 0;
}

static int
TZero (void *C, uint64_t L, uint32_t N)
{
  (void)C;
  memset (M + L * SEC, 0, (size_t)N * SEC);
  printf ("zero %lu %u %d\n", (unsigned long)L, N, Cur);
  return 0;
}

static int
TFlush (void *C)
{
  (void)C;
  printf ("flush %d\n", Cur);
  return 0;
}

int
main (void)
{
  static uint8_t  Scratch[RKSW_CHUNK_SECTORS * SEC];
  RKSW_STORE      S = { NULL, 1, TRead, TWrite, TZero, TFlush };
  RKSW_REGION     R[MAXR];
  unsigned        n = 0, i, Unit;
  unsigned long   Lba, KeepLba;
  unsigned        Sectors, MarkZero, Clear, KeepN, ND, a, c;

  M = calloc (TOTAL, SEC);
  if ((M == NULL) || (scanf (" unit %u", &Unit) != 1)) {
    return 2;
  }

  S.Unit = Unit;
  memset (R, 0, sizeof (R));
  while (n < MAXR && scanf (" R %lu %u %u %u %lu %u %u", &Lba, &Sectors, &MarkZero, &Clear, &KeepLba, &KeepN, &ND) == 7) {
    uint8_t  *Img = malloc ((size_t)Sectors * SEC);

    memset (Img, 0x11, (size_t)Sectors * SEC);
    memcpy (M + Lba * SEC, Img, (size_t)Sectors * SEC);
    for (i = 0; i < ND; i++) {
      if (scanf (" %u %u", &a, &c) != 2) {
        return 2;
      }

      memset (M + (Lba + a) * SEC, 0x22, (size_t)c * SEC);
    }

    if (MarkZero) {
      memset (M + Lba * SEC, 0, (size_t)Unit * SEC);
    }

    R[n].Name = "r"; R[n].Lba = Lba; R[n].Sectors = Sectors; R[n].Image = Img;
    R[n].Clear = (int)Clear; R[n].KeepLba = KeepLba; R[n].KeepSectors = KeepN;
    n++;
  }

  /* One region at a time, so that every step carries its region. */
  for (i = 0; i < n; i++) {
    Cur = (int)i;
    if (RkSafeWrite (&S, &R[i], 1, Scratch, NULL, NULL) != RKSW_OK) {
      printf ("error %d\n", Cur);
      return 1;
    }
  }

  return 0;
}
