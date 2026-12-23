/** @file
 *
 *  The largest picture an EDID announces, to tell whether a mode chosen in
 *  setup can show on the monitor.  Plain C with no EDK2 header so that
 *  scripts/tests/display-mode-host can check it.
 *
 *  A monitor shows smaller modes than it lists, so a mode does not have to be
 *  in the list: it must not be wider, higher or faster than all of it.
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef EDID_LIMITS_H_
#define EDID_LIMITS_H_

#define EDL_BLOCK  128u

/* 0: not known.  Clock in kHz. */
typedef struct {
  unsigned int    Width;
  unsigned int    Height;
  unsigned int    Clock;
} EDID_LIMITS;

/* A CEA-861 video code: fills in *Mode and returns 1, or returns 0. */
typedef int (*EDL_VIC_MODE) (unsigned int Vic, EDID_LIMITS *Mode);

static inline void
EdlAdd (EDID_LIMITS *Limits, unsigned int Width, unsigned int Height, unsigned int Clock)
{
  if (Width > Limits->Width) {
    Limits->Width = Width;
  }

  if (Height > Limits->Height) {
    Limits->Height = Height;
  }

  if (Clock > Limits->Clock) {
    Limits->Clock = Clock;
  }
}

/* An 18 byte descriptor: a detailed timing, or the monitor's range limits. */
static inline void
EdlDescriptor (EDID_LIMITS *Limits, const unsigned char *D)
{
  unsigned int  Clock;

  Clock = (D[0] | ((unsigned int)D[1] << 8)) * 10;
  if (Clock != 0) {
    if ((D[17] & 0x80) == 0) {      /* interlaced modes are not used */
      EdlAdd (
        Limits,
        D[2] | ((unsigned int)(D[4] & 0xF0) << 4),
        D[5] | ((unsigned int)(D[7] & 0xF0) << 4),
        Clock
        );
    }
  } else if ((D[3] == 0xFD) && (D[9] != 0) && (D[9] != 0xFF)) {
    EdlAdd (Limits, 0, 0, D[9] * 10000u);
  }
}

static inline void
EdlCea (EDID_LIMITS *Limits, const unsigned char *Ext, EDL_VIC_MODE VicMode)
{
  static const unsigned int  HdmiVics[] = { 0, 95, 94, 93, 98 };
  unsigned int               End, At, Length, Index, Vic, Skip;
  EDID_LIMITS                Mode;

  End = Ext[2];
  if ((Ext[1] < 3) || (End < 4) || (End > EDL_BLOCK - 1)) {
    return;                         /* no data blocks and no timings */
  }

  for (At = 4; At < End; At += 1 + Length) {
    Length = Ext[At] & 0x1Fu;
    if (At + 1 + Length > End) {
      break;
    }

    if ((Ext[At] >> 5) == 2) {      /* video data block */
      for (Index = 1; Index <= Length; Index++) {
        Vic = Ext[At + Index];
        if ((Vic > 128) && (Vic < 193)) {
          Vic &= 0x7F;              /* the native mark */
        }

        if (VicMode (Vic, &Mode)) {
          EdlAdd (Limits, Mode.Width, Mode.Height, Mode.Clock);
        }
      }
    } else if (((Ext[At] >> 5) == 3) && (Length >= 8) &&
               (Ext[At + 1] == 0x03) && (Ext[At + 2] == 0x0C) && (Ext[At + 3] == 0x00) &&
               ((Ext[At + 8] & 0x20) != 0))
    {
      /* HDMI: the 4K modes of HDMI 1.4 */
      Skip = 10 + (((Ext[At + 8] & 0x80) != 0) ? 2 : 0) + (((Ext[At + 8] & 0x40) != 0) ? 2 : 0);
      if (Skip <= Length) {
        for (Index = 1; (Index <= (unsigned int)(Ext[At + Skip] >> 5)) && (Skip + Index <= Length); Index++) {
          Vic = Ext[At + Skip + Index];
          if ((Vic > 0) && (Vic < 5) && VicMode (HdmiVics[Vic], &Mode)) {
            EdlAdd (Limits, Mode.Width, Mode.Height, Mode.Clock);
          }
        }
      }
    }
  }

  for (At = End; At + 18 <= EDL_BLOCK - 1; At += 18) {
    if ((Ext[At] | Ext[At + 1]) == 0) {
      break;
    }

    EdlDescriptor (Limits, &Ext[At]);
  }
}

/* Edid: Size bytes, whole blocks with good checksums; Size 0 when unknown. */
static inline void
EdlRead (EDID_LIMITS *Limits, const unsigned char *Edid, unsigned int Size, EDL_VIC_MODE VicMode)
{
  unsigned int  Index, Width, Height;

  Limits->Width  = 0;
  Limits->Height = 0;
  Limits->Clock  = 0;

  if (Size < EDL_BLOCK) {
    return;
  }

  /* Established timings: the largest of each byte is enough. */
  if ((Edid[37] & 0x80) != 0) {
    EdlAdd (Limits, 1152, 870, 0);
  }

  if ((Edid[36] & 0x01) != 0) {
    EdlAdd (Limits, 1280, 1024, 0);
  } else if ((Edid[36] & 0x0E) != 0) {
    EdlAdd (Limits, 1024, 768, 0);
  } else if (((Edid[36] & 0xC0) | (Edid[35] & 0x03)) != 0) {
    EdlAdd (Limits, 800, 600, 0);
  } else if ((Edid[35] & 0x3C) != 0) {
    EdlAdd (Limits, 640, 480, 0);
  }

  for (Index = 38; Index < 54; Index += 2) {
    if ((Edid[Index] == 0) || ((Edid[Index] == 1) && (Edid[Index + 1] == 1))) {
      continue;
    }

    Width = (Edid[Index] + 31u) * 8;
    switch (Edid[Index + 1] >> 6) {
      case 0:
        Height = Width * 10 / 16;
        break;
      case 1:
        Height = Width * 3 / 4;
        break;
      case 2:
        Height = Width * 4 / 5;
        break;
      default:
        Height = Width * 9 / 16;
        break;
    }

    EdlAdd (Limits, Width, Height, 0);
  }

  for (Index = 54; Index < 126; Index += 18) {
    EdlDescriptor (Limits, &Edid[Index]);
  }

  for (Index = EDL_BLOCK; Index + EDL_BLOCK <= Size; Index += EDL_BLOCK) {
    if (Edid[Index] == 0x02) {
      EdlCea (Limits, &Edid[Index], VicMode);
    }
  }
}

/* Half a percent on the clock: 148.35 and 148.5 MHz are the same mode. */
static inline int
EdlFits (const EDID_LIMITS *Limits, unsigned int Width, unsigned int Height, unsigned int Clock)
{
  return ((Limits->Width == 0) || (Width <= Limits->Width)) &&
         ((Limits->Height == 0) || (Height <= Limits->Height)) &&
         ((Limits->Clock == 0) || (Clock <= Limits->Clock + Limits->Clock / 200));
}

#endif
