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

#include <Base.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>

/* ------------------------------------------------------------------ */
/*  I/O port access — mapped to eSPI MEM1 I/O window                  */
/* ------------------------------------------------------------------ */

UINT8
EFIAPI
IoRead8 (
  IN UINTN  Port
  )
{
  UINT8  Val;

  MemoryFence ();
  Val = *(volatile UINT8 *)(UINTN)(PcdGet64 (PcdEspiIoBaseAddress) + (UINT16)Port);
  MemoryFence ();
  return Val;
}

UINT8
EFIAPI
IoWrite8 (
  IN UINTN  Port,
  IN UINT8  Value
  )
{
  MemoryFence ();
  *(volatile UINT8 *)(UINTN)(PcdGet64 (PcdEspiIoBaseAddress) + (UINT16)Port) = Value;
  MemoryFence ();
  return Value;
}

/* ------------------------------------------------------------------ */
/*  Wider I/O port access — not used on K3, ASSERT if called          */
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
/*  MMIO access — direct volatile pointer access                       */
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
/*  FIFO I/O port access — not used on K3, ASSERT if called           */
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
