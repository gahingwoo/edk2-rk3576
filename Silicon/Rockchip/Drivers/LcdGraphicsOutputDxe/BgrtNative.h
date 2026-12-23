/** @file
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef BGRT_NATIVE_H_
#define BGRT_NATIVE_H_

#include <Protocol/GraphicsOutput.h>

/**
  Draw the BGRT's logo in the middle of Gop's picture and make the table name
  that place.  For the moment the rotation comes off for an OS loader: the
  screen has just been blanked, and the table, made at ReadyToBoot, has the
  place in the turned picture.  Nothing without a table, or when the table
  says that the logo is not on the screen.
**/
VOID
BgrtDrawNative (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop
  );

#endif
