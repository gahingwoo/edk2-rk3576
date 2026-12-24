/*
 * AcpiHideDevice.h on a compiled table: hide the devices named on the command
 * line, or say that one was not found.  test.py compares the result.
 *
 *   gpu-switch-host <in.aml> <out.aml> <device>...
 *
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define IN
#define OUT
#define STATIC   static
#define CONST    const
#define TRUE     1
#define FALSE    0
typedef uint8_t       UINT8;
typedef uint32_t      UINT32;
typedef char          CHAR8;
typedef unsigned char BOOLEAN;

#include "AcpiHideDevice.h"

int
main (int argc, char **argv)
{
  FILE   *f;
  long   size;
  UINT8  *table;
  int    i, bad = 0;

  if ((argc < 4) || ((f = fopen (argv[1], "rb")) == NULL)) {
    return 2;
  }

  fseek (f, 0, SEEK_END);
  size = ftell (f);
  rewind (f);
  table = malloc (size);         /* exactly: the sanitizer sees a read past it */
  if ((table == NULL) || (fread (table, 1, size, f) != (size_t)size)) {
    return 2;
  }

  fclose (f);
  for (i = 3; i < argc; i++) {
    if (!AcpiHideDevice (table, (UINT32)size, argv[i])) {
      printf ("%s: not found\n", argv[i]);
      bad = 1;
    }
  }

  f = fopen (argv[2], "wb");
  if ((f == NULL) || (fwrite (table, 1, size, f) != (size_t)size) || (fclose (f) != 0)) {
    return 2;
  }

  free (table);
  return bad;
}
