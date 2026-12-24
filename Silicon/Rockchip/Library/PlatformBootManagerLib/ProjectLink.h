/** @file
 *
 *  Where this firmware comes from, as the list of systems shows it beside the
 *  logo (OsPicker.c): in two lines of text, and as a QR code for a phone.
 *
 *  The code holds https://github.com/gahingwoo/edk2-rk3576
 *  (version 3, level M).  To make it again for another address:
 *
 *    qrencode -8 -l M -m 0 -t ASCIIi <address>
 *
 *  Two characters are a module, and a blank one is dark.  Here a row is a
 *  number, the leftmost module in its highest bit (PROJECT_QR_SIZE - 1).
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef PROJECT_LINK_H_
#define PROJECT_LINK_H_

#define PROJECT_LINK       L"github.com/gahingwoo/"
#define PROJECT_LINK_MORE  L"edk2-rk3576"
#define PROJECT_QR_SIZE    29

STATIC CONST UINT32  mProjectQr[PROJECT_QR_SIZE] = {
  0x1FD0947F, 0x10565741, 0x175AD25D, 0x174EFB5D, 0x175A165D, 0x10475141,
  0x1FD5557F, 0x0000A700, 0x13F62A97, 0x0B9E26B6, 0x0DDFB034, 0x00894BE9,
  0x1E4A5361, 0x0C8CA07F, 0x16DD7BD5, 0x1B187235, 0x14E07388, 0x1CA8B616,
  0x18542219, 0x1A28624C, 0x1EF3D9FE, 0x00176D18, 0x1FDB6358, 0x105A4B11,
  0x1755F7FA, 0x175EBC81, 0x174D69B7, 0x104E406D, 0x1FD8A350,
};

#endif
