// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Just enough of EDK2 (types, FdtLib names, DebugLib, PrintLib) to build
 * Silicon/Rockchip/RK3576/Drivers/FdtPlatformDxe/FdtPlatformFixups.h on the
 * host against libfdt.
 */
#ifndef EDK2SHIM_H_
#define EDK2SHIM_H_

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <libfdt.h>

typedef uint8_t   UINT8;
typedef uint16_t  UINT16;
typedef uint32_t  UINT32;
typedef int32_t   INT32;
typedef uint64_t  UINT64;
typedef int64_t   INTN;
typedef uint64_t  UINTN;
typedef char      CHAR8;
typedef bool      BOOLEAN;
typedef void      VOID;

#define STATIC    static
#define CONST     const
#define IN
#define OUT
#define OPTIONAL
#define EFIAPI
#define TRUE      true
#define FALSE     false

#define ARRAY_SIZE(a)  (sizeof (a) / sizeof ((a)[0]))
#define MIN(a, b)      (((a) < (b)) ? (a) : (b))
#define MAX(a, b)      (((a) > (b)) ? (a) : (b))

#define DEBUG(x)  do { } while (0)

#define AsciiSPrint  snprintf

#define CpuToFdt32  cpu_to_fdt32
#define Fdt32ToCpu  fdt32_to_cpu

#define FdtCheckHeader                   fdt_check_header
#define FdtTotalSize                     fdt_totalsize
#define FdtOpenInto                      fdt_open_into
#define FdtPack                          fdt_pack
#define FdtStrerror                      fdt_strerror
#define FdtPathOffset                    fdt_path_offset
#define FdtParentOffset                  fdt_parent_offset
#define FdtAddressCells                  fdt_address_cells
#define FdtSizeCells                     fdt_size_cells
#define FdtNodeOffsetByCompatible        fdt_node_offset_by_compatible
#define FdtNodeOffsetByPhandle           fdt_node_offset_by_phandle
#define FdtGetPhandle                    fdt_get_phandle
#define FdtGetProp                       fdt_getprop
#define FdtSetProp                       fdt_setprop
#define FdtSetPropString                 fdt_setprop_string
#define FdtSetPropEmpty                  fdt_setprop_empty
#define FdtDelProp                       fdt_delprop
#define FdtSubnodeOffset                 fdt_subnode_offset
#define FdtAddSubnode                    fdt_add_subnode
#define FdtNextNode                      fdt_next_node
#define FdtFirstSubnode                  fdt_first_subnode
#define FdtNextSubnode                   fdt_next_subnode
#define FdtGetNumberOfReserveMapEntries  fdt_num_mem_rsv

static inline INTN FdtGetReserveMapEntry(const void *fdt, INTN n, UINT64 *addr, UINT64 *size)
{
    return fdt_get_mem_rsv(fdt, (int)n, addr, size);
}

#endif
