/** @file
 *  IoLib instance for SpacemiT K3.
 *
 *  Maps IoRead8/IoWrite8 to the eSPI peripheral-channel MEM1 I/O window
 *  at PcdEspiIoBaseAddress so that drivers written against the standard
 *  IoLib API (e.g. Ps2KeyboardDxe) can access KBC ports 0x60/0x64 through
 *  the eSPI bus without modification.
 *
 *  Only IoRead8 and IoWrite8 are needed by the consumers of this library
 *  instance.  All other port-I/O functions are not supported on RISC-V and
 *  will ASSERT if called unexpectedly.  MMIO functions use direct volatile
 *  pointer access with memory fences for serialization.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/Espi.h>

//
// Must match EspiDxe.h - used only on the bare-MMIO fallback path.
//
#define ESPI_SLAVE0_INT_STS  0x70
#define ESPI_RESPONSE_INT    (BIT6 | BIT5 | BIT4)

#define KBC_DATA_PORT        0x60
#define KBC_CMD_PORT         0x64
#define KBC_STS_OBF          BIT0
#define KBC_STS_IBF          BIT1
#define KBC_REINIT_POLL_MAX  50000

STATIC SPACEMIT_K3_ESPI_PROTOCOL  *mEspi = NULL;

/**
  Cache the eSPI protocol. Retry LocateProtocol until it succeeds so an early
  probe before EspiDxe has finished does not permanently disable the path.
**/
STATIC
SPACEMIT_K3_ESPI_PROTOCOL *
EspiIoGetProtocol (
  VOID
  )
{
  EFI_STATUS  Status;

  if (mEspi != NULL) {
    return mEspi;
  }

  if (gBS == NULL) {
    return NULL;
  }

  Status = gBS->LocateProtocol (
                  &gSpacemitK3EspiProtocolGuid,
                  NULL,
                  (VOID **)&mEspi
                  );
  if (EFI_ERROR (Status)) {
    mEspi = NULL;
    return NULL;
  }

  return mEspi;
}

STATIC
VOID
EspiClearResponseErrorsMmio (
  VOID
  )
{
  UINTN  StsAddr;

  StsAddr = (UINTN)PcdGet64 (PcdEspiRegBase) + ESPI_SLAVE0_INT_STS;
  MemoryFence ();
  *(volatile UINT32 *)StsAddr = ESPI_RESPONSE_INT;
  MemoryFence ();
}

/* ------------------------------------------------------------------ */
/*  I/O port access - mapped to eSPI MEM1 I/O window                  */
/* ------------------------------------------------------------------ */

STATIC
UINT8
EspiIoRead8Once (
  IN UINTN  Port
  )
{
  SPACEMIT_K3_ESPI_PROTOCOL  *Espi;
  UINT8                      Val;
  EFI_STATUS                 Status;

  Espi = EspiIoGetProtocol ();
  if (Espi != NULL) {
    Status = Espi->IoRead8 (Espi, (UINT16)Port, &Val);
    if (!EFI_ERROR (Status)) {
      return Val;
    }
  }

  //
  // Fallback: bare MEM1 window with INT_STS clear (same as IoRead8 in EspiDxe).
  //
  EspiClearResponseErrorsMmio ();
  MemoryFence ();
  Val = *(volatile UINT8 *)(UINTN)(PcdGet64 (PcdEspiIoBaseAddress) + (UINT16)Port);
  MemoryFence ();
  return Val;
}

STATIC
VOID
EspiIoWrite8Once (
  IN UINTN  Port,
  IN UINT8  Value
  )
{
  SPACEMIT_K3_ESPI_PROTOCOL  *Espi;
  EFI_STATUS                 Status;

  Espi = EspiIoGetProtocol ();
  if (Espi != NULL) {
    Status = Espi->IoWrite8 (Espi, (UINT16)Port, Value);
    if (!EFI_ERROR (Status)) {
      return;
    }
  }

  EspiClearResponseErrorsMmio ();
  MemoryFence ();
  *(volatile UINT8 *)(UINTN)(PcdGet64 (PcdEspiIoBaseAddress) + (UINT16)Port) = Value;
  MemoryFence ();
}

/**
  After Espi Recover the 8042 endpoint may need AA self-test + CCB again.
  Best-effort; failures are silent (caller will re-read port status).
**/
STATIC
VOID
EspiIoReinit8042 (
  IN SPACEMIT_K3_ESPI_PROTOCOL  *Espi
  )
{
  UINT8       Sts;
  UINT8       Rsp;
  UINTN       Waited;
  EFI_STATUS  Status;

  Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
  if (!EFI_ERROR (Status) && ((Sts & KBC_STS_OBF) != 0)) {
    Espi->IoRead8 (Espi, KBC_DATA_PORT, &Rsp);
  }

  for (Waited = 0; Waited < KBC_REINIT_POLL_MAX; Waited++) {
    Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
    if (EFI_ERROR (Status) || (Sts == 0xFF) || ((Sts & KBC_STS_IBF) == 0)) {
      break;
    }
  }

  Espi->IoWrite8 (Espi, KBC_CMD_PORT, 0xAA);
  Rsp = 0;
  for (Waited = 0; Waited < KBC_REINIT_POLL_MAX; Waited++) {
    Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
    if (!EFI_ERROR (Status) && ((Sts & KBC_STS_OBF) != 0)) {
      Espi->IoRead8 (Espi, KBC_DATA_PORT, &Rsp);
      break;
    }
  }

  if (Rsp != 0x55) {
    DEBUG ((
      DEBUG_ERROR,
      "ESPI_IOLIB: reinit8042 AA rsp=0x%02x (want 0x55)\n",
      Rsp
      ));
    return;
  }

  for (Waited = 0; Waited < KBC_REINIT_POLL_MAX; Waited++) {
    Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
    if (!EFI_ERROR (Status) && ((Sts & KBC_STS_IBF) == 0)) {
      break;
    }
  }

  Espi->IoWrite8 (Espi, KBC_CMD_PORT, 0x60);
  for (Waited = 0; Waited < KBC_REINIT_POLL_MAX; Waited++) {
    Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
    if (!EFI_ERROR (Status) && ((Sts & KBC_STS_IBF) == 0)) {
      break;
    }
  }

  Espi->IoWrite8 (Espi, KBC_DATA_PORT, 0x67);
}

UINT8
EFIAPI
IoRead8 (
  IN UINTN  Port
  )
{
  SPACEMIT_K3_ESPI_PROTOCOL  *Espi;
  UINT8                      Val;
  EFI_STATUS                 Status;

  Val = EspiIoRead8Once (Port);

  //
  // After long DXE work the eSPI link can go stale (NO_RSP / 0xFF) even though
  // EspiSio preflight succeeded earlier. Recover once and retry KBC ports.
  //
  if ((Val == 0xFF) && ((Port == KBC_DATA_PORT) || (Port == KBC_CMD_PORT))) {
    Espi = EspiIoGetProtocol ();
    if ((Espi != NULL) && (Espi->Recover != NULL)) {
      Status = Espi->Recover (Espi);
      DEBUG ((
        DEBUG_ERROR,
        "ESPI_IOLIB: Recover after 0xFF on port=0x%x: %r\n",
        (UINT32)Port,
        Status
        ));
      if (!EFI_ERROR (Status)) {
        EspiIoReinit8042 (Espi);
        Val = EspiIoRead8Once (Port);
        if (Val == 0xFF) {
          DEBUG ((
            DEBUG_ERROR,
            "ESPI_IOLIB: port=0x%x still 0xFF after Recover/reinit\n",
            (UINT32)Port
            ));
        }
      }
    }
  }

  return Val;
}

UINT8
EFIAPI
IoWrite8 (
  IN UINTN  Port,
  IN UINT8  Value
  )
{
  EspiIoWrite8Once (Port, Value);
  return Value;
}

/* ------------------------------------------------------------------ */
/*  Wider I/O port access - not used on K3, ASSERT if called          */
/* ------------------------------------------------------------------ */

UINT16
EFIAPI
IoRead16 (
  IN UINTN  Port
  )
{
  ASSERT (FALSE);
  return 0;
}

UINT16
EFIAPI
IoWrite16 (
  IN UINTN   Port,
  IN UINT16  Value
  )
{
  ASSERT (FALSE);
  return Value;
}

UINT32
EFIAPI
IoRead32 (
  IN UINTN  Port
  )
{
  ASSERT (FALSE);
  return 0;
}

UINT32
EFIAPI
IoWrite32 (
  IN UINTN   Port,
  IN UINT32  Value
  )
{
  ASSERT (FALSE);
  return Value;
}

UINT64
EFIAPI
IoRead64 (
  IN UINTN  Port
  )
{
  ASSERT (FALSE);
  return 0;
}

UINT64
EFIAPI
IoWrite64 (
  IN UINTN   Port,
  IN UINT64  Value
  )
{
  ASSERT (FALSE);
  return Value;
}

/* ------------------------------------------------------------------ */
/*  MMIO access - direct volatile pointer access                       */
/* ------------------------------------------------------------------ */

UINT8
EFIAPI
MmioRead8 (
  IN UINTN  Address
  )
{
  UINT8  Val;

  MemoryFence ();
  Val = *(volatile UINT8 *)Address;
  MemoryFence ();
  return Val;
}

UINT8
EFIAPI
MmioWrite8 (
  IN UINTN  Address,
  IN UINT8  Value
  )
{
  MemoryFence ();
  *(volatile UINT8 *)Address = Value;
  MemoryFence ();
  return Value;
}

UINT16
EFIAPI
MmioRead16 (
  IN UINTN  Address
  )
{
  UINT16  Val;

  ASSERT ((Address & 1) == 0);
  MemoryFence ();
  Val = *(volatile UINT16 *)Address;
  MemoryFence ();
  return Val;
}

UINT16
EFIAPI
MmioWrite16 (
  IN UINTN   Address,
  IN UINT16  Value
  )
{
  ASSERT ((Address & 1) == 0);
  MemoryFence ();
  *(volatile UINT16 *)Address = Value;
  MemoryFence ();
  return Value;
}

UINT32
EFIAPI
MmioRead32 (
  IN UINTN  Address
  )
{
  UINT32  Val;

  ASSERT ((Address & 3) == 0);
  MemoryFence ();
  Val = *(volatile UINT32 *)Address;
  MemoryFence ();
  return Val;
}

UINT32
EFIAPI
MmioWrite32 (
  IN UINTN   Address,
  IN UINT32  Value
  )
{
  ASSERT ((Address & 3) == 0);
  MemoryFence ();
  *(volatile UINT32 *)Address = Value;
  MemoryFence ();
  return Value;
}

UINT64
EFIAPI
MmioRead64 (
  IN UINTN  Address
  )
{
  UINT64  Val;

  ASSERT ((Address & 7) == 0);
  MemoryFence ();
  Val = *(volatile UINT64 *)Address;
  MemoryFence ();
  return Val;
}

UINT64
EFIAPI
MmioWrite64 (
  IN UINTN   Address,
  IN UINT64  Value
  )
{
  ASSERT ((Address & 7) == 0);
  MemoryFence ();
  *(volatile UINT64 *)Address = Value;
  MemoryFence ();
  return Value;
}

/* ------------------------------------------------------------------ */
/*  FIFO I/O port access - not used on K3, ASSERT if called           */
/* ------------------------------------------------------------------ */

VOID
EFIAPI
IoReadFifo8 (
  IN UINTN  Port,
  IN UINTN  Count,
  OUT VOID  *Buffer
  )
{
  ASSERT (FALSE);
}

VOID
EFIAPI
IoWriteFifo8 (
  IN UINTN       Port,
  IN UINTN       Count,
  IN CONST VOID  *Buffer
  )
{
  ASSERT (FALSE);
}

VOID
EFIAPI
IoReadFifo16 (
  IN UINTN  Port,
  IN UINTN  Count,
  OUT VOID  *Buffer
  )
{
  ASSERT (FALSE);
}

VOID
EFIAPI
IoWriteFifo16 (
  IN UINTN       Port,
  IN UINTN       Count,
  IN CONST VOID  *Buffer
  )
{
  ASSERT (FALSE);
}

VOID
EFIAPI
IoReadFifo32 (
  IN UINTN  Port,
  IN UINTN  Count,
  OUT VOID  *Buffer
  )
{
  ASSERT (FALSE);
}

VOID
EFIAPI
IoWriteFifo32 (
  IN UINTN       Port,
  IN UINTN       Count,
  IN CONST VOID  *Buffer
  )
{
  ASSERT (FALSE);
}
