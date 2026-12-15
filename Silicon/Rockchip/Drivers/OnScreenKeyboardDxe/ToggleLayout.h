/** @file
 *
 *  Where the keyboard's toggle key goes, as plain C with no EDK2 header so
 *  that scripts/tests/osk-toggle-host can check it on the host.
 *
 *  The toggle sits in the top right corner of the picture, OSK_TOGGLE_INSET
 *  pixels in from the top edge and from the right edge, whatever the size
 *  of the screen.  The screen is the GOP's current mode (its
 *  HorizontalResolution and VerticalResolution, in the picture's own
 *  coordinates, so a rotated picture is already in it), never its
 *  PixelsPerScanLine.
 *
 *  Its size comes from the docked keyboard's rows, so it does not change
 *  with the keyboard's mode: four fifths of a row high, at least 24 pixels.
 *  It is half again as wide as it is high.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef OSK_TOGGLE_LAYOUT_H_
#define OSK_TOGGLE_LAYOUT_H_

#ifndef OTL_INLINE
#ifdef _MSC_VER
#define OTL_INLINE  static __inline
#else
#define OTL_INLINE  static inline
#endif
#endif

typedef unsigned int  otl_u32;
typedef int           otl_i32;

//
// Pixels between the toggle and the top edge, and between the toggle and
// the right edge.
//
#define OSK_TOGGLE_INSET  2

#define OTL_MIN(a, b)  (((a) < (b)) ? (a) : (b))
#define OTL_MAX(a, b)  (((a) > (b)) ? (a) : (b))

/*
 * The toggle's rectangle on a ScreenW x ScreenH picture.  RowUnits is the
 * number of quarter-key units across a keyboard row.
 */
OTL_INLINE void
OtlToggleRect (
  otl_u32  ScreenW,
  otl_u32  ScreenH,
  otl_u32  RowUnits,
  otl_i32  *X,
  otl_i32  *Y,
  otl_i32  *W,
  otl_i32  *H
  )
{
  otl_u32  ToggleH;

  ToggleH = OTL_MAX (OTL_MAX (OTL_MIN (ScreenH / 15, 4 * OTL_MAX (ScreenW / RowUnits, 4)), 20) * 4 / 5, 24);

  *W = (otl_i32)(ToggleH * 3 / 2);
  *H = (otl_i32)ToggleH;
  *X = (otl_i32)ScreenW - *W - OSK_TOGGLE_INSET;
  *Y = OSK_TOGGLE_INSET;
  if (*X < 0) {
    *X = 0;
  }
}

#endif
