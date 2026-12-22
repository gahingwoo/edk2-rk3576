/** @file
 *
 *  RockchipPlatformLib.c: Board-specific init for ArmSoM CM5-IO (RK3576)
 *
 *  Ported from Radxa ROCK 4D (RK3576) RockchipPlatformLib.c.
 *
 *  Key differences from ROCK 4D (same RK3576 SoC):
 *    - eMMC: onboard on CM5 module  (ROCK 4D: no eMMC)
 *    - USB HOST 5V:  GPIO4 PB0 active-high  (ROCK 4D: GPIO0 PD3)
 *    - USB OTG 5V:   GPIO2 PB6 active-high  (ROCK 4D: GPIO2 PD2)
 *    - PCIe reset:   GPIO2 PB1 active-high  (ROCK 4D: GPIO2 PB4)
 *    - PCIe power:   GPIO0 PC3 active-high  (ROCK 4D: GPIO2 PD3)
 *    - GMAC0 reset:  GPIO2 PB3 active-low   (ROCK 4D: GPIO2 PB5)
 *    - GMAC0 mode:   rgmii-id, no MAC delays, as mainline (ROCK 4D: same)
 *    - HDMI 5V:      always-on on carrier board (ROCK 4D: GPIO2 PB0)
 *    - WiFi reset:   GPIO1 PC6 active-low   (ROCK 4D: GPIO2 PD1 active-high)
 *    - BT power:     GPIO1 PC7 active-high  (ROCK 4D: shared with WiFi)
 *    - LED (module): GPIO0 PB4 work LED AH  (ROCK 4D: GPIO0 PB4 + GPIO0 PC4)
 *    - LED (carrier): GPIO2 PD0 green (LED_GREEN_EN) + GPIO2 PD1 red (LED_RED_EN)
 *
 *  All GPIO pins verified from:
 *    ArmSoM rockchip-kernel (branch linux-6.1-stan-rkr6.1):
 *      arch/arm64/boot/dts/rockchip/rk3576-armsom-cm5.dtsi
 *      arch/arm64/boot/dts/rockchip/rk3576-armsom-cm5-io.dts
 *      arch/arm64/boot/dts/rockchip/rk3576-rk806.dtsi
 *
 *  Copyright (c) 2021, Rockchip Limited.
 *  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>
 *  Copyright (c) 2025, ArmSoM CM5-IO EDK2 Port
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include <Base.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/GpioLib.h>
#include <Library/RK806.h>
#include <Library/PcdLib.h>
#include <Library/Rk3576Fusb302Lib.h>
#include <Library/PWMLib.h>
#include <Library/Rk3576PwmLib.h>
#include <Library/TimerLib.h>
#include <Soc.h>
#include <VarStoreData.h>

/*
 * RK806 PMIC voltage init for ArmSoM CM5-IO (RK3576)
 *
 * Rail mapping from rk3576-rk806.dtsi regulators section
 * (same silicon as ROCK 4D; CM5 module uses the same RK806 schematic):
 *   DCDC1  → vdd_cpu_big_s0  (A72 cluster, 0.55V-0.95V)
 *   DCDC2  → vdd_npu_s0      (NPU, 0.55V-0.95V)
 *   DCDC3  → vdd_cpu_lit_s0  (A53 cluster, 0.55V-0.95V)
 *   DCDC4  → vcc_3v3_s3      (3.3V always-on)
 *   DCDC5  → vdd_gpu_s0      (GPU, 0.55V-0.90V)
 *   DCDC6  → vddq_ddr_s0     (DDR I/O)
 *   DCDC7  → vdd_logic_s0    (Logic, 0.55V-0.80V)
 *   DCDC8  → vcc_1v8_s3      (1.8V always-on)
 *   DCDC9  → vdd2_ddr_s3     (DDR Vdd2)
 *   DCDC10 → vdd_ddr_s0      (DDR main, 0.55V-1.2V)
 *   PLDO1  → vcca_1v8_s0     (1.8V analog)
 *   PLDO2  → vcca1v8_pldo2_s0 (1.8V)
 *   PLDO3  → vdda_1v2_s0     (1.2V)
 *   PLDO4  → vcca_3v3_s0     (3.3V analog)
 *   PLDO5  → vccio_sd_s0     (SD I/O, 1.8V/3.3V switchable)
 *   PLDO6  → vcca1v8_pldo6_s3 (1.8V always-on)
 *   NLDO1  → vdd_0v75_s3     (0.75V always-on)
 *   NLDO2  → vdda_ddr_pll_s0 (0.85V)
 *   NLDO3  → vdda0v75_hdmi_s0 (0.8375V)
 *   NLDO4  → vdda_0v85_s0    (0.85V)
 *   NLDO5  → vdda_0v75_s0    (0.75V)
 */
static struct regulator_init_data rk806_init_data[] = {
  /* DCDC rails */
  /*
   * The CPU rails carry the cluster clocks RK3576Dxe sets over SCMI, so they
   * are what bounds those.  mainline's OPP tables in rk3576.dtsi give the
   * minimum for each rate:
   *
   *           A53                       A72
   *   1416 MHz  725.0 mV        1416 MHz  712.5 mV
   *   1608 MHz  750.0 mV        1608 MHz  737.5 mV
   *   1800 MHz  825.0 mV        1800 MHz  800.0 mV
   *   2016 MHz  900.0 mV        2016 MHz  862.5 mV
   *                             2208 MHz  925.0 mV
   *
   * 800 mV clears the configured 1608 MHz on both clusters with 50 mV of
   * margin on the A53, which is the tighter of the two.  These were 750 mV,
   * which meets the A53's 1608 MHz figure exactly and leaves nothing for PMIC
   * tolerance or IR drop.  Rail range is 550-950 mV, and the same rail runs at
   * 800 mV for the A72's 1800 MHz operating point, so this is ordinary use.
   *
   * Raising PcdCPU[LB]ClusterClockHz past 1608 MHz means raising these in the
   * same change.
   */
  RK8XX_VOLTAGE_INIT (MASTER_BUCK1,   800000),   /* vdd_cpu_big_s0 (A72) */
  RK8XX_VOLTAGE_INIT (MASTER_BUCK3,   800000),   /* vdd_cpu_lit_s0 (A53) */
  RK8XX_VOLTAGE_INIT (MASTER_BUCK4,  3300000),   /* vcc_3v3_s3 */
  RK8XX_VOLTAGE_INIT (MASTER_BUCK7,   750000),   /* vdd_logic_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_BUCK8,  1800000),   /* vcc_1v8_s3 */
  RK8XX_VOLTAGE_INIT (MASTER_BUCK10, 1800000),   /* vcc_1v8_s0 (from pldo path) */

  /* PLDO rails */
  RK8XX_VOLTAGE_INIT (MASTER_PLDO1,  1800000),   /* vcca_1v8_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_PLDO2,  1800000),   /* vcca1v8_pldo2_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_PLDO3,  1200000),   /* vdda_1v2_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_PLDO4,  3300000),   /* vcca_3v3_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_PLDO6,  1800000),   /* vcca1v8_pldo6_s3 */

  /* NLDO rails */
  RK8XX_VOLTAGE_INIT (MASTER_NLDO1,   750000),   /* vdd_0v75_s3 */
  RK8XX_VOLTAGE_INIT (MASTER_NLDO2,   850000),   /* vdda_ddr_pll_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_NLDO3,   837500),   /* vdda0v75_hdmi_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_NLDO4,   850000),   /* vdda_0v85_s0 */
  RK8XX_VOLTAGE_INIT (MASTER_NLDO5,   750000),   /* vdda_0v75_s0 */
};

/*
 * SdmmcIoMux: SD card iomux (sdmmc: mmc@2a310000)
 *
 * SD card slot on CM5-IO carrier board, same pins as ROCK 4D.
 * From rk3576-pinctrl.dtsi (sdmmc0 groups, all function 1):
 *   sdmmc0_bus4:  GPIO2 PA0-PA3  (D0-D3)
 *   sdmmc0_cmd:   GPIO2 PA4      (CMD)
 *   sdmmc0_clk:   GPIO2 PA5      (CLK)
 *   sdmmc0_pwren: GPIO0 PB6      (power enable)
 *   sdmmc0_det:   GPIO0 PA7      (hardware DETN, function 1)
 */
VOID
EFIAPI
SdmmcIoMux (
  VOID
  )
{
  /* Ungate SDGMAC root clock */
  MmioWrite32 (CRU_CLKGATE_CON(42),
    (1U << (0 + 16)) | (0U << 0));

  /* Ungate SDMMC0 clocks */
  MmioWrite32 (CRU_CLKGATE_CON(43),
    (1U << (1 + 16)) | (0U << 1));
  MmioWrite32 (CRU_CLKGATE_CON(43),
    (1U << (2 + 16)) | (0U << 2));

  /* sdmmc0_bus4: GPIO2 PA0-PA3 function 1 (data D0-D3) */
  GpioPinSetFunction (2, GPIO_PIN_PA0, 1);
  GpioPinSetFunction (2, GPIO_PIN_PA1, 1);
  GpioPinSetFunction (2, GPIO_PIN_PA2, 1);
  GpioPinSetFunction (2, GPIO_PIN_PA3, 1);
  /* sdmmc0_cmd: GPIO2 PA4 function 1 */
  GpioPinSetFunction (2, GPIO_PIN_PA4, 1);
  /* sdmmc0_clk: GPIO2 PA5 function 1 */
  GpioPinSetFunction (2, GPIO_PIN_PA5, 1);
  /*
   * sdmmc0_pwren (GPIO0 PB6 function 1) is not muxed.  The call that used to
   * be here wrote IOC + 0x000C, where there is no register, so the pin has
   * always stayed a GPIO and the SD slot has worked that way; with GpioLib
   * now writing PB4-PB7 to their real register (IOC + 0x2000) the same call
   * would hand the pin to the SDMMC PWREN bit for the first time.  The card
   * is powered from vcc_3v3_s3 (vmmc-supply in the mainline device tree),
   * and mainline's sdmmc pinctrl does not include sdmmc0_pwren either.
   */
  /* sdmmc0_det: GPIO0 PA7 function 1 */
  GpioPinSetFunction (0, GPIO_PIN_PA7, 1);

  DEBUG ((DEBUG_INFO, "CM5-IO SdmmcIoMux: SDMMC0 clocks ungated + iomux set\n"));
}

/*
 * SdhciEmmcIoMux: eMMC iomux (sdhci: mmc@2a330000)
 *
 * Onboard eMMC on the CM5 module, same RK3576 pin mapping as ROCK 4D.
 * From rk3576-pinctrl.dtsi (emmc groups, all function 1):
 *   emmc_bus8: GPIO1 PA0-PA7  (D0-D7)
 *   emmc_cmd:  GPIO1 PB0      (CMD)
 *   emmc_clk:  GPIO1 PB1      (CLK)
 *   emmc_strb: GPIO1 PB2      (STRB)
 *   emmc_rstnout: GPIO1 PB3   (RSTN)
 */
VOID
EFIAPI
SdhciEmmcIoMux (
  VOID
  )
{
  /* Ungate NVM root clocks */
  MmioWrite32 (CRU_CLKGATE_CON(33),
    (1U << (0 + 16)) | (0U << 0));
  MmioWrite32 (CRU_CLKGATE_CON(33),
    (1U << (1 + 16)) | (0U << 1));

  /* Ungate eMMC clocks */
  MmioWrite32 (CRU_CLKGATE_CON(33),
    (1U << (8 + 16)) | (0U << 8));
  MmioWrite32 (CRU_CLKGATE_CON(33),
    (1U << (9 + 16)) | (0U << 9));
  MmioWrite32 (CRU_CLKGATE_CON(33),
    (1U << (10 + 16)) | (0U << 10));
  MmioWrite32 (CRU_CLKGATE_CON(33),
    (1U << (11 + 16)) | (0U << 11));
  MmioWrite32 (CRU_CLKGATE_CON(33),
    (1U << (12 + 16)) | (0U << 12));

  /* emmc_bus8: GPIO1 PA0-PA7 function 1 */
  GpioPinSetFunction (1, GPIO_PIN_PA0, 1);
  GpioPinSetFunction (1, GPIO_PIN_PA1, 1);
  GpioPinSetFunction (1, GPIO_PIN_PA2, 1);
  GpioPinSetFunction (1, GPIO_PIN_PA3, 1);
  GpioPinSetFunction (1, GPIO_PIN_PA4, 1);
  GpioPinSetFunction (1, GPIO_PIN_PA5, 1);
  GpioPinSetFunction (1, GPIO_PIN_PA6, 1);
  GpioPinSetFunction (1, GPIO_PIN_PA7, 1);
  /* emmc_cmd: GPIO1 PB0 function 1 */
  GpioPinSetFunction (1, GPIO_PIN_PB0, 1);
  /* emmc_clk: GPIO1 PB1 function 1 */
  GpioPinSetFunction (1, GPIO_PIN_PB1, 1);
  /* emmc_strb: GPIO1 PB2 function 1 */
  GpioPinSetFunction (1, GPIO_PIN_PB2, 1);
  /* emmc_rstnout: GPIO1 PB3 function 1 */
  GpioPinSetFunction (1, GPIO_PIN_PB3, 1);

  DEBUG ((DEBUG_INFO, "CM5-IO SdhciEmmcIoMux: eMMC clocks ungated + iomux set\n"));
}

/*
 * Rk806SpiIomux: RK806 uses I2C on CM5-IO (not SPI). No-op.
 */
VOID
EFIAPI
Rk806SpiIomux (
  VOID
  )
{
  /* CM5-IO: RK806 is connected via I2C1. No SPI iomux needed. */
}

VOID
EFIAPI
Rk806Configure (
  VOID
  )
{
  UINTN  RegCfgIndex;

  RK806Init ();

  /* dvs1 → null (no DVS on CM5-IO) */
  RK806PinSetFunction (MASTER, 1, 0);  /* gpio_pwrctrl1 = pin_fun0 (null) */

  for (RegCfgIndex = 0; RegCfgIndex < ARRAY_SIZE (rk806_init_data); RegCfgIndex++) {
    RK806RegulatorInit (rk806_init_data[RegCfgIndex]);
  }
}

VOID
EFIAPI
SetCPULittleVoltage (
  IN UINT32  Microvolts
  )
{
  /* A53 cluster = MASTER_BUCK3 (vdd_cpu_lit_s0) */
  struct regulator_init_data Rk806CpuLittleSupply =
    RK8XX_VOLTAGE_INIT (MASTER_BUCK3, Microvolts);
  RK806RegulatorInit (Rk806CpuLittleSupply);
}

/*
 * NorFspiIomux: SPI NOR flash iomux (sfc0: spi@2a340000)
 * Same SFC0 on RK3576. SPL-initialized iomux is retained.
 */
VOID
EFIAPI
NorFspiIomux (
  VOID
  )
{
  DEBUG ((DEBUG_INFO, "CM5-IO NorFspiIomux: SFC0 @ 0x2A340000 (SPL iomux retained)\n"));
}

VOID
EFIAPI
NorFspiEnableClock (
  UINT32  *CruBase
  )
{
  //
  // Only called at runtime, from NorFlashDxe, once the OS has had the
  // chance to gate these clocks.  So the register is reached through
  // CruBase, which NorFlashDxe converts at SetVirtualAddressMap, and not
  // through the CRU_CLKGATE_CON() physical address, which is only valid
  // under an OS that maps runtime regions 1:1.
  //
  UINTN  GateCon33 = (UINTN)CruBase + 0x800 + 33 * 4;

  /*
   * SFC0 (spi@2a340000) clock enable.
   * NVM domain: HCLK_NVM_ROOT (bit 0) + ACLK_NVM_ROOT (bit 1) in CON(33).
   * SFC0:  SCLK_FSPI_X2 (bit 6) + HCLK_FSPI (bit 7) in CON(33).
   */
  MmioWrite32 (GateCon33,
    (1U << (0 + 16)) | (0U << 0));
  MmioWrite32 (GateCon33,
    (1U << (1 + 16)) | (0U << 1));
  MmioWrite32 (GateCon33,
    (1U << (6 + 16)) | (0U << 6));
  MmioWrite32 (GateCon33,
    (1U << (7 + 16)) | (0U << 7));

  DEBUG ((DEBUG_INFO, "CM5-IO NorFspiEnableClock: CLKGATE_CON(33) bits 0,1,6,7 ungated\n"));
}

/*
 * GmacIomux: GMAC iomux for CM5-IO
 *
 * gmac0: Motorcomm YT8531C (crystal-less) in rgmii-id mode, eth0 M0 pins.
 * From rk3576-pinctrl.dtsi eth0m0_* groups:
 *   eth0m0_miim:       GPIO3_PA5 (MDIO), GPIO3_PA6 (MDC)
 *   eth0m0_rx_bus2:    GPIO3_PA7 (RXCTL), GPIO3_PB2 (RXD0), GPIO3_PB1 (RXD1)
 *   eth0m0_tx_bus2:    GPIO3_PB3 (TXCTL), GPIO3_PB5 (TXD0), GPIO3_PB4 (TXD1)
 *   eth0m0_rgmii_clk:  GPIO3_PD1 (RXCLK), GPIO3_PB6 (TXCLK)
 *   eth0m0_rgmii_bus:  GPIO3_PD3 (RXD2), GPIO3_PD2 (RXD3), GPIO3_PC3 (TXD2), GPIO3_PC2 (TXD3)
 *   ethm0_clk0_25m_out: GPIO3_PA4 (25 MHz ref out)
 * gmac1: not connected on CM5-IO.
 */
VOID
EFIAPI
GmacIomux (
  IN UINT32  Id
  )
{
  if (Id != 0) {
    return;
  }

  /* eth0m0_miim */
  GpioPinSetFunction (3, GPIO_PIN_PA5, 3);
  GpioPinSetFunction (3, GPIO_PIN_PA6, 3);

  /* eth0m0_rx_bus2 */
  GpioPinSetFunction (3, GPIO_PIN_PA7, 3);
  GpioPinSetFunction (3, GPIO_PIN_PB2, 3);
  GpioPinSetFunction (3, GPIO_PIN_PB1, 3);

  /* eth0m0_tx_bus2 */
  GpioPinSetFunction (3, GPIO_PIN_PB3, 3);
  GpioPinSetFunction (3, GPIO_PIN_PB5, 3);
  GpioPinSetFunction (3, GPIO_PIN_PB4, 3);

  /* eth0m0_rgmii_clk */
  GpioPinSetFunction (3, GPIO_PIN_PD1, 3);
  GpioPinSetFunction (3, GPIO_PIN_PB6, 3);

  /* eth0m0_rgmii_bus */
  GpioPinSetFunction (3, GPIO_PIN_PD3, 3);
  GpioPinSetFunction (3, GPIO_PIN_PD2, 3);
  GpioPinSetFunction (3, GPIO_PIN_PC3, 3);
  GpioPinSetFunction (3, GPIO_PIN_PC2, 3);

  /*
   * The YT8531C on CM5-IO has no crystal: its reference is REFCLKO25M_GMAC0_OUT
   * on GPIO3_PA4. Muxing the pin is not enough, the clock has to be 25 MHz.
   * mainline clk-rk3576.c: CLKSEL_CON(36) bit 7 = parent (gpll/cpll), [6:0] =
   * div; gate CLKGATE_CON(5) bit 10. Linux on this board reads back
   * CLKSEL_CON(36)[7:0] = 0xa7 (cpll 1000 MHz / 40) with the gate open; set
   * the same before the PHY comes out of reset.
   */
  DEBUG ((
    DEBUG_INFO,
    "CM5-IO GmacIomux: REFCLKO25M_GMAC0_OUT was CLKSEL_CON(36)=0x%08x CLKGATE_CON(5)=0x%08x\n",
    MmioRead32 (CRU_CLKSEL_CON (36)),
    MmioRead32 (CRU_CLKGATE_CON (5))
    ));
  MmioWrite32 (CRU_CLKSEL_CON (36), (0xFFU << 16) | (1U << 7) | (40 - 1));
  MmioWrite32 (CRU_CLKGATE_CON (5), (1U << (10 + 16)) | (0U << 10));

  /* ethm0_clk0_25m_out */
  GpioPinSetFunction (3, GPIO_PIN_PA4, 3);
}

/*
 * GmacIoPhyReset: Assert/deassert ETH PHY reset GPIO.
 *
 * gmac0 PHY: GPIO2_PB3, GPIO_ACTIVE_LOW
 *   (rk3576-armsom-cm5.dtsi: reset-gpios = <&gpio2 RK_PB3 GPIO_ACTIVE_LOW>)
 *   Enable=TRUE  → assert reset   → drive LOW  (active-low)
 *   Enable=FALSE → deassert reset → drive HIGH
 */
VOID
EFIAPI
GmacIoPhyReset (
  IN UINT32   Id,
  IN BOOLEAN  Enable
  )
{
  if (Id != 0) {
    return;
  }

  GpioPinSetDirection (2, GPIO_PIN_PB3, GPIO_PIN_OUTPUT);
  GpioPinWrite (2, GPIO_PIN_PB3, !Enable);  /* active-low */
}

/*
 * I2cIomux: I2C pin configuration (same as ROCK 4D)
 * From rk3576-pinctrl.dtsi:
 *   i2c1m0: GPIO0 PB2 (fn 11) = SCL, GPIO0 PB3 (fn 11) = SDA  (RK806 PMIC)
 *   i2c2m0: GPIO0 PB7 (fn  9) = SCL, GPIO0 PC0 (fn  9) = SDA  (HYM8563 RTC)
 */
VOID
EFIAPI
I2cIomux (
  UINT32  id
  )
{
  switch (id) {
    case 1:
      GpioPinSetFunction (0, GPIO_PIN_PB2, 11);
      GpioPinSetFunction (0, GPIO_PIN_PB3, 11);
      DEBUG ((DEBUG_INFO, "CM5-IO I2cIomux: I2C1 (PMIC) GPIO0 PB2/PB3 fn11\n"));
      break;
    case 2:
      /*
       * CM5 module schematic (ArmSoM-CM5-1V1 p4, p14): GPIO0_B7/C0 are nets
       * I2C2_SCL/SDA_M0_CC_RTC, PMUIO1 at VCC_3V3_S3, 2.2k pull-ups
       * R1134/R1135 to VCC_3V3_S3, and go to the LK8563S (U2405) only; not
       * to the board-to-board connector.  Pulls are left as they are; the
       * DTS asks for none (pcfg_pull_none_smt).
       */
      /*
       * PCLK_I2C2 and CLK_I2C2 are CRU_GATE_CON12 bits 1 and 13 (TRM V1.2
       * Part 1; clk-rk3576.c).  They reset open, but Linux gates them while
       * the bus is idle, so a warm reboot from Linux need not find them so.
       * Open only those two bits.  CLKSEL_CON57[3:2] (clk_i2c2 source) is
       * read, not written: 0 is GPLL/6, the ~200 MHz PcdI2cClockFrequency
       * assumes; any other source is slower, so the bus would only run
       * slower than 100 kHz.
       */
      MmioWrite32 (CRU_CLKGATE_CON (12), (BIT1 | BIT13) << 16);
      GpioPinSetFunction (0, GPIO_PIN_PB7, 9);
      GpioPinSetFunction (0, GPIO_PIN_PC0, 9);
      DEBUG ((
        DEBUG_INFO,
        "CM5-IO I2cIomux: I2C2 (RTC) GPIO0 PB7/PC0 fn9, clocks ungated, clk_i2c2 sel %u\n",
        (MmioRead32 (CRU_CLKSEL_CON (57)) >> 2) & 0x3
        ));
      break;
    default:
      break;
  }
}

/*
 * UsbPortPowerEnable: USB host port power enable
 *
 * CM5-IO: vcc5v0_usb_host enable-gpios = GPIO4 PB0 (active-high)
 *   (rk3576-armsom-cm5-io.dts)
 *   GPIO4 PB0 = bank 4, GPIO_PIN_PB0
 */
VOID
EFIAPI
UsbPortPowerEnable (
  VOID
  )
{
  DEBUG ((DEBUG_INFO, "CM5-IO UsbPortPowerEnable: GPIO4 PB0 → high (USB HOST 5V)\n"));
  GpioPinWrite (4, GPIO_PIN_PB0, TRUE);
  GpioPinSetDirection (4, GPIO_PIN_PB0, GPIO_PIN_OUTPUT);
}

/*
 * UsbTypeCGetOrientation: which way round the USB-C plug is
 *
 * The CC lines of the USB-C port go to an FCS FUSB302BMPX at 0x22 on I2C0
 * (pins i2c0m1: GPIO0 PC1/PC2, function 9), per rk3576-armsom-cm5-io.dts and
 * the CM5-IO V1.1 schematic.  The schematic footprint also takes a HUSB311
 * (a TCPCI part at another address); on such a board nothing answers at
 * 0x22 and the answer is Unknown, as before.  Rk3576Fusb302Lib does the
 * measurement; it leaves Rp on the attached CC line when a sink was found,
 * the chip reset otherwise.
 *
 * clk_i2c0 is PMU1CRU CLKSEL_CON6 bits 8:7, 3 = xin24m (clk-rk3576.c); its
 * gates are PMU1CRU CLKGATE_CON5 bits 1 (pclk) and 2 (clk).
 */
#define PMU1CRU_BASE            0x27220000UL
#define PMU1CRU_CLKSEL_CON6     (PMU1CRU_BASE + 0x300 + 6 * 4)
#define PMU1CRU_GATE_CON5       (PMU1CRU_BASE + 0x800 + 5 * 4)

STATIC CONST RK3576_FUSB302_BUS  mCm5ioFusb302Bus = {
  I2C0_BASE, PMU1CRU_CLKSEL_CON6, 7, 3, "CM5-IO I2C0",
  // DP alt mode only: 900 mA in the 5 V PDO, and VCONN (the V1.1
  // schematic's FUSB302 VCONN pin net reads VCC5V0_DEVICE_S0; not measured).
  900, TRUE
};

//
// The last CC measurement, for UsbTypeCDpAltModeEnter right after it.
//
STATIC RK3576_FUSB302_STATE  mCm5ioTypeCState;
STATIC BOOLEAN               mCm5ioTypeCStateValid;

USB_TYPEC_ORIENTATION
EFIAPI
UsbTypeCGetOrientation (
  IN UINT32  Port
  )
{
  if (Port != 0) {
    return UsbTypeCOrientationUnknown;
  }

  GpioPinSetFunction (0, GPIO_PIN_PC1, 9);
  GpioPinSetFunction (0, GPIO_PIN_PC2, 9);
  MmioWrite32 (PMU1CRU_GATE_CON5, (BIT1 | BIT2) << 16);   // ungate pclk/clk_i2c0
  // Rk3576Fusb302GetOrientation is this Probe; the state is kept for
  // UsbTypeCDpAltModeEnter.
  Rk3576Fusb302Probe (&mCm5ioFusb302Bus, &mCm5ioTypeCState);
  mCm5ioTypeCStateValid = TRUE;
  return mCm5ioTypeCState.Orientation;
}

/*
 * The USB-C port's VBUS switch: vcc_5v0_typec0 in rk3576-armsom-cm5-io.dts,
 * gpio2 RK_PB6 active high (pinctrl usb_otg0_pwren; on the carrier
 * schematic the net is USB_OTG0_PWREN_H at the CM5 connector).  This
 * firmware leaves it alone except for DisplayPort Alt Mode, where a bus
 * powered adapter needs 5 V before it can answer PD.
 */
#define CM5IO_TYPEC_VBUS_GROUP  2
#define CM5IO_TYPEC_VBUS_PIN    GPIO_PIN_PB6

STATIC
VOID
EFIAPI
Cm5ioTypeCVbusSet (
  IN BOOLEAN  On
  )
{
  GpioPinWrite (CM5IO_TYPEC_VBUS_GROUP, CM5IO_TYPEC_VBUS_PIN, On);
  GpioPinSetDirection (CM5IO_TYPEC_VBUS_GROUP, CM5IO_TYPEC_VBUS_PIN, GPIO_PIN_OUTPUT);
  GpioPinSetFunction (CM5IO_TYPEC_VBUS_GROUP, CM5IO_TYPEC_VBUS_PIN, 0);
}

/*
 * The USB-C port as a USB device (USB disk mode).  The VBUS
 * switch, on since Usb2PhyResume, goes off first: the PC supplies VBUS from
 * then on, and the FUSB302, on the same net, says when it does.
 */
EFI_STATUS
EFIAPI
UsbDevicePortPrepare (
  IN UINT32  Port
  )
{
  if (Port != 0) {
    return EFI_UNSUPPORTED;
  }

  Cm5ioTypeCVbusSet (FALSE);
  GpioPinSetFunction (0, GPIO_PIN_PC1, 9);
  GpioPinSetFunction (0, GPIO_PIN_PC2, 9);
  MmioWrite32 (PMU1CRU_GATE_CON5, (BIT1 | BIT2) << 16);   // ungate pclk/clk_i2c0
  return Rk3576Fusb302SinkEnter (&mCm5ioFusb302Bus) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

EFI_STATUS
EFIAPI
UsbDevicePortAttached (
  IN  UINT32                 Port,
  OUT BOOLEAN                *Attached,
  OUT USB_TYPEC_ORIENTATION  *Orientation
  )
{
  if (Port != 0) {
    return EFI_UNSUPPORTED;
  }

  return Rk3576Fusb302SinkState (&mCm5ioFusb302Bus, Attached, Orientation) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

/*
 * UsbTypeCDpAltModeEnter -- DisplayPort Alt Mode on the USB-C port.
 *
 * TYPEC_AUXP/N reach the receptacle's SBU1/SBU2 (carrier schematic V1.1);
 * their bias is sbu1-dc-gpios GPIO4_C4 and sbu2-dc-gpios GPIO4_C5 in the
 * DTS, driven by orientation as mainline phy-rockchip-usbdp.c does:
 * normal sbu1 = 0, sbu2 = 1; flipped the other way round.  VBUS goes on
 * here, only for a sink, by the same rule as the TaishanPi 3M's.
 */
EFI_STATUS
EFIAPI
UsbTypeCDpAltModeEnter (
  IN  UINT32              Port,
  OUT USB_TYPEC_DP_STATE  *State
  )
{
  RK3576_FUSB302_DP  Dp;
  BOOLEAN            Flip;

  State->Active        = FALSE;
  State->Hpd           = FALSE;
  State->PinAssignment = '-';
  State->Orientation   = UsbTypeCOrientationUnknown;
  if ((Port != 0) || !mCm5ioTypeCStateValid) {
    return EFI_SUCCESS;
  }

  State->Orientation = mCm5ioTypeCState.Orientation;
  if ((mCm5ioTypeCState.Partner != Rk3576Fusb302Sink) || !mCm5ioTypeCState.RpPresented) {
    return EFI_SUCCESS;
  }

  Cm5ioTypeCVbusSet (TRUE);
  MicroSecondDelay (20000);

  Flip = mCm5ioTypeCState.Orientation == UsbTypeCOrientationReverse;
  GpioPinWrite (4, GPIO_PIN_PC4, Flip);
  GpioPinWrite (4, GPIO_PIN_PC5, !Flip);
  GpioPinSetDirection (4, GPIO_PIN_PC4, GPIO_PIN_OUTPUT);
  GpioPinSetDirection (4, GPIO_PIN_PC5, GPIO_PIN_OUTPUT);
  GpioPinSetFunction (4, GPIO_PIN_PC4, 0);
  GpioPinSetFunction (4, GPIO_PIN_PC5, 0);

  Rk3576Fusb302DpAltMode (&mCm5ioFusb302Bus, &mCm5ioTypeCState, Cm5ioTypeCVbusSet, &Dp);
  State->Active        = Dp.Configured;
  State->Hpd           = Dp.Hpd;
  State->PinAssignment = Dp.PinName;
  DEBUG ((
    DEBUG_INFO,
    "CM5-IO USB-C DP: %a, pin %c, HPD %u, VBUS GPIO2_B6 on, SBU GPIO4_C4 %u GPIO4_C5 %u\n",
    Dp.Configured ? "alt mode entered" : "not entered",
    Dp.PinName,
    Dp.Hpd,
    Flip,
    !Flip
    ));
  return EFI_SUCCESS;
}

/*
 * Usb2PhyResume: USB2 PHY wakeup + USB clock enable
 *
 * Same RK3576 USB2 PHY configuration as ROCK 4D.
 * USB GRF, clock and reset register addresses are identical.
 * USB OTG 5V GPIO changes to GPIO2_PB6 on CM5-IO.
 */
VOID
EFIAPI
Usb2PhyResume (
  VOID
  )
{
  /* Step 1: Ungate ALL USB clocks in CLKGATE_CON(47) */
  MmioWrite32 (CRU_CLKGATE_CON(47), 0xFFFF0000);

  /* Step 2: Deassert SIDDQ (bit 13 in GRF+0x0010) */
  MmioWrite32 (USB2PHY0_BASE + 0x0010, 0x20000000);
  MmioWrite32 (USB2PHY1_BASE + 0x0010, 0x20000000);

  /* Step 3: First PHY CRU hard reset */
  MmioWrite32 (CRU_SOFTRST_CON(28), 0x00030003);
  MicroSecondDelay (10);
  MmioWrite32 (CRU_SOFTRST_CON(28), 0x00030000);
  MicroSecondDelay (150);

  /* Step 4: HS signal quality tuning */
  MmioWrite32 (USB2PHY0_BASE + 0x000C, 0x0F000900);
  MmioWrite32 (USB2PHY1_BASE + 0x000C, 0x0F000900);
  MmioWrite32 (USB2PHY0_BASE + 0x0010, 0x00180010);
  MmioWrite32 (USB2PHY1_BASE + 0x0010, 0x00180010);

  /* Step 5: Clear phy_sus */
  MmioWrite32 (USB2PHY0_BASE + 0x0000, 0x01FF0000);
  MmioWrite32 (USB2PHY1_BASE + 0x0000, 0x01FF0000);

  /* Step 5b: Second PHY CRU hard reset */
  MmioWrite32 (CRU_SOFTRST_CON(28), 0x00030003);
  MicroSecondDelay (10);
  MmioWrite32 (CRU_SOFTRST_CON(28), 0x00030000);
  MicroSecondDelay (150);

  /* Step 5c: Wait for UTMI clock stabilization */
  MicroSecondDelay (2000);

  /*
   * Step 6: USB OTG 5V power enable
   * CM5-IO: GPIO2 PB6 (active-high)
   * (rk3576-armsom-cm5-io.dts: vcc5v0_otg enable-gpios = <&gpio2 RK_PB6 ...>)
   */
  GpioPinWrite (2, GPIO_PIN_PB6, TRUE);
  GpioPinSetDirection (2, GPIO_PIN_PB6, GPIO_PIN_OUTPUT);

  DEBUG ((DEBUG_INFO,
    "CM5-IO Usb2PhyResume: SIDDQ off, 1st reset, HS tuning, phy_sus off, "
    "2nd reset+2ms, OTG 5V (GPIO2_PB6) on\n"));
}

/*
 * PcieIoInit: PCIe GPIO direction setup
 *
 * CM5-IO pcie0 (M.2 slot):
 *   power:  GPIO0 PC3 (vcc3v3_pcie_m2, active-high)
 *   reset:  GPIO2 PB1 (active-high in DTS: reset-gpios = GPIO_ACTIVE_HIGH)
 */
VOID
EFIAPI
PcieIoInit (
  UINT32  Segment
  )
{
  switch (Segment) {
    case 0:
      /* PCIe power enable: GPIO0 PC3 */
      GpioPinSetDirection (0, GPIO_PIN_PC3, GPIO_PIN_OUTPUT);
      /* PCIe PERST#: GPIO2 PB1 */
      GpioPinSetDirection (2, GPIO_PIN_PB1, GPIO_PIN_OUTPUT);
      break;
    default:
      break;
  }
}

VOID
EFIAPI
PciePowerEn (
  UINT32   Segment,
  BOOLEAN  Enable
  )
{
  switch (Segment) {
    case 0:  /* GPIO0 PC3: vcc3v3_pcie_m2 */
      GpioPinWrite (0, GPIO_PIN_PC3, Enable);
      break;
    default:
      break;
  }
}

VOID
EFIAPI
PciePeReset (
  UINT32   Segment,
  BOOLEAN  Enable
  )
{
  switch (Segment) {
    case 0:  /* GPIO2 PB1: pcie0 reset (active-high) */
      //
      // PERST# is active low: the pin is driven LOW to hold the endpoint in
      // reset and HIGH to release it, so Enable ("assert reset") maps to LOW.
      // This used to write Enable straight through, which inverted the signal:
      // "assert" released the device and "release" drove it back into reset.
      // Every other reset line in this file already uses !Enable.
      //
      // Mainline is unambiguous: pcie-dw-rockchip requests the GPIO as
      // GPIOD_OUT_HIGH and rockchip_pcie_start_link() writes 0 under the
      // comment "Reset device", then 1 to release.
      //
      // Measured on CM5-IO 2026-09-17: with the inversion the link trained to
      // Recovery (LTSSM 0x0013000D) then collapsed to Polling.Compliance
      // (0x00000003) within 50 ms, exactly when the code believed it was
      // releasing PERST# and was in fact asserting it.  The endpoint's config
      // space read 0xFFFFFFFF at the instant of link-up, so the link was never
      // usable.
      //
      GpioPinWrite (2, GPIO_PIN_PB1, !Enable);
      break;
    default:
      break;
  }
}

/*
 * HdmiTxIomux: HDMI TX pin mux & clock ungating
 *
 * CM5-IO: HDMI 5V is supplied from the carrier board (always-on regulator).
 * No GPIO needs to be driven for HDMI 5V.
 *
 * All CRU clock ungating and software reset deasserts are identical to
 * ROCK 4D as they address the same RK3576 SoC CRU registers.
 */
VOID
EFIAPI
HdmiTxIomux (
  IN UINT32  Id
  )
{
  switch (Id) {
    case 0:
      /*
       * CM5-IO carrier board: HDMI 5V is always-on; no enable GPIO required.
       * Skip the GPIO drive that ROCK 4D needs (GPIO2_PB0).
       * Add a small delay so the HDMI 5V rail (already powered) stabilizes
       * before we check HPD.
       */
      DEBUG ((DEBUG_INFO,
        "CM5-IO HdmiTxIomux: HDMI 5V always-on (no GPIO needed); continuing clock setup\n"));
      MicroSecondDelay (50 * 1000);

      /* CLKGATE_CON(61): VOP Root + VP clocks (ungate all) */
      MmioWrite32 (CRU_CLKGATE_CON(61), 0x3F0D0000 | 0x0000);

      /* CLKGATE_CON(62): DCLK_VP1, DCLK_VP2 */
      MmioWrite32 (CRU_CLKGATE_CON(62), 0x00030000 | 0x0000);

      /*
       * CLKGATE_CON(63): VO0 root clocks, plus ACLK/HCLK/PCLK_HDCP0.
       *
       * The HDCP0 clocks (bits 12/13/14) are not here for HDCP; they are in
       * PD_VO0's devicetree clock list (rk3576.dtsi:1247), and Rockchip's
       * pm-domains driver enables a domain's clocks across the power-up
       * handshake (pm-domains.c:666).  The HDCP0 bus interface sits inside
       * PD_VO0, so with those clocks gated the interconnect has nothing to
       * answer the NIU idle-exit handshake with.
       *
       * The vendor UEFI build that produces a stable picture on ROCK 4D
       * writes exactly this value here.
       */
      MmioWrite32 (CRU_CLKGATE_CON(63), 0x700B0000 | 0x0000);

      /* CLKGATE_CON(64): HDMI TX clocks */
      MmioWrite32 (CRU_CLKGATE_CON(64), 0x03800000 | 0x0000);

      /* PMU1CRU: PCLK_HDPTX_APB + CLK_HDMITXHDP + PCLK_PMUPHY_ROOT */
      MmioWrite32 (PMU1CRU_BASE + 0x800,       (BIT (1) << 16) | 0U);
      MmioWrite32 (PMU1CRU_BASE + 0x800 + 4,   (BIT (13) << 16) | 0U);
      MmioWrite32 (PMU1CRU_BASE + 0x800 + 20,  (BIT (0) << 16) | 0U);

      /* Enable HDPTX PHY analog bias + BGR */
      MmioWrite32 (0x26032000U,
        ((BIT (6) | BIT (5)) << 16) | (BIT (6) | BIT (5)));
      MicroSecondDelay (100);

      /*
       * Deassert the HDMI TX software resets.
       *
       * These three used to be CRU SOFTRST_CON22 bit 6, CON28 bit 5 and
       * CON25 bit 5, derived by taking mainline's reset *index* and applying
       * the vendor binding's ID/16 encoding to it, two incompatible
       * numbering schemes (the same mistake the HDPTX PHY resets carried;
       * see the note in DwHdmiQpLib.h).  Per rst-rk3576.c those addresses are
       * DDR and NPU reset registers, and the resets meant here are:
       *
       *   SRST_HDMITX0_REF        CRU     SOFTRST_CON64 bit 9   (:476)
       *   SRST_LINKSYM_HDMITXPHY0 CRU     SOFTRST_CON75 bit 1   (:537)
       *   SRST_HDMITXHDP          PMU1CRU SOFTRST_CON01 bit 13  (:599)
       *
       * SRST_HDMITXHDP gates the hot-plug-detect block.  CLK_HDMITXHDP is
       * ungated above; the reset was never released, which is a candidate
       * for ROCK 4D reading HPD low while DDC (a separate block) works.
       */
      MmioWrite32 (CRU_SOFTRST_CON (64), (BIT (9) << 16) | 0U);
      MmioWrite32 (CRU_SOFTRST_CON (75), (BIT (1) << 16) | 0U);
      MmioWrite32 (PMU1CRU_BASE + 0xA04, (BIT (13) << 16) | 0U);

      MicroSecondDelay (5 * 1000);
      DEBUG ((DEBUG_INFO,
        "CM5-IO HdmiTxIomux: VOP, HDMI and HDPTX APB clocks ungated, resets deasserted\n"));
      break;
    default:
      break;
  }
}

/*
 * PwmFanIoSetup / PwmFanSetSpeed: the carrier's fan header CN32.
 *
 * Sources:
 *   - ArmSoM's vendor tree (armbian/linux-rockchip rk-6.1-rkr6.1),
 *     rk3576-armsom-cm5-io.dts:48-60 and :379-382:
 *       fan: pwm-fan { pwms = <&pwm2_8ch_6 0 50000 0>;
 *                      cooling-levels = <0 50 100 150 200 255>; }
 *       &pwm2_8ch_6 { pinctrl-0 = <&pwm2m2_ch6>; }
 *     and rk3576.dtsi:6049-6051, pwm2_8ch_6: pwm@2ade6000.
 *   - rk3576-pinctrl.dtsi:2923-2926 (mainline and vendor agree):
 *     pwm2m2_ch6 is GPIO2_D6 function 13.  GPIO2 PD is IOC_GRF + 0x4058
 *     (L) / 0x405C (H) (pinctrl-rockchip.c:5449, RK3576_PIN_BANK(2, ...,
 *     0x4058)); GpioLib computes 0x4040 + (30 / 4) * 4 = 0x405C.
 *   - The carrier schematic, ArmSoM-CM5-IO-1V1_sch.pdf page 7 "FAN": net
 *     PWM2_CH6_M2/SAI3_MCLK_M2 -> R462 2K -> base of Q46 (MMBT3904, R463 47K
 *     to ground); Q46's collector pulls the base of Q45 (MMBT3904, R461 47K
 *     to 5 V via R460 2K) low; Q45's collector is CN32 pin 3 with R459 47K
 *     to 5 V.  CN32 pin 1 is VCC5V0_DEVICE_S0, pin 2 ground.
 *
 * Polarity: the two sources disagree, and the firmware does not settle it.
 *   - Read as a 4-wire-style PWM input on pin 3, the two NPN stages cancel:
 *     pin high -> Q46 on -> Q45 off -> pin 3 pulled up -> full speed.  That
 *     is "normal", and the vendor device tree says normal (flag 0) with 0 as
 *     its lowest cooling level.  Q45's base current (5 V over about 49K) is
 *     under 0.1 mA, far too little for it to switch a 2-wire fan's supply,
 *     so pin 3 has to be a signal, not a fan return.
 *   - Our own board notes (Armbian edge bring-up, 2026-10) record the fan as
 *     inverted, "PWM low = fan on".  A PWM fan held at 0% often keeps
 *     turning at its minimum speed, which would look like that.
 *
 * FAN_PWM_INVERTED is TRUE so that the firmware's default, 100%, holds the
 * pin LOW all the time.  That is the level the pin has had all along
 * without the firmware touching it (R463 pulls Q46's base low; the pad
 * resets to a GPIO input), so whichever reading is right, the fan behaves
 * exactly as before.  It only matters once "Fan Mode" in setup is not
 * Always on (Fan.asl), and the board test settles it there.
 *
 * Period 50000 ns (20 kHz), the vendor device tree's.  Linux's pwm-fan, if
 * a device tree ever has one, programs its own.
 */
#define FAN_PWM_CONTROLLER  2
#define FAN_PWM_CHANNEL     6
#define FAN_PWM_PERIOD_NS   FixedPcdGet32 (PcdPwmFanPeriodNs)
#define FAN_PWM_INVERTED    TRUE

VOID
EFIAPI
PwmFanIoSetup (
  VOID
  )
{
  /* pwm2m2_ch6: GPIO2 PD6 function 13 */
  GpioPinSetFunction (2, GPIO_PIN_PD6, 13);
}

VOID
EFIAPI
PwmFanSetSpeed (
  IN UINT32  Percentage
  )
{
  EFI_STATUS  Status;

  if (Percentage > 100) {
    Percentage = 100;
  }

  Status = Rk3576PwmStart (
             FAN_PWM_CONTROLLER,
             FAN_PWM_CHANNEL,
             FAN_PWM_PERIOD_NS,
             (UINT32)(((UINT64)FAN_PWM_PERIOD_NS * Percentage) / 100),
             FAN_PWM_INVERTED
             );
  DEBUG ((
    EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
    "CM5-IO PwmFanSetSpeed: %u%% on PWM2 ch6 (GPIO2 PD6), inverted: %r\n",
    Percentage,
    Status
    ));
}

/*
 * PlatformInitLeds: Initialize board LEDs
 *
 * CM5-IO LEDs (verified from schematic ARMSOM-CM5-IO-1V1_20240829.DSN):
 *   - GPIO0 PB4: module work LED (on CM5 module, active-high)
 *   - GPIO2 PD0: carrier green LED  net "LED_GREEN_EN / UART4_TX_M0 / I2C6_SCL_M2"
 *   - GPIO2 PD1: carrier red   LED  net "LED_RED_EN  / UART4_RX_M0 / I2C6_SDA_M2"
 *
 * Use carrier LEDs for UEFI status: green = running, red = fault.
 */
VOID
EFIAPI
PlatformInitLeds (
  VOID
  )
{
  /* Module work LED: GPIO0 PB4 */
  GpioPinWrite (0, GPIO_PIN_PB4, FALSE);
  GpioPinSetDirection (0, GPIO_PIN_PB4, GPIO_PIN_OUTPUT);

  /* Carrier green LED: GPIO2 PD0 (LED_GREEN_EN) */
  GpioPinWrite (2, GPIO_PIN_PD0, FALSE);
  GpioPinSetDirection (2, GPIO_PIN_PD0, GPIO_PIN_OUTPUT);

  /* Carrier red LED: GPIO2 PD1 (LED_RED_EN) */
  GpioPinWrite (2, GPIO_PIN_PD1, FALSE);
  GpioPinSetDirection (2, GPIO_PIN_PD1, GPIO_PIN_OUTPUT);
}

VOID
EFIAPI
PlatformSetStatusLed (
  IN BOOLEAN  Enable
  )
{
  /* Module work LED: GPIO0 PB4 active-high */
  GpioPinWrite (0, GPIO_PIN_PB4, Enable);

  /* Carrier green LED on, red LED off when running */
  GpioPinWrite (2, GPIO_PIN_PD0, Enable);
  GpioPinWrite (2, GPIO_PIN_PD1, FALSE);
}

VOID
Cm5ioAnalogAudioInit (
  VOID
  );

VOID
Cm5ioBluetoothIoInit (
  VOID
  );

/*
 * PlatformEarlyInit: Early board initialization
 * Called before driver dispatch.
 *
 * CM5-IO: Power on the SYN43752 WiFi/BT combo on the CM5 module.
 * From rk3576-armsom-cm5.dtsi:
 *   wifi-pwrseq power-off-delay-ms = 200
 *   reset-gpios = GPIO1 PC6 (active-low)  → assert = drive LOW = module held in reset
 *   To power ON wifi: deassert reset → drive GPIO1 PC6 HIGH
 *
 *   BT enable: GPIO1 PC7 (active-high, BT_REG_ON_H; vendor rk3576-armsom-cm5.dtsi
 *   wireless-bluetooth BT,power_gpio).  BT_WAKE is GPIO1 PD4 (HOST_WAKE_BT_H),
 *   the module's wake line to the host GPIO0 PB1 (BT_WAKE_HOST_H), both from
 *   the ArmSoM-CM5-1V1 schematic page 17.
 *
 * WiFi wake IRQ (GPIO0 PB0) is an INPUT only; we configure it as input here.
 *
 * The Bluetooth UART (UART4 M1) gets its pins and its 24 MHz clock from
 * Cm5ioBluetoothIoInit, for the Windows driver that binds \_SB.BTH0.  The
 * "SDIO Wi-Fi" setup option (off by default) adds PlatformSdioWifiInit
 * (Cm5ioWifi.c), called later by RK3576Dxe.
 */
VOID
EFIAPI
PlatformEarlyInit (
  VOID
  )
{
  /*
   * WiFi: deassert reset → GPIO1 PC6 HIGH.
   * mmc-pwrseq uses active-low reset polarity, so the module is in reset
   * while GPIO1 PC6 is LOW.  Drive HIGH to release reset and allow the
   * SDIO bus enumeration that follows during driver dispatch.
   */
  GpioPinWrite (1, GPIO_PIN_PC6, TRUE);
  GpioPinSetDirection (1, GPIO_PIN_PC6, GPIO_PIN_OUTPUT);

  /*
   * BT: drive GPIO1 PC7 HIGH to release BT reset / enable BT subsystem.
   * Mirrors the Linux "BT_RST_N" handling in the bluetoothd brcm driver.
   */
  GpioPinWrite (1, GPIO_PIN_PC7, TRUE);
  GpioPinSetDirection (1, GPIO_PIN_PC7, GPIO_PIN_OUTPUT);

  /* WiFi wake IRQ: GPIO0 PB0 configured as input (interrupt source for OS) */
  GpioPinSetDirection (0, GPIO_PIN_PB0, GPIO_PIN_INPUT);

  /* Bluetooth UART4 pins and clock, BT_WAKE and HOST_WAKE (Cm5ioBluetooth.c). */
  Cm5ioBluetoothIoInit ();

  DEBUG ((DEBUG_INFO, "CM5-IO PlatformEarlyInit: WiFi reset deasserted (GPIO1 PC6), "
    "BT enabled (GPIO1 PC7)\n"));

  /* The ES8388 codec's SAI1 and I2C0, for Windows (Cm5ioAudio.c). */
  if (FixedPcdGetBool (PcdAnalogAudioPreset)) {
    Cm5ioAnalogAudioInit ();
  }
}

/*
 * PlatformGetDtbFileGuid: Return GUID for embedded DTB based on compat mode.
 * GUIDs must match FILE_GUID in DeviceTree/Vendor.inf and DeviceTree/Mainline.inf.
 */
CONST EFI_GUID *
EFIAPI
PlatformGetDtbFileGuid (
  IN UINT32  CompatMode
  )
{
  STATIC CONST EFI_GUID VendorDtbFileGuid = {
    /* DeviceTree/Vendor.inf FILE_GUID: e4f5a6b7-c8d9-4e0f-1a2b-3c4d5e6f7a8b */
    0xe4f5a6b7, 0xc8d9, 0x4e0f, { 0x1a, 0x2b, 0x3c, 0x4d, 0x5e, 0x6f, 0x7a, 0x8b }
  };
  STATIC CONST EFI_GUID MainlineDtbFileGuid = {
    /* DeviceTree/Mainline.inf FILE_GUID: f5a6b7c8-d9e0-4f1a-2b3c-4d5e6f7a8b9c */
    0xf5a6b7c8, 0xd9e0, 0x4f1a, { 0x2b, 0x3c, 0x4d, 0x5e, 0x6f, 0x7a, 0x8b, 0x9c }
  };

  switch (CompatMode) {
    case FDT_COMPAT_MODE_VENDOR:
      return &VendorDtbFileGuid;
    case FDT_COMPAT_MODE_MAINLINE:
      return &MainlineDtbFileGuid;
  }

  return NULL;
}

/*
 * PlatformSdioWifiInit is in Cm5ioWifi.c.
 */
