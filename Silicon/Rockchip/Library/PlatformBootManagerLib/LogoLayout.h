/** @file
 *
 *  Where the boot logo goes above the list of systems (OsPicker.c), as plain
 *  C with no EDK2 header so that a host test can check it.  The same file is
 *  in edk2-rk3576 and edk2-rk3588.
 *
 *  Logo and list are centred together.  A logo too high for the space above
 *  the list is shown at half, a third or a quarter of its size; if that is
 *  too high as well, the list is alone, as it was.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef LOGO_LAYOUT_H_
#define LOGO_LAYOUT_H_

#ifndef LL_INLINE
#ifdef _MSC_VER
#define LL_INLINE  static __inline
#else
#define LL_INLINE  static inline
#endif
#endif

typedef unsigned int  ll_u32;

#define LL_CELL_H      19u   /* a text line of GraphicsConsoleDxe */
#define LL_GAP         19u   /* between the logo and the list */
#define LL_MAX_SHRINK  4u

typedef struct {
  ll_u32  Shrink;            /* 1 to LL_MAX_SHRINK; 0: no logo */
  ll_u32  X, Y;              /* of the logo, in pixels */
  ll_u32  Width, Height;     /* of the logo as shown */
  ll_u32  Row;               /* the list's first text line */
} LL_LAYOUT;

/*
 * ScreenW, ScreenH   the picture, turned or not
 * Rows               text lines; GraphicsConsoleDxe centres them
 * ListRows           lines the list takes
 * LogoW, LogoH       the logo without its black border, 0 for none
 */
LL_INLINE void
LlPlace (
  ll_u32     ScreenW,
  ll_u32     ScreenH,
  ll_u32     Rows,
  ll_u32     ListRows,
  ll_u32     LogoW,
  ll_u32     LogoH,
  LL_LAYOUT  *L
  )
{
  ll_u32  Shrink, Width, Height, Total, Grid, Top, Row;

  L->Shrink = 0;
  L->X      = 0;
  L->Y      = 0;
  L->Width  = 0;
  L->Height = 0;
  L->Row    = (Rows > ListRows) ? (Rows - ListRows) / 2 : 0;

  if ((LogoW == 0) || (LogoH == 0) || (Rows < ListRows) || (Rows * LL_CELL_H > ScreenH)) {
    return;
  }

  Grid = (ScreenH - Rows * LL_CELL_H) / 2;
  for (Shrink = 1; Shrink <= LL_MAX_SHRINK; Shrink++) {
    Width  = LogoW / Shrink;
    Height = LogoH / Shrink;
    if ((Width == 0) || (Height == 0)) {
      return;
    }

    Total = Height + LL_GAP + ListRows * LL_CELL_H;
    if ((Width > ScreenW) || (Total > ScreenH)) {
      continue;
    }

    /* The list starts on the first text line that leaves the logo its place. */
    Top = (ScreenH - Total) / 2 + Height + LL_GAP;
    Row = (Top > Grid) ? (Top - Grid + LL_CELL_H - 1) / LL_CELL_H : 0;
    if (Row > Rows - ListRows) {
      Row = Rows - ListRows;
    }

    if (Grid + Row * LL_CELL_H < Height + LL_GAP) {
      continue;
    }

    L->Shrink = Shrink;
    L->Width  = Width;
    L->Height = Height;
    L->X      = (ScreenW - Width) / 2;
    L->Y      = Grid + Row * LL_CELL_H - LL_GAP - Height;
    L->Row    = Row;
    return;
  }
}

#endif
