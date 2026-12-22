/** @file
 *
 *  The device tree fix-ups of FdtPlatformDxe, without any UEFI service.
 *
 *  They are applied to three kinds of tree: the firmware's own, an override
 *  loaded from the boot partition, and any tree an OS loader hands to
 *  EFI_DT_FIXUP_PROTOCOL (stubble on Ubuntu 25.10+ and systemd-stub swap in
 *  the distribution's mainline DTB and then call it).  Everything the
 *  firmware knows about the running system (GOP mode, DSI panel state,
 *  settings) comes in through FDT_PLATFORM_FIXUP_CONFIG, so this file also
 *  builds on the host: scripts/tests/dtfixup-host.
 *
 *  Every fix-up looks its node up again after each write (a property that
 *  changes size moves every node behind it), finds a node by its mainline
 *  path first and by compatible and unit address second, and can run any
 *  number of times on the same tree with the same result.
 *
 *  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef FDT_PLATFORM_FIXUPS_H_
#define FDT_PLATFORM_FIXUPS_H_

#include <dt-bindings/clock/rockchip,rk3576-cru.h>
#include <dt-bindings/power/rockchip,rk3576-power.h>

// Expand and stringize
#define FDT_FIXUP_XS(x)  FDT_FIXUP_S(x)
#define FDT_FIXUP_S(x)   #x

//
// EFI_DT_FIXUP_PROTOCOL, as U-Boot and the EBBR define it.
//
#define FDT_FIXUP_APPLY_FIXUPS    0x00000001
#define FDT_FIXUP_RESERVE_MEMORY  0x00000002
#define FDT_FIXUP_INSTALL_TABLE   0x00000004
#define FDT_FIXUP_ALL             (FDT_FIXUP_APPLY_FIXUPS | FDT_FIXUP_RESERVE_MEMORY | FDT_FIXUP_INSTALL_TABLE)

//
// Room the fix-ups may need on top of the tree they get: twelve clock
// keep-alive nodes, a simple-framebuffer node, bootargs and a few status
// strings come to about 3 KB.  U-Boot asks for 12 KB.
//
#define FDT_FIXUP_HEADROOM  0x4000

typedef struct {
  BOOLEAN    ForceGop;            // PcdFdtForceGop
  BOOLEAN    UsbAVbusAlwaysOn;    // PcdFdtUsbAVbusAlwaysOn
  //
  // The picture the firmware left running.  Width and Height are the scan
  // as an OS sees it (already swapped for a rotated GOP), Stride in bytes.
  //
  BOOLEAN    HaveFramebuffer;
  UINT64     FramebufferBase;
  UINT32     FramebufferWidth;
  UINT32     FramebufferHeight;
  UINT32     FramebufferStride;
  //
  // A board with a MIPI DSI panel protocol.  Attached is the panel's
  // Detect result, BacklightPercent the level the firmware lit it with
  // (0: not lit), DefaultBrightness PcdDisplayBrightness.
  //
  BOOLEAN    HaveDsiPanel;
  BOOLEAN    DsiAttached;
  UINT32     DsiBacklightPercent;
  UINT32     DefaultBrightness;
} FDT_PLATFORM_FIXUP_CONFIG;

#define FDT_FIXUP_NO_REG  ((UINT64)-1)

/**
  The first address in a node's reg, or FDT_FIXUP_NO_REG.
**/
STATIC
UINT64
FdtFixupRegAddress (
  IN CONST VOID  *Fdt,
  IN INT32       Node
  )
{
  CONST UINT32  *Cells;
  INT32         Length;
  INT32         Parent;
  INT32         AddressCells;

  Cells = FdtGetProp (Fdt, Node, "reg", &Length);
  if (Cells == NULL) {
    return FDT_FIXUP_NO_REG;
  }

  Parent       = FdtParentOffset (Fdt, Node);
  AddressCells = (Parent >= 0) ? FdtAddressCells (Fdt, Parent) : 2;
  if ((AddressCells == 1) && (Length >= (INT32)sizeof (UINT32))) {
    return Fdt32ToCpu (Cells[0]);
  }

  if ((AddressCells == 2) && (Length >= 2 * (INT32)sizeof (UINT32))) {
    return ((UINT64)Fdt32ToCpu (Cells[0]) << 32) | Fdt32ToCpu (Cells[1]);
  }

  return FDT_FIXUP_NO_REG;
}

/**
  A node by its mainline path, or else the first node with Compatible
  whose reg starts at Address (any address with FDT_FIXUP_NO_REG).

  A distribution's tree may have been built from a vendor or an older
  kernel source with other node names; the compatible and the address of a
  block do not change.
**/
STATIC
INT32
FdtFixupFindNode (
  IN CONST VOID   *Fdt,
  IN CONST CHAR8  *Path,
  IN CONST CHAR8  *Compatible  OPTIONAL,
  IN UINT64       Address
  )
{
  INT32  Node;

  Node = FdtPathOffset (Fdt, Path);
  if ((Node >= 0) || (Compatible == NULL)) {
    return Node;
  }

  for (Node = FdtNodeOffsetByCompatible (Fdt, -1, Compatible);
       Node >= 0;
       Node = FdtNodeOffsetByCompatible (Fdt, Node, Compatible))
  {
    if ((Address == FDT_FIXUP_NO_REG) || (FdtFixupRegAddress (Fdt, Node) == Address)) {
      return Node;
    }
  }

  return -FDT_ERR_NOTFOUND;
}

STATIC
INT32
FdtFixupSetStatus (
  IN VOID     *Fdt,
  IN INT32    Node,
  IN BOOLEAN  Enable
  )
{
  return FdtSetPropString (Fdt, Node, "status", Enable ? "okay" : "disabled");
}

typedef struct {
  CONST CHAR8    *Path;
  CONST CHAR8    *Compatible;
  UINT64         Address;
} FDT_FIXUP_NODE_REF;

/**
  Set a node's status; a tree without the node is left as it is.
**/
STATIC
VOID
FdtFixupEnableRef (
  IN VOID                      *Fdt,
  IN CONST FDT_FIXUP_NODE_REF  *Ref,
  IN BOOLEAN                   Enable
  )
{
  INT32  Node;
  INT32  Ret;

  Node = FdtFixupFindNode (Fdt, Ref->Path, Ref->Compatible, Ref->Address);
  if (Node < 0) {
    DEBUG ((DEBUG_INFO, "FdtPlatform: no %a in this tree\n", Ref->Path));
    return;
  }

  Ret = FdtFixupSetStatus (Fdt, Node, Enable);
  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: %a status: %a\n", Ref->Path, FdtStrerror (Ret)));
  }
}

/**
  PD_VOP: by path, or else the descendant of the RK3576 power controller
  whose reg is RK3576_PD_VOP.
**/
STATIC
INT32
FdtFixupFindPdVop (
  IN CONST VOID  *Fdt
  )
{
  INT32         Pmu;
  INT32         Node;
  INT32         Depth;
  CONST UINT32  *Cells;
  INT32         Length;

  Node = FdtPathOffset (
           Fdt,
           "/soc/power-management@27380000/power-controller/power-domain@" FDT_FIXUP_XS (RK3576_PD_VOP)
           );
  if (Node >= 0) {
    return Node;
  }

  Pmu = FdtNodeOffsetByCompatible (Fdt, -1, "rockchip,rk3576-power-controller");
  if (Pmu < 0) {
    return Pmu;
  }

  Depth = 0;
  for (Node = FdtNextNode (Fdt, Pmu, &Depth); (Node >= 0) && (Depth > 0); Node = FdtNextNode (Fdt, Node, &Depth)) {
    Cells = FdtGetProp (Fdt, Node, "reg", &Length);
    if ((Cells != NULL) && (Length == sizeof (UINT32)) && (Fdt32ToCpu (Cells[0]) == RK3576_PD_VOP)) {
      return Node;
    }
  }

  return -FDT_ERR_NOTFOUND;
}

//
// The clocks of the picture the firmware leaves running in force-GOP mode.
//
STATIC CONST UINT32  mForceGopCruClocks[] = {
  ACLK_VOP,
  HCLK_VOP,
  DCLK_VP0,
  DCLK_VP1,
  DCLK_VP2,
  PCLK_VOP_ROOT,
  //
  // A MIPI DSI screen the firmware lit: the DSI host, its D-PHY and the
  // PWM behind the backlight.  The mainline device tree has the first two
  // disabled and no node at all for the third, so nothing else holds
  // their clocks, and "clk: Disabling unused clocks" took the picture
  // away and left the backlight on.  Their power domain, PD_VO0, is a
  // child of PD_VOP and goes unmanaged with it.
  //
  PCLK_DSIHOST0,
  CLK_DSIHOST0,
  PCLK_MIPI_DCPHY,
  CLK_PHY_REF_SRC,
  CLK_PWM2,
  PCLK_PWM2,
};

/**
  Let Linux reuse the GOP framebuffer (force GOP).

  1) Disable the VOP and everything that would reset it.
  2) Disable the PD_VOP power-domain node, so rockchip-pm-domain does not
     register it or its children (PD_USB, PD_VO0) with genpd, and
     "PM: genpd: Disabling unused power domains" cannot power them off.
     PD_USB being a child of PD_VOP is also why FdtFixupUsbDrd0 drops the
     DWC3 power-domains reference.
  3) Add "regulator-fixed-clock" nodes that only hold the clocks the
     picture needs, so "clk: Disabling unused clocks" leaves them on.
     FdtFixupSimpleFramebuffer lists the same clocks in the framebuffer
     node, which is what holds them on recent kernels.
**/
STATIC
VOID
FdtFixupVopDevices (
  IN VOID                             *Fdt,
  IN CONST FDT_PLATFORM_FIXUP_CONFIG  *Config
  )
{
  STATIC CONST FDT_FIXUP_NODE_REF  VopNodesToDisable[] = {
    { "/soc/vop@27d00000",      "rockchip,rk3576-vop",         0x27d00000         },
    { "/soc/iommu@27d07e00",    "rockchip,rk3576-iommu",       0x27d07e00         },
    { "/soc/hdmi@27da0000",     "rockchip,rk3576-dw-hdmi-qp",  0x27da0000         },
    // Samsung HDPTX PHY: disable to prevent a probe hang.
    { "/soc/hdmiphy@2b000000",  "rockchip,rk3576-hdptx-phy",   0x2b000000         },
    { "/display-subsystem",     "rockchip,display-subsystem",  FDT_FIXUP_NO_REG   },
    //
    // HDMI audio: its codec is the HDMI controller disabled above, so the
    // card can never bind, and SAI6 sits in PD_VO0 under PD_VOP; on the
    // TaishanPi 3M it failed its probe with -ETIMEDOUT.  The firmware's
    // HDMI audio preset is for Windows only.
    //
    { "/hdmi-sound",            NULL,                          FDT_FIXUP_NO_REG   },
    { "/soc/sai@27d50000",      "rockchip,rk3576-sai",         0x27d50000         },
  };


  UINTN   Index;
  INT32   Root;
  INT32   Node;
  INT32   Ret;
  UINT32  CruPhandle;
  UINT32  ClockPair[2];
  CHAR8   NodeName[34];

  if (!Config->ForceGop) {
    return;
  }

  DEBUG ((DEBUG_INFO, "FdtPlatform: Fixing up VOP devices (force GOP)\n"));

  for (Index = 0; Index < ARRAY_SIZE (VopNodesToDisable); Index++) {
    FdtFixupEnableRef (Fdt, &VopNodesToDisable[Index], FALSE);
  }

  Node = FdtFixupFindPdVop (Fdt);
  if (Node >= 0) {
    Ret = FdtFixupSetStatus (Fdt, Node, FALSE);
    if (Ret < 0) {
      DEBUG ((DEBUG_ERROR, "FdtPlatform: PD_VOP status: %a\n", FdtStrerror (Ret)));
    }
  } else {
    DEBUG ((DEBUG_WARN, "FdtPlatform: no PD_VOP power-domain node in this tree\n"));
  }

  Node = FdtFixupFindNode (Fdt, "/soc/clock-controller@27200000", "rockchip,rk3576-cru", 0x27200000);
  if (Node < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: Couldn't locate CRU node. Ret=%a\n", FdtStrerror (Node)));
    return;
  }

  CruPhandle = FdtGetPhandle (Fdt, Node);
  if ((CruPhandle == 0) || (CruPhandle == (UINT32)-1)) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: Failed to get CRU phandle.\n"));
    return;
  }

  for (Index = 0; Index < ARRAY_SIZE (mForceGopCruClocks); Index++) {
    AsciiSPrint (NodeName, sizeof (NodeName), "clk-cru-%d-keep-alive-reg", mForceGopCruClocks[Index]);

    Root = FdtPathOffset (Fdt, "/");
    if (Root < 0) {
      DEBUG ((DEBUG_ERROR, "FdtPlatform: Couldn't locate FDT root. Ret=%a\n", FdtStrerror (Root)));
      return;
    }

    // A second run finds the node the first one added, and rewrites it.
    Node = FdtSubnodeOffset (Fdt, Root, NodeName);
    if (Node < 0) {
      Node = FdtAddSubnode (Fdt, Root, NodeName);
    }

    if (Node < 0) {
      DEBUG ((DEBUG_ERROR, "FdtPlatform: Couldn't create FDT node '%a'. Ret=%a\n", NodeName, FdtStrerror (Node)));
      return;
    }

    ClockPair[0] = CpuToFdt32 (CruPhandle);
    ClockPair[1] = CpuToFdt32 (mForceGopCruClocks[Index]);

    Ret = FdtSetPropString (Fdt, Node, "compatible", "regulator-fixed-clock");
    if (Ret >= 0) {
      Ret = FdtSetPropString (Fdt, Node, "regulator-name", NodeName);
    }

    if (Ret >= 0) {
      Ret = FdtSetPropEmpty (Fdt, Node, "regulator-always-on");
    }

    if (Ret >= 0) {
      Ret = FdtSetProp (Fdt, Node, "clocks", ClockPair, sizeof (ClockPair));
    }

    if (Ret < 0) {
      DEBUG ((DEBUG_ERROR, "FdtPlatform: '%a' properties: %a\n", NodeName, FdtStrerror (Ret)));
      return;
    }
  }
}

/**
  The UFS host controller (ufshc @ 0x2A2D0000) shares PD_USB with DWC3
  DRD0.  ufshcd-rockchip fails to probe on these boards (no UFS storage is
  fitted) and its deferred probe timeout leaves PD_USB in an indeterminate
  state.  Disable the node so PD_USB is owned by DWC3 alone.
**/
STATIC
VOID
FdtFixupUfsDevices (
  IN VOID  *Fdt
  )
{
  STATIC CONST FDT_FIXUP_NODE_REF  Ufs = { "/soc/ufshc@2a2d0000", "rockchip,rk3576-ufshc", 0x2a2d0000 };

  DEBUG ((DEBUG_INFO, "FdtPlatform: Disabling UFS host controller (no UFS storage)\n"));
  FdtFixupEnableRef (Fdt, &Ufs, FALSE);
}

/**
  UEFI owns the SPI NOR flash controller (sfc0 @ 0x2A340000) through
  NorFlashDxe for the variable store.  The kernel's spi_rockchip_sfc
  probing the same block caused an asynchronous SError.
**/
STATIC
VOID
FdtFixupNorFlashDevices (
  IN VOID  *Fdt
  )
{
  STATIC CONST FDT_FIXUP_NODE_REF  Sfc = { "/soc/spi@2a340000", "rockchip,sfc", 0x2a340000 };

  DEBUG ((DEBUG_INFO, "FdtPlatform: Disabling SFC NOR flash node (UEFI-owned)\n"));
  FdtFixupEnableRef (Fdt, &Sfc, FALSE);
}

/**
  Remove power-domains from usb@23000000, but only in force-GOP mode.

  PD_USB is a hardware child of PD_VOP.  In force-GOP mode the VOP, HDMI and
  PD_VOP nodes are all disabled, so nothing claims PD_VOP, genpd powers it
  off, and the hardware cuts the whole subtree.  DWC3's genpd reference
  cannot help there: it names a domain whose DT node is disabled.  Dropping
  it leaves the kernel treating DWC3 as always powered, which UEFI has left
  it.

  Outside force-GOP mode that reference is the only thing keeping PD_VOP up
  until rockchipdrm loads from udev, well after genpd_power_off_unused().
  Removing it there cost the board its root filesystem: PD_VOP went down at
  1.66 s, DWC3 hit dead MMIO, and the abort killed the deferred-probe worker,
  taking NVMe with it.

  The USBDP PHY needs nothing: the kernel's LCPLL lock check may time out
  once after UEFI used the PHY and the driver retries.
**/
STATIC
VOID
FdtFixupUsbDrd0 (
  IN VOID                             *Fdt,
  IN CONST FDT_PLATFORM_FIXUP_CONFIG  *Config
  )
{
  INT32  Node;
  INT32  Ret;

  if (!Config->ForceGop) {
    return;
  }

  Node = FdtFixupFindNode (Fdt, "/soc/usb@23000000", "rockchip,rk3576-dwc3", 0x23000000);
  if (Node < 0) {
    return;
  }

  Ret = FdtDelProp (Fdt, Node, "power-domains");
  if ((Ret < 0) && (Ret != -FDT_ERR_NOTFOUND)) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: Failed to remove usb@23000000 power-domains: %a\n", FdtStrerror (Ret)));
  } else {
    DEBUG ((DEBUG_INFO, "FdtPlatform: Removed power-domains from usb@23000000\n"));
  }
}

/**
  Keep the USB-A ports powered under the OS.

  The mainline TaishanPi 3M tree names its two USB-A VBUS regulators only
  from usb-a-connector nodes, and no driver enables a connector's supply
  behind a hub, so Linux switched them off and lost the USB stick it was
  booting from.  The firmware's own tree carries regulator-always-on; a
  tree loaded from elsewhere may not.
**/
STATIC
VOID
FdtFixupUsbAVbus (
  IN VOID                             *Fdt,
  IN CONST FDT_PLATFORM_FIXUP_CONFIG  *Config
  )
{
  STATIC CONST CHAR8  *Regulators[] = {
    "/regulator-vcc-5v0-usb2-host",
    "/regulator-vcc-5v0-usb3-host",
  };

  UINTN  Index;
  INT32  Node;
  INT32  Ret;

  if (!Config->UsbAVbusAlwaysOn) {
    return;
  }

  for (Index = 0; Index < ARRAY_SIZE (Regulators); Index++) {
    Node = FdtPathOffset (Fdt, Regulators[Index]);
    if (Node < 0) {
      DEBUG ((DEBUG_WARN, "FdtPlatform: no %a in this tree, USB-A VBUS left as it is\n", Regulators[Index]));
      continue;
    }

    Ret = FdtSetPropEmpty (Fdt, Node, "regulator-always-on");
    if (Ret >= 0) {
      Node = FdtPathOffset (Fdt, Regulators[Index]);
      Ret  = FdtSetPropEmpty (Fdt, Node, "regulator-boot-on");
    }

    if (Ret < 0) {
      DEBUG ((DEBUG_ERROR, "FdtPlatform: %a always-on: %a\n", Regulators[Index], FdtStrerror (Ret)));
    }
  }
}

/**
  A /chosen node, and a default bootargs if it has none.

  A loader that passes a command line (GRUB, systemd-boot, efistub) makes
  Linux ignore /chosen/bootargs.  A kernel started with none (from the UEFI
  shell, some installers) would otherwise have no console at all.
**/
STATIC
VOID
FdtFixupChosen (
  IN VOID  *Fdt
  )
{
  STATIC CONST CHAR8  DefaultBootArgs[] =
    "earlycon=uart8250,mmio32,0x2ad40000 console=ttyS0,1500000n8 console=tty1";

  INT32       Chosen;
  INT32       Ret;
  CONST VOID  *Existing;
  INT32       Len;

  Chosen = FdtPathOffset (Fdt, "/chosen");
  if (Chosen < 0) {
    Chosen = FdtAddSubnode (Fdt, 0, "chosen");
    if (Chosen < 0) {
      DEBUG ((DEBUG_ERROR, "FdtPlatform: Failed to add /chosen. Ret=%a\n", FdtStrerror (Chosen)));
      return;
    }
  }

  Existing = FdtGetProp (Fdt, Chosen, "bootargs", &Len);
  if ((Existing != NULL) && (Len > 1)) {
    return;
  }

  Ret = FdtSetPropString (Fdt, Chosen, "bootargs", DefaultBootArgs);
  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: Failed to set default bootargs. Ret=%a\n", FdtStrerror (Ret)));
  }
}

/**
  List the force-GOP clocks in the "clocks" property of Node.

  @retval 0         The property is set.
  @retval negative  A libfdt error; Node is unchanged.
**/
STATIC
INT32
FdtSetForceGopClocks (
  IN VOID   *Fdt,
  IN INT32  Node
  )
{
  UINT32  Cells[2 * ARRAY_SIZE (mForceGopCruClocks)];
  UINT32  CruPhandle;
  INT32   Cru;
  UINTN   Index;

  Cru = FdtFixupFindNode (Fdt, "/soc/clock-controller@27200000", "rockchip,rk3576-cru", 0x27200000);
  if (Cru < 0) {
    return Cru;
  }

  CruPhandle = FdtGetPhandle (Fdt, Cru);
  if ((CruPhandle == 0) || (CruPhandle == (UINT32)-1)) {
    return -FDT_ERR_NOTFOUND;
  }

  for (Index = 0; Index < ARRAY_SIZE (mForceGopCruClocks); Index++) {
    Cells[2 * Index]     = CpuToFdt32 (CruPhandle);
    Cells[2 * Index + 1] = CpuToFdt32 (mForceGopCruClocks[Index]);
  }

  return FdtSetProp (Fdt, Node, "clocks", Cells, sizeof (Cells));
}

/**
  In force-GOP mode, describe the picture the firmware left running as a
  "simple-framebuffer" node under /chosen.

  A kernel finds the same framebuffer through the EFI GOP, but only one that
  was built with efifb or with SYSFB_SIMPLEFB draws on it; Armbian's is built
  with neither and showed nothing but the boot loader's last frame.  The
  device tree node binds simplefb or simpledrm directly.
**/
STATIC
VOID
FdtFixupSimpleFramebuffer (
  IN VOID                             *Fdt,
  IN CONST FDT_PLATFORM_FIXUP_CONFIG  *Config
  )
{
  UINT64  Size;
  UINT32  Cells[4];
  UINT32  Value;
  CHAR8   Name[40];
  INT32   Chosen;
  INT32   Node;
  INT32   Ret;

  if (!Config->ForceGop || !Config->HaveFramebuffer || (Config->FramebufferBase == 0)) {
    return;
  }

  Chosen = FdtPathOffset (Fdt, "/chosen");
  if (Chosen < 0) {
    return;
  }

  AsciiSPrint (Name, sizeof (Name), "framebuffer@%lx", Config->FramebufferBase);
  if (FdtSubnodeOffset (Fdt, Chosen, Name) >= 0) {
    return;
  }

  //
  // The node has a reg, so /chosen needs the cells and a ranges to make it
  // an address in the root's space.  The root of every RK3576 tree is 2/2.
  //
  Value = CpuToFdt32 (2);
  Ret   = FdtSetProp (Fdt, Chosen, "#address-cells", &Value, sizeof (Value));
  if (Ret >= 0) {
    Chosen = FdtPathOffset (Fdt, "/chosen");
    Ret    = FdtSetProp (Fdt, Chosen, "#size-cells", &Value, sizeof (Value));
  }

  if (Ret >= 0) {
    Chosen = FdtPathOffset (Fdt, "/chosen");
    Ret    = FdtSetPropEmpty (Fdt, Chosen, "ranges");
  }

  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: simple-framebuffer: /chosen cells: %a\n", FdtStrerror (Ret)));
    return;
  }

  Chosen = FdtPathOffset (Fdt, "/chosen");
  Node   = FdtAddSubnode (Fdt, Chosen, Name);
  if (Node < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: simple-framebuffer: add node: %a\n", FdtStrerror (Node)));
    return;
  }

  Size     = (UINT64)Config->FramebufferStride * Config->FramebufferHeight;
  Cells[0] = CpuToFdt32 ((UINT32)(Config->FramebufferBase >> 32));
  Cells[1] = CpuToFdt32 ((UINT32)Config->FramebufferBase);
  Cells[2] = CpuToFdt32 ((UINT32)(Size >> 32));
  Cells[3] = CpuToFdt32 ((UINT32)Size);

  // Byte order in memory is B, G, R, X: a little-endian XRGB8888.
  Ret = FdtSetPropString (Fdt, Node, "compatible", "simple-framebuffer");
  if (Ret >= 0) {
    Ret = FdtSetProp (Fdt, Node, "reg", Cells, sizeof (Cells));
  }

  if (Ret >= 0) {
    Value = CpuToFdt32 (Config->FramebufferWidth);
    Ret   = FdtSetProp (Fdt, Node, "width", &Value, sizeof (Value));
  }

  if (Ret >= 0) {
    Value = CpuToFdt32 (Config->FramebufferHeight);
    Ret   = FdtSetProp (Fdt, Node, "height", &Value, sizeof (Value));
  }

  if (Ret >= 0) {
    Value = CpuToFdt32 (Config->FramebufferStride);
    Ret   = FdtSetProp (Fdt, Node, "stride", &Value, sizeof (Value));
  }

  if (Ret >= 0) {
    Ret = FdtSetPropString (Fdt, Node, "format", "x8r8g8b8");
  }

  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: simple-framebuffer: properties: %a\n", FdtStrerror (Ret)));
    return;
  }

  //
  // The clocks of the picture, as the simple-framebuffer binding provides
  // for.  simplefb and simpledrm enable every clock listed here and keep it
  // on while they drive the framebuffer, and they are built in, so they
  // hold the clocks before "clk: Disabling unused clocks".  The
  // regulator-fixed-clock nodes of FdtFixupVopDevices are not enough on
  // their own: on the TaishanPi 1M (RK3566, the same scheme) a Debian 13
  // kernel, 6.12, still turned off the VOP and DSI clocks, and the picture
  // shifted sideways and changed colour, until the clocks were listed here.
  //
  // No power-domains: the PD_VOP node is disabled in this mode, so a
  // reference to it could never be satisfied and would only hold simplefb
  // back.
  //
  Ret = FdtSetForceGopClocks (Fdt, Node);
  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: simple-framebuffer: clocks: %a\n", FdtStrerror (Ret)));
  }

  DEBUG ((
    DEBUG_INFO,
    "FdtPlatform: simple-framebuffer %ux%u stride %u at 0x%lx\n",
    Config->FramebufferWidth,
    Config->FramebufferHeight,
    Config->FramebufferStride,
    Config->FramebufferBase
    ));
}

/**
  The DSI host that has a panel@0 child, or a negative libfdt error.
**/
STATIC
INT32
FdtFindDsiWithPanel (
  IN  CONST VOID  *Fdt,
  OUT INT32       *PanelNode
  )
{
  INT32  Dsi;

  for (Dsi = FdtNodeOffsetByCompatible (Fdt, -1, "rockchip,rk3576-mipi-dsi2");
       Dsi >= 0;
       Dsi = FdtNodeOffsetByCompatible (Fdt, Dsi, "rockchip,rk3576-mipi-dsi2"))
  {
    *PanelNode = FdtSubnodeOffset (Fdt, Dsi, "panel@0");
    if (*PanelNode >= 0) {
      return Dsi;
    }
  }

  return -FDT_ERR_NOTFOUND;
}

/**
  The first phandle in a property, or 0.
**/
STATIC
UINT32
FdtGetFirstPhandle (
  IN CONST VOID   *Fdt,
  IN INT32        Node,
  IN CONST CHAR8  *Property
  )
{
  CONST UINT32  *Cells;
  INT32         Length;

  Cells = FdtGetProp (Fdt, Node, Property, &Length);
  if ((Cells == NULL) || (Length < (INT32)sizeof (UINT32))) {
    return 0;
  }

  return Fdt32ToCpu (Cells[0]);
}

STATIC
INT32
FdtSetPhandleStatus (
  IN VOID     *Fdt,
  IN UINT32   Phandle,
  IN BOOLEAN  Enable
  )
{
  INT32  Node;

  Node = FdtNodeOffsetByPhandle (Fdt, Phandle);
  if (Node < 0) {
    return Node;
  }

  return FdtFixupSetStatus (Fdt, Node, Enable);
}

/**
  The MIPI DSI screen, if the board has one and the tree describes it.

  The board's device tree describes the panel under the DSI host
  (panel@0) and its backlight, written disabled, because whether the screen
  is there is only known once the firmware has asked it (the board's
  ROCKCHIP_DSI_PANEL_PROTOCOL Detect).

  - The backlight and its PWM channel: on when the screen is attached and
    either the firmware lit it (the OS keeps that picture) or the OS will
    drive the screen natively.  With force GOP on and the screen not lit
    (HDMI was the screen), a backlight with nothing behind it stays off.
    Its default-brightness-level becomes the level the firmware used, so
    pwm-backlight starts where the firmware left it.
  - The DSI host and its D-PHY: on only when the screen is attached and
    force GOP is off.  With force GOP on, the OS shows the firmware's
    framebuffer and FdtFixupVopDevices has disabled the VOP under it; a
    panel driver probing would reset the panel.
**/
STATIC
VOID
FdtFixupDsiPanel (
  IN VOID                             *Fdt,
  IN CONST FDT_PLATFORM_FIXUP_CONFIG  *Config
  )
{
  BOOLEAN       Attached;
  BOOLEAN       Native;
  BOOLEAN       Backlight;
  INT32         Dsi;
  INT32         PanelNode;
  INT32         Node;
  UINT32        PhyPhandle;
  UINT32        BacklightPhandle;
  UINT32        PwmPhandle;
  CONST UINT32  *Cells;
  INT32         Length;
  UINT32        Percent;
  UINT32        Min;
  UINT32        Max;
  UINT32        Steps;
  UINT32        Target;
  UINT32        Level;
  INT32         Ret;

  if (!Config->HaveDsiPanel) {
    return;
  }

  Dsi = FdtFindDsiWithPanel (Fdt, &PanelNode);
  if (Dsi < 0) {
    DEBUG ((DEBUG_INFO, "FdtPlatform: DSI panel: none described in this tree\n"));
    return;
  }

  PhyPhandle       = FdtGetFirstPhandle (Fdt, Dsi, "phys");
  BacklightPhandle = FdtGetFirstPhandle (Fdt, PanelNode, "backlight");
  PwmPhandle       = 0;
  if (BacklightPhandle != 0) {
    Node = FdtNodeOffsetByPhandle (Fdt, BacklightPhandle);
    if (Node >= 0) {
      PwmPhandle = FdtGetFirstPhandle (Fdt, Node, "pwms");
    }
  }

  Attached  = Config->DsiAttached;
  Native    = !Config->ForceGop;
  Backlight = Attached && (Native || (Config->DsiBacklightPercent != 0));

  Ret = FdtFixupSetStatus (Fdt, Dsi, Attached && Native);
  if ((Ret >= 0) && (PhyPhandle != 0)) {
    Ret = FdtSetPhandleStatus (Fdt, PhyPhandle, Attached && Native);
  }

  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: DSI panel: DSI host status: %a\n", FdtStrerror (Ret)));
  }

  if (BacklightPhandle == 0) {
    DEBUG ((DEBUG_INFO, "FdtPlatform: DSI panel: attached=%u native=%u, no backlight\n", Attached, Native));
    return;
  }

  Ret = FdtSetPhandleStatus (Fdt, BacklightPhandle, Backlight);
  if ((Ret >= 0) && (PwmPhandle != 0)) {
    Ret = FdtSetPhandleStatus (Fdt, PwmPhandle, Backlight);
  }

  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: DSI panel: backlight status: %a\n", FdtStrerror (Ret)));
    return;
  }

  //
  // Start at the firmware's level.  Only the two-entry interpolated form,
  // brightness-levels = <min max> with num-interpolated-steps = <n>, is
  // understood: level i is min + i * (max - min) / n, out of max.  Any
  // other table keeps its default.
  //
  Percent = Config->DsiBacklightPercent;
  if (Percent == 0) {
    Percent = Config->DefaultBrightness;
  }

  Percent = MIN (MAX (Percent, 1), 100);

  Node = FdtNodeOffsetByPhandle (Fdt, BacklightPhandle);
  if (Node < 0) {
    return;
  }

  Cells = FdtGetProp (Fdt, Node, "brightness-levels", &Length);
  if ((Cells == NULL) || (Length != 2 * sizeof (UINT32))) {
    return;
  }

  Min   = Fdt32ToCpu (Cells[0]);
  Max   = Fdt32ToCpu (Cells[1]);
  Cells = FdtGetProp (Fdt, Node, "num-interpolated-steps", &Length);
  if ((Cells == NULL) || (Length != sizeof (UINT32)) || (Max <= Min)) {
    return;
  }

  Steps  = Fdt32ToCpu (Cells[0]);
  Target = (Max * Percent + 50) / 100;
  if (Target <= Min) {
    Level = 0;
  } else {
    Level = MIN (((Target - Min) * Steps + (Max - Min) / 2) / (Max - Min), Steps);
  }

  DEBUG ((
    DEBUG_INFO,
    "FdtPlatform: DSI panel: attached=%u native=%u, backlight %a at %u%% (level %u of %u)\n",
    Attached,
    Native,
    Backlight ? "on" : "off",
    Percent,
    Level,
    Steps
    ));

  Level = CpuToFdt32 (Level);
  Ret   = FdtSetProp (Fdt, Node, "default-brightness-level", &Level, sizeof (Level));
  if (Ret < 0) {
    DEBUG ((DEBUG_ERROR, "FdtPlatform: DSI panel: default-brightness-level: %a\n", FdtStrerror (Ret)));
  }
}

//
// Not ported from RK3588: FdtFixupComboPhyDevices, FdtFixupPcie3Devices and
// FdtFixupPcieResources.
//
// On RK3588 the firmware moves the PCIe windows and bus numbers away from
// the ones in the mainline DTS, so the DT has to be rewritten to match, and
// the combo PHY users are switched on and off from the setup menu.  Neither
// applies here:
//
//  - Rk3576Pcie.h uses the same I/O, MEM32 and MEM64 windows and the same
//    bus ranges (0x00-0x0f, 0x20-0x2f) as mainline rk3576.dtsi.  There is
//    nothing to sync, and RK3576 has no msi-map or iommu-map to renumber.
//  - The node status a board needs is already in its DTS (CM5-IO and
//    ROCK 4D: pcie0 on, SATA off; TaishanPi 3M: sata0 on, pcie0 off).  The
//    firmware has one combo PHY default for all three boards (PHY0 PCIe), so
//    applying it would have disabled the TaishanPi 3M's sata0 and enabled a
//    pcie0 with no reset GPIO or supply.
//
// If Rk3576Pcie.h ever stops matching rk3576.dtsi, the PCIe ranges fixup has
// to come back, with /soc/ paths.
//
// Memory: no fix-up either.  Linux booted through UEFI takes memory from
// the EFI memory map, and the EFI stub deletes every /memory node.
//

/**
  The fix-ups that need nothing but the settings.  The firmware applies
  them to its own tree when it installs it.
**/
STATIC
VOID
FdtPlatformApplyStaticFixups (
  IN VOID                             *Fdt,
  IN CONST FDT_PLATFORM_FIXUP_CONFIG  *Config
  )
{
  FdtFixupVopDevices (Fdt, Config);
  FdtFixupNorFlashDevices (Fdt);
  FdtFixupUfsDevices (Fdt);
  FdtFixupUsbDrd0 (Fdt, Config);
  FdtFixupUsbAVbus (Fdt, Config);
  FdtFixupChosen (Fdt);
  FdtFixupSimpleFramebuffer (Fdt, Config);
}

/**
  Everything, for a tree an OS loader hands over after the consoles are
  connected.
**/
STATIC
VOID
FdtPlatformApplyAllFixups (
  IN VOID                             *Fdt,
  IN CONST FDT_PLATFORM_FIXUP_CONFIG  *Config
  )
{
  FdtPlatformApplyStaticFixups (Fdt, Config);
  FdtFixupDsiPanel (Fdt, Config);
}

/**
  EFI_DT_FIXUP_PROTOCOL.Fixup's APPLY_FIXUPS step, with the caller's tree
  left untouched unless the whole result fits.

  Work (WorkSize bytes) is scratch space of at least
  FdtTotalSize (Dtb) + FDT_FIXUP_HEADROOM bytes.  The fix-ups run on a copy
  there, the copy is packed, and only if it fits in BufferSize is it
  copied back into Dtb with its total size set to BufferSize.  Otherwise
  *Needed is the size to ask for.  So a caller that retries with a bigger
  buffer gets the same result as one that had it the first time, and a tree
  the fix-ups cannot be applied to is never left half done.

  @retval 0                      Dtb holds the fixed-up tree.
  @retval -FDT_ERR_NOSPACE       BufferSize is too small; *Needed is enough.
  @retval other negative         Dtb is not a usable tree; Dtb untouched.
**/
STATIC
INT32
FdtPlatformFixupInto (
  IN OUT VOID                             *Dtb,
  IN     UINTN                            BufferSize,
  IN     CONST FDT_PLATFORM_FIXUP_CONFIG  *Config,
  IN     VOID                             *Work,
  IN     UINTN                            WorkSize,
  OUT    UINTN                            *Needed
  )
{
  INT32   Ret;
  UINT32  Size;

  *Needed = 0;

  Ret = FdtCheckHeader (Dtb);
  if (Ret != 0) {
    return Ret;
  }

  if ((FdtTotalSize (Dtb) > BufferSize) || (WorkSize < FdtTotalSize (Dtb) + FDT_FIXUP_HEADROOM) ||
      (WorkSize > 0x7fffffff))
  {
    return -FDT_ERR_BADVALUE;
  }

  Ret = FdtOpenInto (Dtb, Work, (INT32)WorkSize);
  if (Ret != 0) {
    return Ret;
  }

  FdtPlatformApplyAllFixups (Work, Config);

  Ret = FdtPack (Work);
  if (Ret != 0) {
    return Ret;
  }

  Size = FdtTotalSize (Work);
  if (Size > BufferSize) {
    *Needed = Size;
    return -FDT_ERR_NOSPACE;
  }

  return FdtOpenInto (Work, Dtb, (INT32)MIN (BufferSize, (UINTN)0x7fffffff));
}

/**
  Each region the tree reserves: /memreserve/ entries and the /reserved-memory
  children with a reg.  NoMap is TRUE for a child with "no-map".  Returns
  the number of regions passed to Callback.
**/
typedef VOID (*FDT_FIXUP_RESERVED_REGION_CALLBACK)(
  VOID     *Context,
  UINT64   Base,
  UINT64   Size,
  BOOLEAN  NoMap
  );

STATIC
UINTN
FdtPlatformForEachReservedRegion (
  IN CONST VOID                          *Fdt,
  IN FDT_FIXUP_RESERVED_REGION_CALLBACK  Callback,
  IN VOID                                *Context
  )
{
  INTN          Count;
  INTN          Index;
  UINT64        Base;
  UINT64        Size;
  UINTN         Regions;
  INT32         Parent;
  INT32         Node;
  INT32         AddressCells;
  INT32         SizeCells;
  INT32         Stride;
  INT32         Length;
  INT32         Offset;
  INT32         Cell;
  INT32         NoMapLength;
  CONST UINT32  *Reg;

  Regions = 0;

  Count = FdtGetNumberOfReserveMapEntries (Fdt);
  for (Index = 0; Index < Count; Index++) {
    if ((FdtGetReserveMapEntry (Fdt, Index, &Base, &Size) == 0) && (Size != 0)) {
      Callback (Context, Base, Size, TRUE);
      Regions++;
    }
  }

  Parent = FdtPathOffset (Fdt, "/reserved-memory");
  if (Parent < 0) {
    return Regions;
  }

  AddressCells = FdtAddressCells (Fdt, Parent);
  SizeCells    = FdtSizeCells (Fdt, Parent);
  if ((AddressCells < 1) || (AddressCells > 2) || (SizeCells < 0) || (SizeCells > 2)) {
    return Regions;
  }

  Stride = AddressCells + SizeCells;

  for (Node = FdtFirstSubnode (Fdt, Parent); Node >= 0; Node = FdtNextSubnode (Fdt, Node)) {
    Reg = FdtGetProp (Fdt, Node, "reg", &Length);
    if ((Reg == NULL) || (SizeCells == 0)) {
      // Only a size: a pool the OS places itself.
      continue;
    }

    for (Offset = 0; (Offset + Stride) * (INT32)sizeof (UINT32) <= Length; Offset += Stride) {
      Base = 0;
      Size = 0;
      for (Cell = 0; Cell < AddressCells; Cell++) {
        Base = (Base << 32) | Fdt32ToCpu (Reg[Offset + Cell]);
      }

      for (Cell = 0; Cell < SizeCells; Cell++) {
        Size = (Size << 32) | Fdt32ToCpu (Reg[Offset + AddressCells + Cell]);
      }

      if (Size != 0) {
        Callback (Context, Base, Size, FdtGetProp (Fdt, Node, "no-map", &NoMapLength) != NULL);
        Regions++;
      }
    }
  }

  return Regions;
}

#endif
