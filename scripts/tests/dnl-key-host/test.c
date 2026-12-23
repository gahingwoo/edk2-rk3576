/** @file
 *
 *  The Recovery key in the SPL: when it goes to MaskROM, and above all when
 *  it does not.  dnl-key.h comes out of the U-Boot patch.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dnl-key.h"

#define CHECK(e)  do { if (!(e)) { printf ("%s:%d: %s\n", __FILE__, __LINE__, #e); exit (1); } } while (0)

#define RELEASED  4090
#define PRESSED   3

/* A board: time, a key that goes up at UpAt, a converter that may fail. */
static struct {
  unsigned int    Now;
  unsigned int    UpAt;
  unsigned int    FailAt;     // no end of conversion from here on
  unsigned int    HighAt;     // reads high from here on ...
  int             Highs;      // ... so many times
  int             Down;       // what a pressed key reads
  int             Ref;
  int             ClockStands;
  int             Reads, RefReads, LedOn, LedChanges, Says;
  enum dnl_event  Said;
  int             Arg;
} B;

static int
Read (int Channel)
{
  if (Channel == 0) {
    B.RefReads++;
    return B.Ref;
  }

  CHECK (Channel == 1);
  B.Reads++;
  if (B.Now >= B.FailAt) {
    return -1;
  }

  if (B.Highs != 0 && B.Now >= B.HighAt) {
    B.Highs--;
    return RELEASED;
  }

  return B.Now < B.UpAt ? B.Down : RELEASED;
}

static unsigned int Now (void) { return 123456 + B.Now; }
static void Wait (void) { if (!B.ClockStands) B.Now += DNL_POLL_MS; }
static void Led (int On) { B.LedChanges += On != B.LedOn; B.LedOn = On; }
static void Say (enum dnl_event Event, int Arg) { B.Says++; B.Said = Event; B.Arg = Arg; }

static const struct dnl_ops  Ops = { Read, Now, Wait, Led, Say, 0xFFF, 1, 0 };

static void
Board (unsigned int UpAt)
{
  memset (&B, 0, sizeof (B));
  B.UpAt   = UpAt;
  B.FailAt = ~0u;
  B.Down   = PRESSED;
  B.Ref    = 4000;
}

static int
Held (void)
{
  int  Yes = dnl_key_held (&Ops);

  CHECK (B.LedOn == Yes);                 // on in download mode, else off
  CHECK (!Yes || B.Said == DNL_GOING);
  CHECK (B.Now <= 3000);
  return Yes;
}

int
main (void)
{
  int  i, n;

  //
  // Released: one conversion, no wait, nothing said, the LED not touched.
  //
  Board (0);
  CHECK (!Held () && B.Reads == 1 && B.Now == 0 && B.Says == 0 && B.RefReads == 0 && B.LedChanges == 0);

  //
  // No end of conversion: a normal start, at once.
  //
  Board (~0u);
  B.FailAt = 0;
  CHECK (!Held () && B.Reads == 1 && B.Now == 0 && B.Says == 0);

  //
  // Let go before the second is over, at any time.
  //
  for (i = 10; i <= DNL_HOLD_MS; i += 10) {
    Board (i);
    CHECK (!Held () && B.Said == DNL_UP && B.Arg == i - 10);
    CHECK (B.Now == (unsigned int)(i - 10) + DNL_UP_POLLS * DNL_POLL_MS);
  }

  //
  // Held: it goes when the second is over, not later, with the LED blinking
  // on the way.  Longer makes no difference.
  //
  for (i = DNL_HOLD_MS + 10; i < 20000; i += 990) {
    Board (i);
    CHECK (Held () && B.Now == DNL_HOLD_MS && B.Reads == DNL_HOLD_MS / DNL_POLL_MS + 1 && B.RefReads == 1);
    CHECK (B.LedChanges >= 9);
  }

  //
  // Up to 40 ms of a bad contact do not cancel it, 50 ms do.  Seen on a
  // board: held, one reading as if released, still down a second later.
  //
  for (i = 10; i < DNL_HOLD_MS - 100; i += 10) {
    for (n = 1; n < DNL_UP_POLLS; n++) {
      Board (~0u);
      B.HighAt = i;
      B.Highs  = n;
      CHECK (Held () && B.Now == DNL_HOLD_MS);
    }

    Board (~0u);
    B.HighAt = i;
    B.Highs  = DNL_UP_POLLS;
    CHECK (!Held () && B.Said == DNL_UP);

    Board (~0u);
    B.FailAt = i;                         // the converter stops
    CHECK (!Held () && B.Said == DNL_STOPPED);
  }

  //
  // It has to be down when the second is over.
  //
  Board (~0u);
  B.HighAt = DNL_HOLD_MS - 20;
  B.Highs  = DNL_UP_POLLS;
  CHECK (!Held ());

  //
  // The limit is 1/64 of full scale; other keys on a ladder are far above.
  //
  Board (~0u);
  B.Down = 0xFFF / 64;
  CHECK (Held ());
  Board (~0u);
  B.Down = 0xFFF / 64 + 1;
  CHECK (!Held () && B.Reads == 1);

  //
  // A converter that reads 0 V everywhere, or fails on the other channel.
  //
  Board (~0u);
  B.Ref = 0;
  CHECK (!Held () && B.Said == DNL_DOUBT);
  Board (~0u);
  B.Ref = -1;
  CHECK (!Held () && B.Said == DNL_DOUBT);

  //
  // A counter that stands still ends too.
  //
  Board (~0u);
  B.ClockStands = 1;
  CHECK (!Held () && B.Said == DNL_STOPPED && B.Reads <= DNL_POLLS_MAX + 1);

  printf ("dnl-key-host: all passed\n");
  return 0;
}
