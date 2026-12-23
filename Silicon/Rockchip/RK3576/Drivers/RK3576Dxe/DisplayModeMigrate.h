/** @file
 *
 *  What to do with the stored "Display Mode" at each start, as plain C with
 *  no EDK2 header so that scripts/tests/display-mode-host can check it.
 *
 *  Firmware up to 2026-09-18 stored a fixed resolution by itself: 1920x1080
 *  or 2560x1440, the defaults of that time.  The default is the monitor's own
 *  mode now, so such a value must not come back.  It cannot be told from one
 *  that the user chose, and clearing both at every start made the setting
 *  useless.  So it is done once: DisplayModeVersion says that it has been.
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef DISPLAY_MODE_MIGRATE_H_
#define DISPLAY_MODE_MIGRATE_H_

/* Raise it when the default changes and stored modes must go once more. */
#define DISPLAY_MODE_VERSION  1u

typedef struct {
  int             HaveMode;       /* DisplayModePreset is there, in the right size */
  unsigned int    Mode;
  unsigned int    Default;        /* the board's PcdDisplayModePresetDefault */
  int             HaveVersion;    /* DisplayModeVersion is there, in any size */
  int             VersionValid;   /* ... and in the right size */
  unsigned int    Version;
} DISPLAY_MODE_STORED;

typedef struct {
  int    WriteDefault;
  int    WriteVersion;            /* only after the default was written */
} DISPLAY_MODE_ACTION;

static inline DISPLAY_MODE_ACTION
DisplayModeMigrate (
  const DISPLAY_MODE_STORED  *Stored
  )
{
  DISPLAY_MODE_ACTION  Action;
  int                  Done;

  /*
   * A version this firmware does not know, a higher one or one of another
   * size, was written by a later firmware: its migration is done too, and
   * its mark is left as it is.
   */
  Done = Stored->HaveVersion &&
         (!Stored->VersionValid || (Stored->Version >= DISPLAY_MODE_VERSION));

  Action.WriteDefault = !Stored->HaveMode || (!Done && (Stored->Mode != Stored->Default));
  Action.WriteVersion = !Done;
  return Action;
}

#endif
