/** @file
 *
 *  GpioLib for a machine without the RK3576's GPIO controllers: only what
 *  TouchKeysDxe calls.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/GpioLib.h>

VOID
GpioPinSetFunction (
  IN UINT8  Group,
  IN UINT8  Pin,
  IN UINT8  Function
  )
{
}
