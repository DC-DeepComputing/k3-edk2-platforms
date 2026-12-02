/** @file
 *
 *  SpacemiT K3 eSPI host controller protocol.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef SPACEMIT_K3_ESPI_PROTOCOL_H_
#define SPACEMIT_K3_ESPI_PROTOCOL_H_

typedef struct _SPACEMIT_K3_ESPI_PROTOCOL SPACEMIT_K3_ESPI_PROTOCOL;

//
// Read a byte from the eSPI host I/O window at the given port offset
// (e.g. 0x66 for the EC command/status register).
//
typedef EFI_STATUS (EFIAPI *ESPI_IO_READ8)(
  IN  SPACEMIT_K3_ESPI_PROTOCOL  *This,
  IN  UINT16                     Port,
  OUT UINT8                      *Value
  );

typedef EFI_STATUS (EFIAPI *ESPI_IO_WRITE8)(
  IN  SPACEMIT_K3_ESPI_PROTOCOL  *This,
  IN  UINT16                     Port,
  IN  UINT8                      Value
  );

//
// TRUE once the eSPI link has been negotiated with the slave and the
// peripheral channel is enabled (controller ready for transactions).
//
typedef BOOLEAN (EFIAPI *ESPI_LINK_READY)(
  IN  SPACEMIT_K3_ESPI_PROTOCOL  *This
  );

//
// Re-run the controller bring-up sequence (clocks, pins, link negotiation).
//
typedef EFI_STATUS (EFIAPI *ESPI_RECOVER)(
  IN  SPACEMIT_K3_ESPI_PROTOCOL  *This
  );

//
// Return the raw 32-bit slave general capabilities word read during link
// negotiation (ESPI_SLAVE_GEN_CFG).  Zero if the slave did not respond.
//
typedef UINT32 (EFIAPI *ESPI_GET_SLAVE_CAPS)(
  IN  SPACEMIT_K3_ESPI_PROTOCOL  *This
  );

struct _SPACEMIT_K3_ESPI_PROTOCOL {
  ESPI_IO_READ8          IoRead8;
  ESPI_IO_WRITE8         IoWrite8;
  ESPI_LINK_READY        LinkReady;
  ESPI_RECOVER           Recover;
  ESPI_GET_SLAVE_CAPS    GetSlaveCaps;
};

extern EFI_GUID  gSpacemitK3EspiProtocolGuid;

#endif /* SPACEMIT_K3_ESPI_PROTOCOL_H_ */
