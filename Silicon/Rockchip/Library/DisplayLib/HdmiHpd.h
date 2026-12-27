/** @file
 *
 *  Is there an HDMI sink, from a hot-plug line that may bounce, as plain C
 *  with no EDK2 header so that scripts/tests/display-policy-host can check
 *  it.
 *
 *  A cable that is being plugged in, or a monitor that is waking up, raises
 *  the line, drops it and raises it again.  A sink seen once and gone at the
 *  second reading is waited for; if it does not come back, HDMI is treated
 *  as it is when the line never went high: as connected, for capture cards
 *  and switches that do not drive it.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef HDMI_HPD_H_
#define HDMI_HPD_H_

#ifndef HPD_INLINE
#ifdef _MSC_VER
#define HPD_INLINE  static __inline
#else
#define HPD_INLINE  static inline
#endif
#endif

#define HPD_SETTLE_MS  2000u   /* how long a lost sink is waited for */
#define HPD_STABLE_MS  200u    /* a sink's own low pulse is 100 ms or more */
#define HPD_STEP_MS    20u

typedef struct {
  int     (*Level)(void *Context);                  /* the line itself */
  void    (*Wait)(void *Context, unsigned int Ms);
  void    *Context;
} HPD_OPS;

#define HPD_ABSENT    0u
#define HPD_PRESENT   1u
#define HPD_RETURNED  2u   /* it was gone and came back */
#define HPD_ASSUMED   3u   /* not there, treated as connected */

/*
 *   Assumed   the wait in PreInit ended without a sink
 *   Other     another screen is there, a DSI panel or a DisplayPort monitor
 *             on USB-C: HDMI is not needed and not waited for
 */
HPD_INLINE unsigned int
HpdDetect (const HPD_OPS *Ops, int Assumed, int Other)
{
  unsigned int  Ms;
  unsigned int  High;

  if (Ops->Level (Ops->Context)) {
    return HPD_PRESENT;
  }

  if (Assumed) {
    return HPD_ASSUMED;
  }

  if (Other) {
    return HPD_ABSENT;
  }

  High = 0;
  for (Ms = 0; Ms < HPD_SETTLE_MS; Ms += HPD_STEP_MS) {
    Ops->Wait (Ops->Context, HPD_STEP_MS);
    High = Ops->Level (Ops->Context) ? High + HPD_STEP_MS : 0;
    if (High >= HPD_STABLE_MS) {
      return HPD_RETURNED;
    }
  }

  return HPD_ASSUMED;
}

#endif
