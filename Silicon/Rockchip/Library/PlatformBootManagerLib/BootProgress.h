/** @file
 *
 *  The boot progress bar under the logo, as plain C with no EDK2 header so
 *  that scripts/tests/bootprogress-host can check it on the host.
 *
 *  The bar is 100 blocks across the whole width of the picture: block I
 *  starts at I * Width / 100 and ends where block I + 1 starts, less a one
 *  pixel gap, and the last block ends at the right edge.  Width is the
 *  GOP's current mode's HorizontalResolution, in the picture's own
 *  coordinates (a rotated picture is already in it), never its
 *  PixelsPerScanLine.
 *
 *  BootLogoUpdateProgress () of MdeModulePkg makes every block Width / 100
 *  pixels, rounded down, so its bar stops short of the right edge by the
 *  remainder: 80 pixels at 1280 (the TaishanPi 3M), 20 at 1920, 60 at
 *  2560, 40 at 3840.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef BOOT_PROGRESS_H_
#define BOOT_PROGRESS_H_

#ifndef BP_INLINE
#ifdef _MSC_VER
#define BP_INLINE  static __inline
#else
#define BP_INLINE  static inline
#endif
#endif

typedef unsigned int  bp_u32;

#define BP_BLOCKS  100

/*
 * Block Index (0 .. BP_BLOCKS - 1) of the bar on a picture Width pixels
 * wide: its left edge in *X and its width in *W.  *W is 0 when the picture
 * is too narrow for the block to have a pixel; draw nothing then.
 */
BP_INLINE void
BpBlock (
  bp_u32  Width,
  bp_u32  Index,
  bp_u32  *X,
  bp_u32  *W
  )
{
  bp_u32  End;

  *X  = (bp_u32)(((unsigned long long)Index * Width) / BP_BLOCKS);
  End = (bp_u32)(((unsigned long long)(Index + 1) * Width) / BP_BLOCKS);
  *W  = End - *X;
  if ((Index + 1 < BP_BLOCKS) && (*W > 1)) {
    *W -= 1;
  }
}

#endif
