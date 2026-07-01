/** @file
 *
 *  SpacemiT K3 Embedded Controller (ACPI EC) access library.
 *
 *  Implements the standard ACPI EC host interface (command/status port 0x66,
 *  data port 0x62, IBF/OBF handshake) on top of the K3 eSPI host protocol.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#ifndef SPACEMIT_K3_EC_LIB_H_
#define SPACEMIT_K3_EC_LIB_H_

#include <Uefi.h>

/**
  Read the EC status register (EC_SC, port 0x66).

  @param[out] EcStatus  The 8-bit EC status (OBF/IBF/BURST/SCI_EVT...).

  @retval EFI_SUCCESS            Status read.
  @retval EFI_NOT_READY          eSPI link not ready.
  @retval EFI_DEVICE_ERROR       I/O failure.
**/
EFI_STATUS
EFIAPI
EcGetStatus (
  OUT UINT8  *EcStatus
  );

/**
  Read a byte from EC RAM at the given index (RD_EC command 0x80).

  @param[in]  Index  EC RAM offset.
  @param[out] Value  Value read.

  @retval EFI_SUCCESS      Value read.
  @retval EFI_TIMEOUT      Handshake timed out.
  @retval EFI_NOT_READY    eSPI link not ready.
**/
EFI_STATUS
EFIAPI
EcRead (
  IN  UINT8  Index,
  OUT UINT8  *Value
  );

/**
  Write a byte to EC RAM at the given index (WR_EC command 0x81).

  @param[in] Index  EC RAM offset.
  @param[in] Value  Value to write.

  @retval EFI_SUCCESS      Value written.
  @retval EFI_TIMEOUT      Handshake timed out.
  @retval EFI_NOT_READY    eSPI link not ready.
**/
EFI_STATUS
EFIAPI
EcWrite (
  IN UINT8  Index,
  IN UINT8  Value
  );

/**
  Query the EC for a pending event (QR_EC command 0x84).

  @param[out] QueryValue  The returned _Qxx event number (0 if none).

  @retval EFI_SUCCESS      Query completed.
  @retval EFI_TIMEOUT      Handshake timed out.
  @retval EFI_NOT_READY    eSPI link not ready.
**/
EFI_STATUS
EFIAPI
EcQuery (
  OUT UINT8  *QueryValue
  );

/**
  Enable the EC ACPI OpRegion mode (OEM ACPI command 0xAA).

  The CSCE2010 only refreshes its ACPI OpRegion shared space (battery, thermal,
  version at offset 0x00, ...) once ACPI mode has been entered. In a pre-OS
  environment nothing sends this, so reads of the OpRegion return stale/zero
  data. Call this once before relying on RD_EC of OpRegion fields.

  @retval EFI_SUCCESS      Command issued.
  @retval EFI_NOT_READY    eSPI link not ready.
  @retval EFI_NO_RESPONSE  EC_SC floating (0xFF), EC not answering.
**/
EFI_STATUS
EFIAPI
EcAcpiEnable (
  VOID
  );

/**
  Read the EC firmware version via the OEM ACPI command 0x90 ("Get EC Version").

  Unlike EcRead(0x00) (which only returns a meaningful value after ACPI mode is
  entered and the OpRegion has been refreshed), command 0x90 is serviced
  directly by the EC and returns the version unconditionally.

  @param[out] Major  EC main version byte.
  @param[out] Minor  EC sub version byte.

  @retval EFI_SUCCESS      Version read (Major.Minor valid).
  @retval EFI_TIMEOUT      Handshake timed out.
  @retval EFI_NOT_READY    eSPI link not ready.
  @retval EFI_NO_RESPONSE  EC_SC floating (0xFF), EC not answering.
**/
EFI_STATUS
EFIAPI
EcGetVersion (
  OUT UINT8  *Major,
  OUT UINT8  *Minor
  );

#endif /* SPACEMIT_K3_EC_LIB_H_ */
