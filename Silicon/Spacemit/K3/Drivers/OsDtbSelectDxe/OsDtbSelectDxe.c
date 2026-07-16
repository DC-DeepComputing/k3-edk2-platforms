/** @file
  Select and install the matching Linux OS DTB at ReadyToBoot.

  The DTB handed to OpenSBI and early EDK2 is a firmware DTB.  Linux needs the
  OS DTB from the kernel tree.  This driver keeps the firmware DTB active during
  DXE initialization, then replaces the UEFI FDT configuration table with the
  matching Linux DTB immediately before the OS loader starts.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <libfdt.h>

#include <Guid/EventGroup.h>
#include <Guid/Fdt.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/FdtFixup.h>

#define K3_OS_DTB_FIXUP_SLACK  0x10000

typedef struct {
  CONST CHAR8  *DtbName;
  CONST CHAR8  *Compatible;
  CONST CHAR8  *Model;
  UINTN        SectionIndex;
} K3_OS_DTB_ENTRY;

STATIC EFI_EVENT  mReadyToBootEvent;
STATIC BOOLEAN    mOsDtbInstalled;

STATIC EFI_GUID  mK3OsDtbFileGuid = {
  0xbfba5463, 0xe775, 0x4ace, { 0xb4, 0xb9, 0xdc, 0xc4, 0x18, 0x6e, 0x73, 0x67 }
};

STATIC CONST K3_OS_DTB_ENTRY  mK3OsDtbEntries[] = {
  { "k3_fpga_1x1.dtb",               "spacemit,k3-fpga",             "SpacemiT K3 FPGA",            0  },
  { "k3_evb.dtb",                    "spacemit,k3-evb",              "SpacemiT K3 EVB",             1  },
  { "k3_deb1.dtb",                   "spacemit,k3-deb1",             "SpacemiT K3 Deb1",            2  },
  { "k3_com260.dtb",                 "spacemit,k3-com260",           "SpacemiT K3 Com260",          3  },
  { "k3-deepcomputing-fml13v05.dtb", "deepcomputing,fml13v05",       "DeepComputing FML13V05",      4  },
  { "k3_com260_kit_v02.dtb",         "spacemit,k3-com260-kit-v02",   "SpacemiT K3 Com260 Kit V02",  5  },
  { "k3_gemini_c0.dtb",              "spacemit,k3-gemini-c0",        "SpacemiT K3 Gemini C0",       6  },
  { "k3_gemini_c1.dtb",              "spacemit,k3-gemini-c1",        "SpacemiT K3 Gemini C1",       7  },
  { "k3_evb2-1.dtb",                 "spacemit,k3-evb2-1",           "SpacemiT K3 EVB2-1",          8  },
  { "k3_evb2-2.dtb",                 "spacemit,k3-evb2-2",           "SpacemiT K3 EVB2-2",          9  },
  { "k3-pico-itx.dtb",               "spacemit,k3-pico-itx",         "SpacemiT K3 Pico ITX",        10 },
  { "k3_BS01DCMA.dtb",               "spacemit,k3-bs01dcma",         "SpacemiT K3 BS01DCMA",        11 },
  { "k3_com260_ifx.dtb",             "spacemit,k3-com260-ifx",       "SpacemiT K3 Com260 IFX",      12 },
};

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
  UINTN        Index;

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
    if ((Compatible != NULL) &&
        (CompatibleLen > 0) &&
        (fdt_stringlist_contains (Compatible, CompatibleLen, mK3OsDtbEntries[Index].Compatible) != 0))
    {
      return &mK3OsDtbEntries[Index];
    }
  }

  for (Index = 0; Index < ARRAY_SIZE (mK3OsDtbEntries); Index++) {
    if ((Model != NULL) &&
        (ModelLen > 0) &&
        (AsciiStrCmp (Model, mK3OsDtbEntries[Index].Model) == 0))
    {
      return &mK3OsDtbEntries[Index];
    }
  }

  return NULL;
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
  Status = GetSectionFromAnyFv (
             &mK3OsDtbFileGuid,
             EFI_SECTION_RAW,
             Entry->SectionIndex,
             &RawDtb,
             &RawDtbSize
             );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: cannot load OS DTB %a section %u (%r)\n",
      __func__,
      Entry->DtbName,
      (UINT32)Entry->SectionIndex,
      Status
      ));
    return;
  }

  if ((RawDtb == NULL) || (RawDtbSize == 0) || (fdt_check_header (RawDtb) != 0)) {
    DEBUG ((DEBUG_ERROR, "%a: invalid OS DTB section for %a\n", __func__, Entry->DtbName));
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
