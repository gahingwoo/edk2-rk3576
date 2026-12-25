/** @file
 *
 *  A setting that cannot be written is not a reason to stop.
 *
 *  This code runs before there is a picture.  With a full variable store,
 *  or a variable of the same name with other attributes, a write fails; the
 *  consumers read the PCD, which then gives the build's default, and the
 *  start goes on.
 *
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef SETTING_STORED_H_
#define SETTING_STORED_H_

#include <Library/DebugLib.h>

#define SETTING_STORED(Status) \
  do { \
    if (EFI_ERROR (Status)) { \
      DEBUG ((DEBUG_ERROR, "RK3576Dxe: %a: line %u: a setting was not stored: %r\n", __func__, (UINT32)__LINE__, (Status))); \
    } \
  } while (FALSE)

#endif // SETTING_STORED_H_
