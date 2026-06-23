/** @file
 *
 *  SpacemiT K3 eSPI host controller DXE driver - register and type definitions.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef SPACEMIT_K3_ESPI_DXE_H_
#define SPACEMIT_K3_ESPI_DXE_H_

#include <Uefi.h>
#include <Protocol/Espi.h>

//
// Controller register offsets (relative to PcdEspiRegBase).
//
#define ESPI_DN_TXHDR           0x00
#define ESPI_MASTER_CAP         0x2c
#define ESPI_GLOBAL_CONTROL_0   0x30
#define ESPI_GLOBAL_CONTROL_1   0x34
#define ESPI_PR_BASE_ADDR_MEM0  0x38
#define ESPI_PR_BASE_ADDR_MEM1  0x3c
#define ESPI_SLAVE0_CONFIG      0x68
#define ESPI_SLAVE0_INT_EN      0x6c
#define ESPI_SLAVE0_INT_STS     0x70

//
// Downstream command register (ESPI_DN_TXHDR low byte).
//
#define ESPI_DNCMD_TYPE_MASK  (0x7U << 0)
#define ESPI_DNCMD_EN         BIT3

#define ESPI_DNCMD_SET_CONFIGURATION  0x00
#define ESPI_DNCMD_GET_CONFIGURATION  0x01
#define ESPI_DNCMD_IN_BAND_RESET      0x02

//
// SLAVE0_INT_STS bits.
//
#define ESPI_DNCMD_INT           BIT28
#define ESPI_PROTOCOL_ERR_INT    BIT15
#define ESPI_RXFLASH_OFLOW_INT   BIT14
#define ESPI_RXMSG_OFLOW_INT     BIT13
#define ESPI_RXOOB_OFLOW_INT     BIT12
#define ESPI_ILLEGAL_LEN_INT     BIT11
#define ESPI_ILLEGAL_TAG_INT     BIT10
#define ESPI_UNSUCSS_CPL_INT     BIT9
#define ESPI_INVALID_CT_RSP_INT  BIT8
#define ESPI_UNKNOWN_RSP_INT     BIT7
#define ESPI_NON_FATAL_INT       BIT6
#define ESPI_FATAL_ERR_INT       BIT5
#define ESPI_NO_RSP_INT          BIT4
#define ESPI_CRC_ERR_INT         BIT2
#define ESPI_WAIT_TIMEOUT_INT    BIT1
#define ESPI_BUS_ERR_INT         BIT0

#define ESPI_PROTOCOL_INT  (ESPI_PROTOCOL_ERR_INT | ESPI_RXFLASH_OFLOW_INT | \
                            ESPI_RXMSG_OFLOW_INT | ESPI_RXOOB_OFLOW_INT |    \
                            ESPI_ILLEGAL_LEN_INT | ESPI_ILLEGAL_TAG_INT |   \
                            ESPI_UNSUCSS_CPL_INT | ESPI_INVALID_CT_RSP_INT | \
                            ESPI_UNKNOWN_RSP_INT | ESPI_CRC_ERR_INT |       \
                            ESPI_WAIT_TIMEOUT_INT | ESPI_BUS_ERR_INT)
#define ESPI_RESPONSE_INT  (ESPI_NON_FATAL_INT | ESPI_FATAL_ERR_INT | ESPI_NO_RSP_INT)
#define ESPI_ALL_INT       0xFFFFFFFFU

//
// GLOBAL_CONTROL_0 (watchdog) / GLOBAL_CONTROL_1 (reset) bits.
//
#define ESPI_CONTROL_WATCHDOG_EN        BIT0
#define ESPI_CONTROL_WATCHDOG_CNT_MASK  (0xFFFFU << 8)
#define ESPI_MST_STOP_EN                BIT3
#define ESPI_ESPI_RSTN                  BIT5
#define ESPI_SW_RST                     BIT0

//
// SLAVE0_CONFIG bits.
//
#define ESPI_CRC_CHECK_EN          BIT31
#define ESPI_ALERT_MODE_SEL        BIT30
#define ESPI_IO_MODE_SEL_MASK      (0x3U << 28)
#define ESPI_CLK_FREQ_SEL_MASK     (0x7U << 25)
#define ESPI_PR_CHANNEL_ENABLE     BIT3
#define ESPI_VW_CHANNEL_ENABLE     BIT2
#define ESPI_OOB_CHANNEL_ENABLE    BIT1
#define ESPI_FLASH_CHANNEL_ENABLE  BIT0

//
// Slave configuration register addresses (carried in command header).
//
#define ESPI_SLAVE_GEN_CFG    0x08
#define ESPI_SLAVE_PERI_CFG   0x10
#define ESPI_SLAVE_VWIRE_CFG  0x20
#define ESPI_SLAVE_OOB_CFG    0x30
#define ESPI_SLAVE_FLASH_CFG  0x40

//
// Slave general-configuration (capabilities) bit fields.
//
#define ESPI_GEN_CRC_ENABLE            BIT31
#define ESPI_GEN_ALERT_MODE_PIN        BIT28
#define ESPI_GEN_IO_MODE_SUP_MASK      (0x3U << 24)
#define ESPI_GEN_OPEN_DRAIN_ALERT_SEL  BIT23
#define ESPI_GEN_OPEN_DRAIN_ALERT_SUP  BIT19
#define ESPI_GEN_OP_FREQ_SUP_MASK      (0x7U << 16)
#define ESPI_GEN_OP_FREQ_SEL_MASK      (0x7U << 20)
#define ESPI_GEN_IO_MODE_SEL_MASK      (0x3U << 26)
#define ESPI_GEN_FLASH_CHAN_SUP        BIT3
#define ESPI_GEN_OOB_CHAN_SUP          BIT2
#define ESPI_GEN_VWIRE_CHAN_SUP        BIT1
#define ESPI_GEN_PERI_CHAN_SUP         BIT0

#define ESPI_GEN_IO_MODE_SINGLE  0x0
#define ESPI_GEN_OP_FREQ_20MHZ   0x0
#define ESPI_GEN_OP_FREQ_25MHZ   0x1
#define ESPI_GEN_OP_FREQ_33MHZ   0x2
#define ESPI_GEN_OP_FREQ_50MHZ   0x3
#define ESPI_GEN_OP_FREQ_66MHZ   0x4

//
// Channel enable payloads (written to the per-channel slave config registers).
//
#define ESPI_ENABLE_PR_CHANNEL     0x1115
#define ESPI_ENABLE_VW_CHANNEL     0x70701
#define ESPI_ENABLE_OOB_CHANNEL    0x111
#define ESPI_ENABLE_FLASH_CHANNEL  0x11125

#define ESPI_CFG_TIMEOUT_US      50000
#define ESPI_TX_IDLE_TIMEOUT_US  1000

//
// eSPI pin group name registered by PinCtrlDxe (espi0_grp).
//
#define ESPI_PINCTRL_GROUP_NAME  "espi0_grp"
//
// eSPI clock name registered by ClockDxe.
//
#define ESPI_CLOCK_NAME  "ESPI"

typedef struct {
  SPACEMIT_K3_ESPI_PROTOCOL    Protocol;
  UINTN                        RegBase;
  UINTN                        IoBase;
  UINT64                       IoSize;
  UINT64                       ShmPhys;
  UINT64                       ShmSize;
  UINT64                       IoPhys;
  UINT32                       OpFreqMhz;
  UINT32                       WatchdogTimeout;
  UINT32                       IoMode;
  BOOLEAN                      CrcEnable;
  BOOLEAN                      AlertPinMode;
  BOOLEAN                      AlertOpenDrain;
  BOOLEAN                      EnablePeri;
  BOOLEAN                      EnableVwire;
  BOOLEAN                      EnableOob;
  BOOLEAN                      EnableFlash;
  BOOLEAN                      AutoGating;
  BOOLEAN                      SlaveReady;
  UINT32                       SlaveCaps;
} ESPI_PRIVATE_DATA;

#define ESPI_PRIVATE_FROM_PROTOCOL(a)  BASE_CR (a, ESPI_PRIVATE_DATA, Protocol)

#endif /* SPACEMIT_K3_ESPI_DXE_H_ */
