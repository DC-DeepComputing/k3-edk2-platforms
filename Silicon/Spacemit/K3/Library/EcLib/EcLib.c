/** @file
 *
 *  SpacemiT K3 Embedded Controller (ACPI EC) access library.
 *
 *  Standard ACPI EC host interface over the K3 eSPI host protocol:
 *    - EC_SC  (status/command) at port 0x66
 *    - EC_DATA (data)           at port 0x62
 *  Transactions use the IBF/OBF handshake, mirroring the Linux acpi/ec.c flow.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/EcLib.h>
#include <Protocol/Espi.h>

//
// EC host port offsets (within the eSPI I/O window).
//
#define EC_SC_PORT    0x66  // command / status
#define EC_DATA_PORT  0x62  // data

//
// EC_SC status bits.
//
#define EC_FLAG_OBF      BIT0   // output buffer full
#define EC_FLAG_IBF      BIT1   // input buffer full
#define EC_FLAG_BURST    BIT4
#define EC_FLAG_SCI_EVT  BIT5

//
// EC commands.
//
#define EC_CMD_READ       0x80
#define EC_CMD_WRITE      0x81
#define EC_CMD_BURST_EN   0x82
#define EC_CMD_BURST_DIS  0x83
#define EC_CMD_QUERY      0x84

//
// OEM ACPI commands (CSCE2010 board firmware, csec/oem_acpi.c).
//
#define EC_CMD_OEM_ACPI_ENABLE  0xAA   // enter ACPI OpRegion mode (no response)
#define EC_CMD_OEM_GET_VERSION  0x90   // returns 2 bytes: major, sub

#define EC_HANDSHAKE_TIMEOUT_US  500000
#define EC_POLL_STEP_US          10

STATIC SPACEMIT_K3_ESPI_PROTOCOL  *mEspi = NULL;

/**
  Locate (and cache) the eSPI host protocol.
**/
STATIC
EFI_STATUS
EcEnsureEspi (
  VOID
  )
{
  EFI_STATUS  Status;

  if (mEspi != NULL) {
    return EFI_SUCCESS;
  }

  Status = gBS->LocateProtocol (
                  &gSpacemitK3EspiProtocolGuid,
                  NULL,
                  (VOID **)&mEspi
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: LocateProtocol(eSPI) failed: %r\n", Status));
    return Status;
  }

  if (!mEspi->LinkReady (mEspi)) {
    DEBUG ((DEBUG_WARN, "EcLib: eSPI link not ready (master-only)\n"));
    mEspi = NULL;
    return EFI_NOT_READY;
  }

  DEBUG ((DEBUG_INFO, "EcLib: eSPI protocol located, link ready\n"));
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EcReadStatus (
  OUT UINT8  *EcStatus
  )
{
  return mEspi->IoRead8 (mEspi, EC_SC_PORT, EcStatus);
}

//
// Wait until EC_SC has the masked bit(s) at the desired level.
//
STATIC
EFI_STATUS
EcWaitStatus (
  IN UINT8    Mask,
  IN BOOLEAN  Set
  )
{
  UINTN       Waited;
  UINT8       EcStatus;
  EFI_STATUS  Status;

  EcStatus = 0;
  DEBUG ((
    DEBUG_VERBOSE,
    "EcLib: WaitStatus enter mask=0x%02x want=%a\n",
    Mask,
    Set ? "set" : "clear"
    ));

  for (Waited = 0; Waited < EC_HANDSHAKE_TIMEOUT_US; Waited += EC_POLL_STEP_US) {
    Status = EcReadStatus (&EcStatus);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "EcLib: WaitStatus read failed at %dus: %r\n",
        Waited,
        Status
        ));
      return Status;
    }

    //
    // A status of 0xFF is a floating / undriven read: the EC is not answering
    // the eSPI peripheral-channel I/O cycle (no device, or its ACPI-EC endpoint
    // is not being serviced). It is never a valid EC_SC value (reserved bits
    // 2/6/7 cannot all be set), and the handshake can never progress. Bail out
    // immediately instead of spinning the full timeout (which, combined with the
    // per-read eSPI watchdog stall, otherwise looks like a multi-second hang).
    //
    if (EcStatus == 0xFF) {
      DEBUG ((
        DEBUG_ERROR,
        "EcLib: WaitStatus EC_SC=0xFF at %dus - EC not responding on "
        "eSPI PC channel\n",
        Waited
        ));
      return EFI_NO_RESPONSE;
    }

    if (Set) {
      if ((EcStatus & Mask) == Mask) {
        DEBUG ((
          DEBUG_VERBOSE,
          "EcLib: WaitStatus ok (set) after %dus EC_SC=0x%02x\n",
          Waited,
          EcStatus
          ));
        return EFI_SUCCESS;
      }
    } else {
      if ((EcStatus & Mask) == 0) {
        DEBUG ((
          DEBUG_VERBOSE,
          "EcLib: WaitStatus ok (clear) after %dus EC_SC=0x%02x\n",
          Waited,
          EcStatus
          ));
        return EFI_SUCCESS;
      }
    }

    MicroSecondDelay (EC_POLL_STEP_US);
  }

  DEBUG ((
    DEBUG_ERROR,
    "EcLib: WaitStatus TIMEOUT mask=0x%02x want=%a last EC_SC=0x%02x\n",
    Mask,
    Set ? "set" : "clear",
    EcStatus
    ));
  return EFI_TIMEOUT;
}

STATIC
EFI_STATUS
EcWriteCmd (
  IN UINT8  Cmd
  )
{
  EFI_STATUS  Status;

  Status = EcWaitStatus (EC_FLAG_IBF, FALSE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return mEspi->IoWrite8 (mEspi, EC_SC_PORT, Cmd);
}

STATIC
EFI_STATUS
EcWriteData (
  IN UINT8  Data
  )
{
  EFI_STATUS  Status;

  Status = EcWaitStatus (EC_FLAG_IBF, FALSE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return mEspi->IoWrite8 (mEspi, EC_DATA_PORT, Data);
}

STATIC
EFI_STATUS
EcReadData (
  OUT UINT8  *Data
  )
{
  EFI_STATUS  Status;

  Status = EcWaitStatus (EC_FLAG_OBF, TRUE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return mEspi->IoRead8 (mEspi, EC_DATA_PORT, Data);
}

EFI_STATUS
EFIAPI
EcGetStatus (
  OUT UINT8  *EcStatus
  )
{
  EFI_STATUS  Status;

  if (EcStatus == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = EcEnsureEspi ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return EcReadStatus (EcStatus);
}

EFI_STATUS
EFIAPI
EcRead (
  IN  UINT8  Index,
  OUT UINT8  *Value
  )
{
  EFI_STATUS  Status;

  if (Value == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  DEBUG ((DEBUG_VERBOSE, "EcLib: EcRead(0x%02x) enter\n", Index));

  Status = EcEnsureEspi ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: EcRead EnsureEspi failed: %r\n", Status));
    return Status;
  }

  DEBUG ((DEBUG_VERBOSE, "EcLib: EcRead -> WriteCmd(RD_EC 0x80)\n"));
  Status = EcWriteCmd (EC_CMD_READ);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: EcRead WriteCmd failed: %r\n", Status));
    return Status;
  }

  DEBUG ((DEBUG_VERBOSE, "EcLib: EcRead -> WriteData(index 0x%02x)\n", Index));
  Status = EcWriteData (Index);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: EcRead WriteData failed: %r\n", Status));
    return Status;
  }

  DEBUG ((DEBUG_VERBOSE, "EcLib: EcRead -> ReadData\n"));
  Status = EcReadData (Value);
  DEBUG ((
    DEBUG_VERBOSE,
    "EcLib: EcRead done: %r value=0x%02x\n",
    Status,
    EFI_ERROR (Status) ? 0xFF : *Value
    ));
  return Status;
}

EFI_STATUS
EFIAPI
EcWrite (
  IN UINT8  Index,
  IN UINT8  Value
  )
{
  EFI_STATUS  Status;

  Status = EcEnsureEspi ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EcWriteCmd (EC_CMD_WRITE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EcWriteData (Index);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return EcWriteData (Value);
}

EFI_STATUS
EFIAPI
EcQuery (
  OUT UINT8  *QueryValue
  )
{
  EFI_STATUS  Status;

  if (QueryValue == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = EcEnsureEspi ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EcWriteCmd (EC_CMD_QUERY);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return EcReadData (QueryValue);
}

EFI_STATUS
EFIAPI
EcAcpiEnable (
  VOID
  )
{
  EFI_STATUS  Status;

  Status = EcEnsureEspi ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // OEM ACPI-enable (0xAA) takes no data and returns no completion byte; it
  // only flips the EC's internal ACPI-mode flag so the OpRegion task starts
  // refreshing shared space.
  //
  DEBUG ((DEBUG_INFO, "EcLib: EcAcpiEnable -> WriteCmd(0xAA)\n"));
  return EcWriteCmd (EC_CMD_OEM_ACPI_ENABLE);
}

EFI_STATUS
EFIAPI
EcGetVersion (
  OUT UINT8  *Major,
  OUT UINT8  *Minor
  )
{
  EFI_STATUS  Status;

  if ((Major == NULL) || (Minor == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  Status = EcEnsureEspi ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: EcGetVersion EnsureEspi failed: %r\n", Status));
    return Status;
  }

  //
  // OEM "Get EC Version" (0x90): pure command, no attached data. The EC pushes
  // two response bytes (major first, then sub) which we drain with the standard
  // OBF handshake.
  //
  DEBUG ((DEBUG_INFO, "EcLib: EcGetVersion -> WriteCmd(0x90)\n"));
  Status = EcWriteCmd (EC_CMD_OEM_GET_VERSION);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: EcGetVersion WriteCmd failed: %r\n", Status));
    return Status;
  }

  Status = EcReadData (Major);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: EcGetVersion read major failed: %r\n", Status));
    return Status;
  }

  Status = EcReadData (Minor);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "EcLib: EcGetVersion read sub failed: %r\n", Status));
    return Status;
  }

  DEBUG ((DEBUG_INFO, "EcLib: EcGetVersion done: V%02x.%02x\n", *Major, *Minor));
  return EFI_SUCCESS;
}
