/** @file
  The firmware write order (safe-write-order/1).

  Per region: nothing when no unit outside the settings differs; else the
  first unit to zeros, every run of differing units after the first (lowest
  first), the first unit last, flush, read back, compare. Only then the next
  region.

  Copyright (c) 2026, gahingwoo
  SPDX-License-Identifier: GPL-2.0-or-later
**/
#include "SafeWrite.h"

typedef struct {
  const RKSW_STORE   *Store;
  RKSW_U8            *Scratch;
  RKSW_PROGRESS      Progress;
  void               *ProgressCtx;
  RKSW_U32           Done;
  RKSW_U32           Total;
} RKSW_RUN;

static int
IsKept (
  const RKSW_REGION  *R,
  RKSW_U32           Unit,
  RKSW_U32           K
  )
{
  RKSW_U64  First = R->Lba + (RKSW_U64)K * Unit;

  return R->KeepSectors != 0 &&
         First < R->KeepLba + R->KeepSectors &&
         First + Unit > R->KeepLba;
}

static int
IsZero (
  const RKSW_U8  *Buf,
  RKSW_U32       Bytes
  )
{
  RKSW_U32  i;

  for (i = 0; i < Bytes; i++) {
    if (Buf[i] != 0) {
      return 0;
    }
  }

  return 1;
}

/*
  One pass over the region. Write == 0: count the differing units and look
  at the mark. Write == 1: write the runs of differing units after the first.
*/
static int
Pass (
  RKSW_RUN           *Run,
  const RKSW_REGION  *R,
  int                Write,
  RKSW_U32           *Differ,
  int                *MarkZero
  )
{
  const RKSW_STORE  *S     = Run->Store;
  RKSW_U32          Unit   = S->Unit;
  RKSW_U32          Units  = R->Sectors / Unit;
  RKSW_U32          UB     = Unit * RKSW_SECTOR;
  RKSW_U32          PerChunk = RKSW_CHUNK_SECTORS / Unit;
  RKSW_U32          K, N, i;
  RKSW_U32          RunStart = 0, RunLen = 0;

  *Differ = 0;
  for (K = 0; K < Units; K += N) {
    N = Units - K < PerChunk ? Units - K : PerChunk;
    if (S->Read (S->Ctx, R->Lba + (RKSW_U64)K * Unit, N * Unit, Run->Scratch) != 0) {
      return RKSW_ERR_IO;
    }

    for (i = 0; i < N; i++) {
      RKSW_U32  U = K + i;
      int       D;

      if (U == 0) {
        *MarkZero = IsZero (Run->Scratch, UB);
      }

      D = !IsKept (R, Unit, U) &&
          RKSW_CMP (Run->Scratch + (RKSW_U64)i * UB, R->Image + (RKSW_U64)U * UB, UB) != 0;
      if (D) {
        (*Differ)++;
      }

      if (!Write || (U == 0)) {
        continue;
      }

      if (D) {
        if (RunLen == 0) {
          RunStart = U;
        }

        RunLen++;
      }

      if ((!D || (U == Units - 1)) && (RunLen != 0)) {
        if (S->Write (
                 S->Ctx,
                 R->Lba + (RKSW_U64)RunStart * Unit,
                 RunLen * Unit,
                 R->Image + (RKSW_U64)RunStart * UB
                 ) != 0)
        {
          return RKSW_ERR_IO;
        }

        Run->Done += RunLen;
        RunLen     = 0;
        if (Run->Progress != NULL) {
          Run->Progress (Run->ProgressCtx, Run->Done, Run->Total);
        }
      }
    }
  }

  return RKSW_OK;
}

static int
CheckRegion (
  const RKSW_STORE   *S,
  const RKSW_REGION  *R
  )
{
  if ((S->Unit == 0) || (RKSW_CHUNK_SECTORS % S->Unit != 0) ||
      (R->Sectors == 0) || (R->Sectors % S->Unit != 0) || (R->Lba % S->Unit != 0))
  {
    return RKSW_ERR_PARAM;
  }

  if (!R->Clear && ((R->Image == NULL) || IsKept (R, S->Unit, 0))) {
    return RKSW_ERR_PARAM;   /* the mark is never a kept sector */
  }

  return RKSW_OK;
}

static int
ClearRegion (
  RKSW_RUN           *Run,
  const RKSW_REGION  *R
  )
{
  const RKSW_STORE  *S  = Run->Store;
  RKSW_U32          UB  = S->Unit * RKSW_SECTOR;

  if (S->Read (S->Ctx, R->Lba, S->Unit, Run->Scratch) != 0) {
    return RKSW_ERR_IO;
  }

  if (IsZero (Run->Scratch, UB)) {
    return RKSW_OK;
  }

  if ((S->Zero (S->Ctx, R->Lba, S->Unit) != 0) || (S->Flush (S->Ctx) != 0) ||
      (S->Read (S->Ctx, R->Lba, S->Unit, Run->Scratch) != 0))
  {
    return RKSW_ERR_IO;
  }

  return IsZero (Run->Scratch, UB) ? RKSW_OK : RKSW_ERR_VERIFY;
}

int
RkSafeWrite (
  const RKSW_STORE   *Store,
  const RKSW_REGION  *Regions,
  RKSW_U32           Count,
  RKSW_U8            *Scratch,
  RKSW_PROGRESS      Progress,
  void               *ProgressCtx
  )
{
  RKSW_RUN  Run;
  RKSW_U32  i, Differ;
  int       MarkZero, Status;

  Run.Store       = Store;
  Run.Scratch     = Scratch;
  Run.Progress    = Progress;
  Run.ProgressCtx = ProgressCtx;
  Run.Done        = 0;
  Run.Total       = 0;

  /* Checks and the total for the progress bar; nothing is written. */
  for (i = 0; i < Count; i++) {
    Status = CheckRegion (Store, &Regions[i]);
    if (Status != RKSW_OK) {
      return Status;
    }

    if (Regions[i].Clear) {
      continue;
    }

    MarkZero = 0;
    Status   = Pass (&Run, &Regions[i], 0, &Differ, &MarkZero);
    if (Status != RKSW_OK) {
      return Status;
    }

    Run.Total += Differ;
  }

  for (i = 0; i < Count; i++) {
    const RKSW_REGION  *R = &Regions[i];

    if (R->Clear) {
      Status = ClearRegion (&Run, R);
      if (Status != RKSW_OK) {
        return Status;
      }

      continue;
    }

    MarkZero = 0;
    Status   = Pass (&Run, R, 0, &Differ, &MarkZero);
    if (Status != RKSW_OK) {
      return Status;
    }

    if (Differ == 0) {
      continue;   /* nothing differs: not even the mark is touched */
    }

    if (!MarkZero && (Store->Zero (Store->Ctx, R->Lba, Store->Unit) != 0)) {
      return RKSW_ERR_IO;
    }

    Status = Pass (&Run, R, 1, &Differ, &MarkZero);
    if (Status != RKSW_OK) {
      return Status;
    }

    if (Store->Write (Store->Ctx, R->Lba, Store->Unit, R->Image) != 0) {   /* the mark, last */
      return RKSW_ERR_IO;
    }

    if (Store->Flush (Store->Ctx) != 0) {
      return RKSW_ERR_IO;
    }

    Status = Pass (&Run, R, 0, &Differ, &MarkZero);
    if (Status != RKSW_OK) {
      return Status;
    }

    if (Differ != 0) {
      return RKSW_ERR_VERIFY;
    }
  }

  return RKSW_OK;
}
