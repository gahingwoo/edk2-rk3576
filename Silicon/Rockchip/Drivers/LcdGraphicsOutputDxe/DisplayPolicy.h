/** @file
 *
 *  Which connector the picture goes to and in what mode, as plain C with no
 *  EDK2 header so that scripts/tests/display-policy-host can check it.
 *
 *  GraphicsConsoleDxe asserts when a mode has less than 80 x 25 characters
 *  of 8 x 19 pixels, and an assert stops the board, in a RELEASE build too.
 *  So a mode that small never becomes the GOP's: not by falling back to
 *  640x480 and turning it, not from a setting, not from an EDID.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef DISPLAY_POLICY_H_
#define DISPLAY_POLICY_H_

#ifndef DSP_INLINE
#ifdef _MSC_VER
#define DSP_INLINE  static __inline
#else
#define DSP_INLINE  static inline
#endif
#endif

typedef unsigned int  dsp_u32;

#define DSP_CONSOLE_WIDTH   (80 * 8)
#define DSP_CONSOLE_HEIGHT  (25 * 19)

/* Kinds of connector. */
#define DSP_OTHER  0u
#define DSP_HDMI   1u
#define DSP_DSI    2u

/*
 * Whether a connector stays in use after detection.  "Force Output" is for
 * monitors whose hot-plug cannot be trusted.  A DSI connector that says "no
 * panel" has asked the panel's touch controller: lighting it anyway only
 * takes the picture, and the panel's rotation, away from HDMI.
 */
DSP_INLINE int
DspKeep (dsp_u32 Kind, int Detected, int Force)
{
  return Detected || (Force && (Kind != DSP_DSI));
}

/*
 * The connector to light when none has a sink: HDMI if there is one, else
 * the first.  Count is at least 1.
 */
DSP_INLINE dsp_u32
DspForced (const dsp_u32 *Kinds, dsp_u32 Count)
{
  dsp_u32  Index;

  for (Index = 0; Index < Count; Index++) {
    if (Kinds[Index] == DSP_HDMI) {
      return Index;
    }
  }

  return 0;
}

DSP_INLINE int
DspFitsConsole (dsp_u32 Width, dsp_u32 Height)
{
  return (Width >= DSP_CONSOLE_WIDTH) && (Height >= DSP_CONSOLE_HEIGHT);
}

/* Where the mode comes from. */
#define DSP_MODE_NONE      0u   /* no GOP */
#define DSP_MODE_WANTED    1u   /* the native mode or the one chosen in setup */
#define DSP_MODE_FALLBACK  2u   /* 1920x1080, as after a failed EDID read */

/*
 * Width x Height is the wanted mode as the connector scans it, 0 x 0 when
 * there is none.  It has to fit without the rotation too, which comes off
 * while an OS loader runs.  *Rotation goes to 0 when the turned picture
 * would be too small.
 */
DSP_INLINE dsp_u32
DspChooseMode (dsp_u32 Kind, dsp_u32 Width, dsp_u32 Height, dsp_u32 *Rotation)
{
  dsp_u32  Source;

  Source = DSP_MODE_WANTED;
  if (!DspFitsConsole (Width, Height)) {
    if (Kind == DSP_DSI) {
      return DSP_MODE_NONE;       /* a panel has no other mode */
    }

    Source = DSP_MODE_FALLBACK;
    Width  = 1920;
    Height = 1080;
  }

  if (((*Rotation == 90) || (*Rotation == 270)) && !DspFitsConsole (Height, Width)) {
    *Rotation = 0;
  }

  return Source;
}

#endif
