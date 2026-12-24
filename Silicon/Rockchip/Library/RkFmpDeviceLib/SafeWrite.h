/** @file
  The firmware write order (safe-write-order/1) behind a small storage
  interface, so that the same code runs in the firmware and in a host test
  against an image file.

  The rule and its test vectors: docs in the safe-update design,
  order/README.md and order/safe-write-order.json.

  Copyright (c) 2026, gahingwoo
  SPDX-License-Identifier: GPL-2.0-or-later
**/
#ifndef RK_SAFE_WRITE_H_
#define RK_SAFE_WRITE_H_

#ifdef RK_SAFE_WRITE_HOST
  #include <stdint.h>
  #include <string.h>
typedef uint8_t   RKSW_U8;
typedef uint32_t  RKSW_U32;
typedef uint64_t  RKSW_U64;
#define RKSW_CMP(a, b, n)  memcmp ((a), (b), (n))
#else
  #include <Base.h>
  #include <Library/BaseMemoryLib.h>
typedef UINT8   RKSW_U8;
typedef UINT32  RKSW_U32;
typedef UINT64  RKSW_U64;
#define RKSW_CMP(a, b, n)  CompareMem ((a), (b), (n))
#endif

#define RKSW_SECTOR         512u
#define RKSW_CHUNK_SECTORS  128u   /* compare buffer, a multiple of every unit */

#define RKSW_OK         0
#define RKSW_ERR_IO     1   /* the medium reported an error */
#define RKSW_ERR_VERIFY 2   /* read back differs from what was written */
#define RKSW_ERR_PARAM  3   /* a region is not whole units, or its mark is kept */

typedef struct {
  void      *Ctx;
  RKSW_U32  Unit;   /* sectors per write: 1 on eMMC and SD, 8 on SPI NOR */
  int       (*Read)(void *Ctx, RKSW_U64 Lba, RKSW_U32 Sectors, RKSW_U8 *Buf);
  int       (*Write)(void *Ctx, RKSW_U64 Lba, RKSW_U32 Sectors, const RKSW_U8 *Buf);
  int       (*Zero)(void *Ctx, RKSW_U64 Lba, RKSW_U32 Sectors);
  int       (*Flush)(void *Ctx);
} RKSW_STORE;

typedef struct {
  const char     *Name;
  RKSW_U64       Lba;
  RKSW_U32       Sectors;
  const RKSW_U8  *Image;        /* Sectors * 512 bytes; unused when Clear */
  RKSW_U64       KeepLba;       /* the settings: never written, absolute */
  RKSW_U32       KeepSectors;   /* 0: nothing kept */
  int            Clear;         /* only take the first unit away */
} RKSW_REGION;

/* Done and Total count units to write over all regions. */
typedef void (*RKSW_PROGRESS)(void *Ctx, RKSW_U32 Done, RKSW_U32 Total);

/*
  Regions in the order of the rule: FIT B body, FIT B header, idblock at
  1088, idblock at 64, FIT A, clear of a stale FIT B header.
  Scratch: RKSW_CHUNK_SECTORS * 512 bytes.
  Safe to call again after a power cut or an error: it writes what differs.
*/
int
RkSafeWrite (
  const RKSW_STORE   *Store,
  const RKSW_REGION  *Regions,
  RKSW_U32           Count,
  RKSW_U8            *Scratch,
  RKSW_PROGRESS      Progress,
  void               *ProgressCtx
  );

#endif
