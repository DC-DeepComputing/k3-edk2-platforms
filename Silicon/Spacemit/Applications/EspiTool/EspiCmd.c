/** @file
 *  K3 EC tool for UEFI Shell (ectool).
 *
 *  Subcommand names follow the U-Boot crosec convention where applicable.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/ShellCommandLib.h>
#include <Library/ShellLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/EcLib.h>
#include <Protocol/Espi.h>

CONST CHAR16  gShellEctoolFileName[] = L"ShellCommand";
EFI_HANDLE    gShellEctoolHiiHandle  = NULL;

extern unsigned char  UefiShellEctoolLibStrings[];

CONST CHAR16 *EFIAPI
ShellCommandGetManFileNameEctool (
  VOID
  );

STATIC CONST CHAR16 *CONST  mFreqStr[] = {
  L"20MHz", L"25MHz", L"33MHz", L"50MHz", L"66MHz", L"?", L"?", L"?"
};
STATIC CONST CHAR16 *CONST  mIoStr[] = { L"single", L"dual", L"quad", L"?" };

STATIC VOID
PrintUsage (
  VOID
  )
{
  Print (L"Usage:\r\n");
  Print (L"  ectool version                       EC firmware version\r\n");
  Print (L"  ectool acpienable                    enter EC ACPI mode\r\n");
  Print (L"  ectool ioread  <port>                read byte from eSPI IO window\r\n");
  Print (L"  ectool iowrite <port> <val>           write byte to eSPI IO window\r\n");
  Print (L"  ectool ecstatus                      EC_SC (0x66) decode\r\n");
  Print (L"  ectool ecread  <offset> <length>     read EC RAM bytes, hex dump\r\n");
  Print (L"  ectool ecwrite <offset> <b0> [b1...] write bytes to EC RAM\r\n");
  Print (L"  ectool caps                          eSPI slave capabilities\r\n");
}

/* version / acpienable / ecquery ------------------------------------------ */
STATIC SHELL_STATUS
CmdVersion (
  VOID
  )
{
  EFI_STATUS  Status;
  UINT8       Major;
  UINT8       Minor;

  //
  // Read the EC version via the OEM ACPI command 0x90 ("Get EC Version").
  // This is serviced by the EC directly and does not depend on ACPI-mode /
  // OpRegion having been populated, unlike RD_EC(0x00).
  //
  Print (L"[ectool] version: sending ACPI cmd 0x90 (Get EC Version)...\r\n");
  Status = EcGetVersion (&Major, &Minor);
  if (EFI_ERROR (Status)) {
    Print (L"EcGetVersion failed: %r\r\n", Status);
    return SHELL_ABORTED;
  }

  Print (L"EC version: V%02x.%02x\r\n", Major, Minor);
  return SHELL_SUCCESS;
}

/* acpienable -------------------------------------------------------------- */
STATIC SHELL_STATUS
CmdAcpiEnable (
  VOID
  )
{
  EFI_STATUS  Status;

  Print (L"[ectool] acpienable: sending ACPI cmd 0xAA (ACPI mode enable)...\r\n");
  Status = EcAcpiEnable ();
  if (EFI_ERROR (Status)) {
    Print (L"EcAcpiEnable failed: %r\r\n", Status);
    return SHELL_ABORTED;
  }

  Print (L"ACPI mode enabled (OpRegion / RD_EC fields now refreshed by EC)\r\n");
  return SHELL_SUCCESS;
}

/* ioread / iowrite --------------------------------------------------------- */
STATIC SHELL_STATUS
CmdIoRead (
  IN CONST CHAR16  *PortStr
  )
{
  EFI_STATUS                 Status;
  SPACEMIT_K3_ESPI_PROTOCOL  *Espi;
  UINTN                      Port;
  UINT8                      Val;

  if (PortStr == NULL) {
    Print (L"ioread requires <port>\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Port = ShellStrToUintn (PortStr);
  if (Port > 0xFFFF) {
    Print (L"port out of range\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Status = gBS->LocateProtocol (&gSpacemitK3EspiProtocolGuid, NULL, (VOID **)&Espi);
  if (EFI_ERROR (Status)) {
    Print (L"eSPI protocol not found\r\n");
    return SHELL_NOT_FOUND;
  }

  Status = Espi->IoRead8 (Espi, (UINT16)Port, &Val);
  if (EFI_ERROR (Status)) {
    Print (L"IoRead8 failed: %r\r\n", Status);
    return SHELL_ABORTED;
  }

  Print (L"IO[0x%04x] = 0x%02x\r\n", (UINT16)Port, Val);
  return SHELL_SUCCESS;
}

STATIC SHELL_STATUS
CmdIoWrite (
  IN CONST CHAR16  *PortStr,
  IN CONST CHAR16  *ValStr
  )
{
  EFI_STATUS                 Status;
  SPACEMIT_K3_ESPI_PROTOCOL  *Espi;
  UINTN                      Port;
  UINTN                      Val;

  if ((PortStr == NULL) || (ValStr == NULL)) {
    Print (L"iowrite requires <port> <value>\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Port = ShellStrToUintn (PortStr);
  Val  = ShellStrToUintn (ValStr);
  if (Port > 0xFFFF) {
    Print (L"port out of range\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  if (Val > 0xFF) {
    Print (L"value out of range (0x00-0xFF)\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Status = gBS->LocateProtocol (&gSpacemitK3EspiProtocolGuid, NULL, (VOID **)&Espi);
  if (EFI_ERROR (Status)) {
    Print (L"eSPI protocol not found\r\n");
    return SHELL_NOT_FOUND;
  }

  Status = Espi->IoWrite8 (Espi, (UINT16)Port, (UINT8)Val);
  if (EFI_ERROR (Status)) {
    Print (L"IoWrite8 failed: %r\r\n", Status);
    return SHELL_ABORTED;
  }

  Print (L"IO[0x%04x] <- 0x%02x  OK\r\n", (UINT16)Port, (UINT8)Val);
  return SHELL_SUCCESS;
}

/* ecstatus / ecread / ecwrite --------------------------------------------- */
STATIC SHELL_STATUS
CmdEcStatus (
  VOID
  )
{
  EFI_STATUS  Status;
  UINT8       EcSc;

  Status = EcGetStatus (&EcSc);
  if (EFI_ERROR (Status)) {
    Print (L"EcGetStatus failed: %r\r\n", Status);
    return SHELL_ABORTED;
  }

  Print (
    L"EC_SC (0x66) = 0x%02x  [OBF=%d IBF=%d BURST=%d SCI_EVT=%d]\r\n",
    EcSc,
    (EcSc>>0)&1,
    (EcSc>>1)&1,
    (EcSc>>4)&1,
    (EcSc>>5)&1
    );
  return SHELL_SUCCESS;
}

STATIC SHELL_STATUS
CmdEcRead (
  IN CONST CHAR16  *OffsetStr,
  IN CONST CHAR16  *LenStr
  )
{
  EFI_STATUS  Status;
  UINTN       Offset;
  UINTN       Length;
  UINT8       Buf[256];
  UINTN       i;
  UINTN       Row;
  UINTN       Col;
  UINTN       RowLen;

  if ((OffsetStr == NULL) || (LenStr == NULL)) {
    Print (L"ecread requires <offset> <length>\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Offset = ShellStrToUintn (OffsetStr);
  Length = ShellStrToUintn (LenStr);
  if (Offset > 0xFF) {
    Print (L"offset out of range\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  if ((Length == 0) || (Length > 256)) {
    Print (L"length must be 1-256\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  if ((Offset + Length) > 256) {
    Print (L"offset+length exceeds EC RAM\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  //
  // Read bytes sequentially using RD_EC (0x80). The eSPI PC-channel I/O
  // transactions are always 1 byte wide here; the driver handles the
  // 1/2/4-byte eSPI framing internally for each EcRead call.
  //
  for (i = 0; i < Length; i++) {
    Status = EcRead ((UINT8)(Offset + i), &Buf[i]);
    if (EFI_ERROR (Status)) {
      Print (L"EcRead(0x%02x) failed: %r\r\n", (UINT8)(Offset + i), Status);
      return SHELL_ABORTED;
    }
  }

  // Hex dump: 16 bytes per row.
  for (Row = 0; Row < Length; Row += 16) {
    RowLen = (Length - Row < 16) ? (Length - Row) : 16;
    Print (L"  %02x:", (UINT8)(Offset + Row));
    for (Col = 0; Col < RowLen; Col++) {
      if (Col == 8) {
        Print (L" ");
      }

      Print (L" %02x", Buf[Row + Col]);
    }

    for (Col = RowLen; Col < 16; Col++) {
      if (Col == 8) {
        Print (L" ");
      }

      Print (L"   ");
    }

    Print (L"  |");
    for (Col = 0; Col < RowLen; Col++) {
      UINT8  c = Buf[Row + Col];
      Print (L"%c", ((c >= 0x20) && (c < 0x7F)) ? (CHAR16)c : L'.');
    }

    Print (L"|\r\n");
  }

  return SHELL_SUCCESS;
}

STATIC SHELL_STATUS
CmdEcWrite (
  IN LIST_ENTRY  *Package
  )
{
  EFI_STATUS    Status;
  CONST CHAR16  *OffsetStr;
  CONST CHAR16  *ByteStr;
  UINTN         Offset;
  UINTN         ByteVal;
  UINTN         Idx;
  UINTN         Count;

  OffsetStr = ShellCommandLineGetRawValue (Package, 2);
  if (OffsetStr == NULL) {
    Print (L"ecwrite requires <offset> <byte0> [byte1...]\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Offset = ShellStrToUintn (OffsetStr);
  if (Offset > 0xFF) {
    Print (L"offset out of range\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Count = 0;
  for (Idx = 3; ; Idx++) {
    ByteStr = ShellCommandLineGetRawValue (Package, Idx);
    if (ByteStr == NULL) {
      break;
    }

    ByteVal = ShellStrToUintn (ByteStr);
    if (ByteVal > 0xFF) {
      Print (L"byte value out of range at arg %d\r\n", Idx - 2);
      return SHELL_INVALID_PARAMETER;
    }

    if ((Offset + Count) > 0xFF) {
      Print (L"write exceeds EC RAM boundary\r\n");
      return SHELL_INVALID_PARAMETER;
    }

    Status = EcWrite ((UINT8)(Offset + Count), (UINT8)ByteVal);
    if (EFI_ERROR (Status)) {
      Print (L"EcWrite(0x%02x) failed: %r\r\n", (UINT8)(Offset + Count), Status);
      return SHELL_ABORTED;
    }

    Count++;
  }

  if (Count == 0) {
    Print (L"ecwrite requires at least one byte value\r\n");
    return SHELL_INVALID_PARAMETER;
  }

  Print (L"written %d byte(s) at EC[0x%02x]\r\n", Count, (UINT8)Offset);
  return SHELL_SUCCESS;
}

/* caps -------------------------------------------------------------------- */
STATIC SHELL_STATUS
CmdCaps (
  VOID
  )
{
  EFI_STATUS                 Status;
  SPACEMIT_K3_ESPI_PROTOCOL  *Espi;
  UINT32                     Caps;

  Status = gBS->LocateProtocol (&gSpacemitK3EspiProtocolGuid, NULL, (VOID **)&Espi);
  if (EFI_ERROR (Status)) {
    Print (L"eSPI protocol not found (%r)\r\n", Status);
    return SHELL_NOT_FOUND;
  }

  Caps = Espi->GetSlaveCaps (Espi);
  Print (L"Slave caps raw  : 0x%08x\r\n", Caps);
  if (Caps == 0) {
    Print (L"(slave did not respond)\r\n");
    return SHELL_SUCCESS;
  }

  Print (L"CRC support     : %s\r\n", (Caps>>31)&1 ? L"yes" : L"no");
  Print (L"IO mode sel/sup : %s / %s\r\n", mIoStr[(Caps>>26)&3], mIoStr[(Caps>>24)&3]);
  Print (L"Op freq sel/sup : %s / %s\r\n", mFreqStr[(Caps>>20)&7], mFreqStr[(Caps>>16)&7]);
  Print (
    L"Channels        : PR=%d VW=%d OOB=%d Flash=%d\r\n",
    Caps&1,
    (Caps>>1)&1,
    (Caps>>2)&1,
    (Caps>>3)&1
    );
  return SHELL_SUCCESS;
}

/* dispatcher -------------------------------------------------------------- */
STATIC SHELL_STATUS EFIAPI
ShellCommandRunEctool (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  LIST_ENTRY    *Package;
  CHAR16        *ProblemParam;
  CONST CHAR16  *Cmd;
  EFI_STATUS    Status;
  SHELL_STATUS  Result;

  Status = ShellCommandLineParse (EmptyParamList, &Package, &ProblemParam, TRUE);
  if (EFI_ERROR (Status)) {
    Print (L"Parameter error: %s\r\n", ProblemParam);
    FreePool (ProblemParam);
    return SHELL_INVALID_PARAMETER;
  }

  Cmd = ShellCommandLineGetRawValue (Package, 1);
  if (Cmd == NULL) {
    PrintUsage ();
    ShellCommandLineFreeVarList (Package);
    return SHELL_INVALID_PARAMETER;
  }

  if (StrCmp (Cmd, L"version")    == 0) {
    Result = CmdVersion ();
  } else if (StrCmp (Cmd, L"acpienable") == 0) {
    Result = CmdAcpiEnable ();
  } else if (StrCmp (Cmd, L"ioread")     == 0) {
    Result = CmdIoRead (ShellCommandLineGetRawValue (Package, 2));
  } else if (StrCmp (Cmd, L"iowrite")    == 0) {
    Result = CmdIoWrite (ShellCommandLineGetRawValue (Package, 2), ShellCommandLineGetRawValue (Package, 3));
  } else if (StrCmp (Cmd, L"ecstatus")   == 0) {
    Result = CmdEcStatus ();
  } else if (StrCmp (Cmd, L"ecread")     == 0) {
    Result = CmdEcRead (ShellCommandLineGetRawValue (Package, 2), ShellCommandLineGetRawValue (Package, 3));
  } else if (StrCmp (Cmd, L"ecwrite")    == 0) {
    Result = CmdEcWrite (Package);
  } else if (StrCmp (Cmd, L"caps")       == 0) {
    Result = CmdCaps ();
  } else {
    Print (L"Unknown: %s\r\n", Cmd);
    PrintUsage ();
    Result = SHELL_INVALID_PARAMETER;
  }

  ShellCommandLineFreeVarList (Package);
  return Result;
}

/* constructor / destructor / man page ------------------------------------- */
EFI_STATUS EFIAPI
ShellEctoolLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  gShellEctoolHiiHandle = HiiAddPackages (&gShellEctoolHiiGuid, gImageHandle, UefiShellEctoolLibStrings, NULL);
  if (gShellEctoolHiiHandle == NULL) {
    return EFI_DEVICE_ERROR;
  }

  ShellCommandRegisterCommandName (
    L"ectool",
    ShellCommandRunEctool,
    ShellCommandGetManFileNameEctool,
    0,
    L"ectool",
    TRUE,
    gShellEctoolHiiHandle,
    STRING_TOKEN (STR_GET_HELP_ECTOOL)
    );
  return EFI_SUCCESS;
}

EFI_STATUS EFIAPI
ShellEctoolLibDestructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  if (gShellEctoolHiiHandle != NULL) {
    HiiRemovePackages (gShellEctoolHiiHandle);
  }

  return EFI_SUCCESS;
}

CONST CHAR16 *EFIAPI
ShellCommandGetManFileNameEctool (
  VOID
  )
{
  return gShellEctoolFileName;
}
