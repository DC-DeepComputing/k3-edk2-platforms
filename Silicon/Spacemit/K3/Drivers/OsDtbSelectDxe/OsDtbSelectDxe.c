/** @file
  Select and install the matching Linux OS DTB at ReadyToBoot.

  The DTB handed to OpenSBI and early EDK2 is a firmware DTB.  Linux needs the
  OS DTB that is shipped with the OS image. This driver keeps the firmware DTB
  active during DXE initialization, then loads the matching OS DTB from the boot
  media and replaces the UEFI FDT configuration table immediately before the OS
  loader starts.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <libfdt.h>

#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Guid/Fdt.h>
#include <Guid/GlobalVariable.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/FdtFixup.h>
#include <Protocol/SimpleFileSystem.h>

#define K3_OS_DTB_FIXUP_SLACK  0x10000
#define K3_OS_DTB_MAX_SIZE     0x100000

typedef struct {
  CONST CHAR8  *DtbName;
  CONST CHAR16 *DtbPath;
  CONST CHAR8  *Compatible;
  CONST CHAR8  *Model;
} K3_OS_DTB_ENTRY;

STATIC EFI_EVENT  mReadyToBootEvent;
STATIC BOOLEAN    mOsDtbInstalled;

STATIC CONST K3_OS_DTB_ENTRY  mK3OsDtbEntries[] = {
  { "k3_fpga_1x1.dtb",               L"\\dtb\\spacemit\\k3_fpga_1x1.dtb",               "spacemit,k3-fpga",             "SpacemiT K3 FPGA"           },
  { "k3_evb.dtb",                    L"\\dtb\\spacemit\\k3_evb.dtb",                    "spacemit,k3-evb",              "SpacemiT K3 EVB"            },
  { "k3_deb1.dtb",                   L"\\dtb\\spacemit\\k3_deb1.dtb",                   "spacemit,k3-deb1",             "SpacemiT K3 Deb1"           },
  { "k3_com260.dtb",                 L"\\dtb\\spacemit\\k3_com260.dtb",                 "spacemit,k3-com260",           "SpacemiT K3 Com260"         },
  { "k3-deepcomputing-fml13v05.dtb", L"\\dtb\\spacemit\\k3-deepcomputing-fml13v05.dtb", "deepcomputing,fml13v05",       "DeepComputing FML13V05"     },
  { "k3_com260_kit_v02.dtb",         L"\\dtb\\spacemit\\k3_com260_kit_v02.dtb",         "spacemit,k3-com260-kit-v02",   "SpacemiT K3 Com260 Kit V02" },
  { "k3_gemini_c0.dtb",              L"\\dtb\\spacemit\\k3_gemini_c0.dtb",              "spacemit,k3-gemini-c0",        "SpacemiT K3 Gemini C0"      },
  { "k3_gemini_c1.dtb",              L"\\dtb\\spacemit\\k3_gemini_c1.dtb",              "spacemit,k3-gemini-c1",        "SpacemiT K3 Gemini C1"      },
  { "k3_evb2-1.dtb",                 L"\\dtb\\spacemit\\k3_evb2-1.dtb",                 "spacemit,k3-evb2-1",           "SpacemiT K3 EVB2-1"         },
  { "k3_evb2-2.dtb",                 L"\\dtb\\spacemit\\k3_evb2-2.dtb",                 "spacemit,k3-evb2-2",           "SpacemiT K3 EVB2-2"         },
  { "k3-pico-itx.dtb",               L"\\dtb\\spacemit\\k3-pico-itx.dtb",               "spacemit,k3-pico-itx",         "SpacemiT K3 Pico ITX"       },
  { "k3_BS01DCMA.dtb",               L"\\dtb\\spacemit\\k3_BS01DCMA.dtb",               "spacemit,k3-bs01dcma",         "SpacemiT K3 BS01DCMA"       },
  { "k3_com260_ifx.dtb",             L"\\dtb\\spacemit\\k3_com260_ifx.dtb",             "spacemit,k3-com260-ifx",       "SpacemiT K3 Com260 IFX"     },
  { "k3_com260_ifx2.dtb",            L"\\dtb\\spacemit\\k3_com260_ifx2.dtb",            "spacemit,k3-com260-ifx",       "SpacemiT K3 Com260 IFX2"    },
  { "k3_com260_tq.dtb",              L"\\dtb\\spacemit\\k3_com260_tq.dtb",              "spacemit,k3-com260-tq",        "SpacemiT K3 Com260 TQ"      },
};

STATIC
VOID
BootOptionNameFromNumber (
  OUT CHAR16  *Name,
  IN  UINT16  Number
  )
{
  STATIC CONST CHAR16  Hex[] = L"0123456789ABCDEF";

  Name[0] = L'B';
  Name[1] = L'o';
  Name[2] = L'o';
  Name[3] = L't';
  Name[4] = Hex[(Number >> 12) & 0xF];
  Name[5] = Hex[(Number >> 8) & 0xF];
  Name[6] = Hex[(Number >> 4) & 0xF];
  Name[7] = Hex[Number & 0xF];
  Name[8] = L'\0';
}

STATIC
BOOLEAN
IsEntryCompatibleAmbiguous (
  IN CONST K3_OS_DTB_ENTRY  *Entry
  )
{
  UINTN  Index;
  UINTN  Count;

  if (Entry == NULL) {
    return FALSE;
  }

  Count = 0;
  for (Index = 0; Index < ARRAY_SIZE (mK3OsDtbEntries); Index++) {
    if (AsciiStrCmp (mK3OsDtbEntries[Index].Compatible, Entry->Compatible) == 0) {
      Count++;
    }
  }

  return (BOOLEAN)(Count > 1);
}

STATIC
BOOLEAN
FdtStringEquals (
  IN CONST CHAR8  *String,
  IN INT32        StringLen,
  IN CONST CHAR8  *Expected
  )
{
  UINTN  ExpectedLen;

  if ((String == NULL) || (StringLen <= 0) || (Expected == NULL)) {
    return FALSE;
  }

  ExpectedLen = AsciiStrLen (Expected);
  return (BOOLEAN)(
           ((UINTN)StringLen == ExpectedLen + 1) &&
           (CompareMem (String, Expected, ExpectedLen) == 0) &&
           (String[ExpectedLen] == '\0')
           );
}

STATIC
CONST VOID *
GetInstalledFdt (
  VOID
  )
{
  UINTN  Index;
  VOID   *Fdt;

  if ((gST == NULL) || (gST->ConfigurationTable == NULL)) {
    return NULL;
  }

  for (Index = 0; Index < gST->NumberOfTableEntries; Index++) {
    if (CompareGuid (&gST->ConfigurationTable[Index].VendorGuid, &gFdtTableGuid)) {
      Fdt = gST->ConfigurationTable[Index].VendorTable;
      if ((Fdt != NULL) && (fdt_check_header (Fdt) == 0)) {
        return Fdt;
      }

      return NULL;
    }
  }

  return NULL;
}

STATIC
CONST K3_OS_DTB_ENTRY *
FindOsDtbEntry (
  IN CONST VOID  *FirmwareFdt
  )
{
  INT32        Root;
  INT32        CompatibleLen;
  INT32        ModelLen;
  CONST CHAR8  *Compatible;
  CONST CHAR8  *Model;
  CONST K3_OS_DTB_ENTRY  *Candidate;
  UINTN                  Index;

  if (FirmwareFdt == NULL) {
    return NULL;
  }

  Root = fdt_path_offset (FirmwareFdt, "/");
  if (Root < 0) {
    return NULL;
  }

  Compatible = fdt_getprop (FirmwareFdt, Root, "compatible", &CompatibleLen);
  Model      = fdt_getprop (FirmwareFdt, Root, "model", &ModelLen);

  for (Index = 0; Index < ARRAY_SIZE (mK3OsDtbEntries); Index++) {
    if (FdtStringEquals (Model, ModelLen, mK3OsDtbEntries[Index].Model)) {
      return &mK3OsDtbEntries[Index];
    }
  }

  Candidate = NULL;
  for (Index = 0; Index < ARRAY_SIZE (mK3OsDtbEntries); Index++) {
    if ((Compatible != NULL) &&
        (CompatibleLen > 0) &&
        (fdt_stringlist_contains (Compatible, CompatibleLen, mK3OsDtbEntries[Index].Compatible) != 0))
    {
      if (Candidate != NULL) {
        DEBUG ((
          DEBUG_WARN,
          "%a: ambiguous compatible fallback '%a' between %a and %a; root model is required\n",
          __func__,
          mK3OsDtbEntries[Index].Compatible,
          Candidate->DtbName,
          mK3OsDtbEntries[Index].DtbName
          ));
        return NULL;
      }

      Candidate = &mK3OsDtbEntries[Index];
    }
  }

  return Candidate;
}

STATIC
BOOLEAN
OsDtbMatchesEntry (
  IN CONST K3_OS_DTB_ENTRY  *Entry,
  IN CONST VOID             *Dtb
  )
{
  INT32        Root;
  INT32        CompatibleLen;
  INT32        ModelLen;
  CONST CHAR8  *Compatible;
  CONST CHAR8  *Model;

  if ((Entry == NULL) || (Dtb == NULL) || (fdt_check_header (Dtb) != 0)) {
    return FALSE;
  }

  Root = fdt_path_offset (Dtb, "/");
  if (Root < 0) {
    return FALSE;
  }

  Compatible = fdt_getprop (Dtb, Root, "compatible", &CompatibleLen);
  Model      = fdt_getprop (Dtb, Root, "model", &ModelLen);

  if ((Model != NULL) && (ModelLen > 0)) {
    return FdtStringEquals (Model, ModelLen, Entry->Model);
  }

  if ((Compatible != NULL) &&
      (CompatibleLen > 0) &&
      (fdt_stringlist_contains (Compatible, CompatibleLen, Entry->Compatible) != 0))
  {
    if (IsEntryCompatibleAmbiguous (Entry)) {
      DEBUG ((
        DEBUG_WARN,
        "%a: reject compatible-only OS DTB match for ambiguous compatible '%a' (%a); root model is required\n",
        __func__,
        Entry->Compatible,
        Entry->DtbName
        ));
      return FALSE;
    }

    return TRUE;
  }

  return FALSE;
}

STATIC
EFI_STATUS
ReadOsDtbFromVolume (
  IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *SimpleFs,
  IN  CONST K3_OS_DTB_ENTRY            *Entry,
  OUT VOID                             **RawDtb,
  OUT UINTN                            *RawDtbSize
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *Root;
  EFI_FILE_PROTOCOL  *File;
  EFI_FILE_INFO      *FileInfo;
  UINTN              FileInfoSize;
  UINTN              FileSize;
  CONST CHAR16       *Path;
  VOID               *Buffer;

  if ((SimpleFs == NULL) || (Entry == NULL) || (RawDtb == NULL) || (RawDtbSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *RawDtb     = NULL;
  *RawDtbSize = 0;
  Root        = NULL;
  File        = NULL;
  FileInfo    = NULL;
  Buffer      = NULL;

  Status = SimpleFs->OpenVolume (SimpleFs, &Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Path   = Entry->DtbPath;
  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status) && (Path[0] == L'\\')) {
    Path   = Path + 1;
    Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  }

  if (EFI_ERROR (Status)) {
    Root->Close (Root);
    return Status;
  }

  FileInfoSize = 0;
  Status       = File->GetInfo (File, &gEfiFileInfoGuid, &FileInfoSize, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    goto Exit;
  }

  FileInfo = AllocatePool (FileInfoSize);
  if (FileInfo == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Exit;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &FileInfoSize, FileInfo);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  if ((FileInfo->FileSize == 0) || (FileInfo->FileSize > K3_OS_DTB_MAX_SIZE)) {
    Status = EFI_BAD_BUFFER_SIZE;
    goto Exit;
  }

  FileSize = (UINTN)FileInfo->FileSize;
  Buffer   = AllocatePool (FileSize);
  if (Buffer == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Exit;
  }

  Status = File->SetPosition (File, 0);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  Status = File->Read (File, &FileSize, Buffer);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  if (FileSize != (UINTN)FileInfo->FileSize) {
    Status = EFI_BAD_BUFFER_SIZE;
    goto Exit;
  }

  if ((fdt_check_header (Buffer) != 0) || !OsDtbMatchesEntry (Entry, Buffer)) {
    Status = EFI_COMPROMISED_DATA;
    goto Exit;
  }

  *RawDtb     = Buffer;
  *RawDtbSize = FileSize;
  Buffer      = NULL;
  Status      = EFI_SUCCESS;

Exit:
  if (Buffer != NULL) {
    FreePool (Buffer);
  }

  if (FileInfo != NULL) {
    FreePool (FileInfo);
  }

  if (File != NULL) {
    File->Close (File);
  }

  if (Root != NULL) {
    Root->Close (Root);
  }

  return Status;
}

STATIC
EFI_STATUS
GetBootCurrentFilePath (
  OUT EFI_DEVICE_PATH_PROTOCOL  **FilePath
  )
{
  EFI_STATUS                    Status;
  UINT16                        *BootCurrent;
  UINTN                         BootCurrentSize;
  CHAR16                        BootOptionName[9];
  EFI_BOOT_MANAGER_LOAD_OPTION  BootOption;
  VOID                          *FileBuffer;
  UINTN                         FileSize;

  if (FilePath == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *FilePath       = NULL;
  BootCurrent     = NULL;
  BootCurrentSize = 0;
  FileBuffer      = NULL;
  FileSize        = 0;
  ZeroMem (&BootOption, sizeof (BootOption));

  Status = GetVariable2 (
             EFI_BOOT_CURRENT_VARIABLE_NAME,
             &gEfiGlobalVariableGuid,
             (VOID **)&BootCurrent,
             &BootCurrentSize
             );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if ((BootCurrent == NULL) || (BootCurrentSize != sizeof (UINT16))) {
    Status = EFI_COMPROMISED_DATA;
    goto Exit;
  }

  BootOptionNameFromNumber (BootOptionName, *BootCurrent);
  Status = EfiBootManagerVariableToLoadOption (BootOptionName, &BootOption);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  if ((BootOption.OptionType != LoadOptionTypeBoot) || (BootOption.FilePath == NULL)) {
    Status = EFI_COMPROMISED_DATA;
    goto Exit;
  }

  // Expand short-form Boot#### paths exactly as the boot manager does and
  // return the first valid EFI image path. This keeps the DTB tied to the
  // same filesystem from which GRUB will actually be loaded.
  FileBuffer = EfiBootManagerGetLoadOptionBuffer (
                 BootOption.FilePath,
                 FilePath,
                 &FileSize
                 );
  if ((FileBuffer == NULL) || (*FilePath == NULL)) {
    Status = EFI_NOT_FOUND;
    goto Exit;
  }

  if (!IsDevicePathValid (*FilePath, 0)) {
    FreePool (*FilePath);
    *FilePath = NULL;
    Status    = EFI_COMPROMISED_DATA;
    goto Exit;
  }

  Status = EFI_SUCCESS;

Exit:
  if (FileBuffer != NULL) {
    FreePool (FileBuffer);
  }

  EfiBootManagerFreeLoadOption (&BootOption);

  if (BootCurrent != NULL) {
    FreePool (BootCurrent);
  }

  return Status;
}

STATIC
EFI_STATUS
LoadOsDtbFromHandle (
  IN  EFI_HANDLE              Handle,
  IN  CONST K3_OS_DTB_ENTRY  *Entry,
  OUT VOID                   **RawDtb,
  OUT UINTN                  *RawDtbSize
  )
{
  EFI_STATUS                       Status;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *SimpleFs;

  if ((Handle == NULL) || (Entry == NULL) || (RawDtb == NULL) || (RawDtbSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  Status = gBS->OpenProtocol (
                  Handle,
                  &gEfiSimpleFileSystemProtocolGuid,
                  (VOID **)&SimpleFs,
                  gImageHandle,
                  NULL,
                  EFI_OPEN_PROTOCOL_GET_PROTOCOL
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return ReadOsDtbFromVolume (SimpleFs, Entry, RawDtb, RawDtbSize);
}

STATIC
EFI_STATUS
LoadOsDtbFromBootCurrent (
  IN  CONST K3_OS_DTB_ENTRY  *Entry,
  OUT VOID                   **RawDtb,
  OUT UINTN                  *RawDtbSize
  )
{
  EFI_STATUS                Status;
  EFI_DEVICE_PATH_PROTOCOL  *FilePath;
  EFI_DEVICE_PATH_PROTOCOL  *Remaining;
  EFI_HANDLE                Handle;

  if ((Entry == NULL) || (RawDtb == NULL) || (RawDtbSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  FilePath  = NULL;
  Remaining = NULL;
  Handle    = NULL;

  Status = GetBootCurrentFilePath (&FilePath);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Remaining = FilePath;
  Status = gBS->LocateDevicePath (
                  &gEfiSimpleFileSystemProtocolGuid,
                  &Remaining,
                  &Handle
                  );
  if (!EFI_ERROR (Status)) {
    Status = LoadOsDtbFromHandle (Handle, Entry, RawDtb, RawDtbSize);
  }

  FreePool (FilePath);
  return Status;
}

STATIC
EFI_STATUS
LoadOsDtbFromBootMedia (
  IN  CONST K3_OS_DTB_ENTRY  *Entry,
  OUT VOID                   **RawDtb,
  OUT UINTN                  *RawDtbSize
  )
{
  EFI_STATUS                       Status;

  if ((Entry == NULL) || (RawDtb == NULL) || (RawDtbSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *RawDtb     = NULL;
  *RawDtbSize = 0;

  Status = LoadOsDtbFromBootCurrent (Entry, RawDtb, RawDtbSize);
  if (!EFI_ERROR (Status)) {
    DEBUG ((DEBUG_INFO, "%a: loaded Linux OS DTB %a from BootCurrent device %s\n", __func__, Entry->DtbName, Entry->DtbPath));
  }

  return Status;
}

STATIC
EFI_STATUS
InstallFixedOsDtb (
  IN CONST K3_OS_DTB_ENTRY  *Entry,
  IN CONST VOID             *RawDtb,
  IN UINTN                  RawDtbSize
  )
{
  EFI_STATUS               Status;
  EFI_DT_FIXUP_PROTOCOL    *FdtFixup;
  VOID                     *WorkDtb;
  UINTN                    WorkDtbSize;
  UINTN                    BufferSize;
  UINTN                    Attempt;
  INT32                    Error;

  if ((Entry == NULL) || (RawDtb == NULL) || (RawDtbSize == 0)) {
    return EFI_INVALID_PARAMETER;
  }

  Status = gBS->LocateProtocol (
                  &gEfiFdtFixupProtocolGuid,
                  NULL,
                  (VOID **)&FdtFixup
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: EFI_DT_FIXUP_PROTOCOL not found (%r)\n", __func__, Status));
    return Status;
  }

  WorkDtbSize = RawDtbSize + K3_OS_DTB_FIXUP_SLACK;
  for (Attempt = 0; Attempt < 2; Attempt++) {
    WorkDtb = AllocateZeroPool (WorkDtbSize);
    if (WorkDtb == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Error = fdt_open_into (RawDtb, WorkDtb, WorkDtbSize);
    if (Error < 0) {
      DEBUG ((DEBUG_ERROR, "%a: cannot expand %a (%a)\n", __func__, Entry->DtbName, fdt_strerror (Error)));
      FreePool (WorkDtb);
      return EFI_INVALID_PARAMETER;
    }

    BufferSize = WorkDtbSize;
    Status = FdtFixup->Fixup (
                         FdtFixup,
                         WorkDtb,
                         &BufferSize,
                         EFI_DT_ALL
                         );
    if (Status == EFI_BUFFER_TOO_SMALL) {
      FreePool (WorkDtb);
      WorkDtbSize = BufferSize;
      continue;
    }

    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "%a: fixup failed for %a (%r)\n", __func__, Entry->DtbName, Status));
      FreePool (WorkDtb);
      return Status;
    }

    WorkDtbSize = BufferSize;
    break;
  }

  if (EFI_ERROR (Status)) {
    return Status;
  }

  mOsDtbInstalled = TRUE;
  // EFI_DT_INSTALL_TABLE made WorkDtb visible through gFdtTableGuid. Keep this
  // buffer allocated until the OS loader consumes and copies the FDT.
  DEBUG ((
    DEBUG_INFO,
    "%a: installed Linux OS DTB %a size=0x%lx\n",
    __func__,
    Entry->DtbName,
    (UINT64)WorkDtbSize
    ));

  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
ReadyToBootInstallOsDtb (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS              Status;
  CONST VOID              *FirmwareFdt;
  CONST K3_OS_DTB_ENTRY   *Entry;
  VOID                    *RawDtb;
  UINTN                   RawDtbSize;

  if (mOsDtbInstalled) {
    return;
  }

  FirmwareFdt = GetInstalledFdt ();
  Entry       = FindOsDtbEntry (FirmwareFdt);
  if (Entry == NULL) {
    DEBUG ((DEBUG_WARN, "%a: no matching K3 Linux OS DTB entry\n", __func__));
    return;
  }

  RawDtb     = NULL;
  RawDtbSize = 0;
  Status     = LoadOsDtbFromBootMedia (Entry, &RawDtb, &RawDtbSize);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: cannot load OS DTB %a from boot media path %s (%r)\n",
      __func__,
      Entry->DtbName,
      Entry->DtbPath,
      Status
      ));
    return;
  }

  if ((RawDtb == NULL) || (RawDtbSize == 0) || (fdt_check_header (RawDtb) != 0)) {
    DEBUG ((DEBUG_ERROR, "%a: invalid OS DTB file for %a\n", __func__, Entry->DtbName));
    if (RawDtb != NULL) {
      FreePool (RawDtb);
    }

    return;
  }

  Status = InstallFixedOsDtb (Entry, RawDtb, RawDtbSize);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: failed to install %a (%r)\n", __func__, Entry->DtbName, Status));
  }

  FreePool (RawDtb);
}

EFI_STATUS
EFIAPI
OsDtbSelectDxeEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;

  Status = EfiCreateEventReadyToBootEx (
             TPL_CALLBACK,
             ReadyToBootInstallOsDtb,
             NULL,
             &mReadyToBootEvent
             );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot create ReadyToBoot event (%r)\n", __func__, Status));
  }

  return Status;
}
