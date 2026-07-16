/** @file

  Read the DTB "compatible" (preferred) or "model" property and call
  LibPcdSetSku() to select the correct PCD SKU before any SKU-sensitive
  driver runs.

  SKU mapping (primary, via compatible):
    compatible has "spacemit,k3-com260"       ->  SKU 1 (COM260)
    compatible has "deepcomputing,fml13v05"   ->  SKU 2 (FML13V05)

  SKU mapping (fallback, via exact model):
    model is "SpacemiT K3 Com260" or old placeholder ->  SKU 1 (COM260)
    model is "DeepComputing FML13V05"                 ->  SKU 2 (FML13V05)
    anything else                                     ->  SKU 0 (DEFAULT)

  Matching by compatible is preferred because it is the standardized
  "<vendor>,<board>" format that does not depend on the model string's
  case or spacing (U-Boot DTS model was changed from placeholder
  "spacemit k3 xxx board" to the Linux-style "SpacemiT K3 Xxx" by
  U-Boot commit f178a60b36).

  Copyright (c) 2025, Spacemit Corporation

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/FdtLib.h>
#include <Library/HobLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>

#include <Guid/Fdt.h>
#include <Guid/FdtHob.h>

#define SKU_ID_DEFAULT  0
#define SKU_ID_COM260   1
#define SKU_ID_FML13V05 2

STATIC
CONST VOID *
GetFdtBase (
  VOID
  )
{
  UINTN   Index;
  VOID    *FdtBase;
  VOID    *Hob;
  UINT64  FdtAddress;

  //
  // Prefer the configuration table entry installed by FdtDxe.
  //
  if ((gST != NULL) && (gST->ConfigurationTable != NULL)) {
    for (Index = 0; Index < gST->NumberOfTableEntries; Index++) {
      if (CompareGuid (&gST->ConfigurationTable[Index].VendorGuid, &gFdtTableGuid)) {
        FdtBase = gST->ConfigurationTable[Index].VendorTable;
        if ((FdtBase != NULL) && (FdtCheckHeader (FdtBase) == 0)) {
          return FdtBase;
        }

        return NULL;
      }
    }
  }

  //
  // Fall back to the HOB left by SEC/PEI.
  //
  Hob = GetFirstGuidHob (&gFdtHobGuid);
  if ((Hob == NULL) || (GET_GUID_HOB_DATA_SIZE (Hob) != sizeof (UINT64))) {
    return NULL;
  }

  FdtAddress = *((UINT64 *)GET_GUID_HOB_DATA (Hob));
  FdtBase    = (VOID *)(UINTN)FdtAddress;
  if (FdtCheckHeader (FdtBase) != 0) {
    return NULL;
  }

  return FdtBase;
}

EFI_STATUS
EFIAPI
SkuSelectDxeEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  CONST VOID   *Fdt;
  INTN         RootOffset;
  INT32        Len;
  INT32        CompLen;
  CONST CHAR8  *Compatible;
  CONST CHAR8  *Model;
  UINTN        SkuId;
  BOOLEAN      SkuSelected;

  Fdt = GetFdtBase ();
  if (Fdt == NULL) {
    DEBUG ((DEBUG_WARN, "%a: DTB not found, using DEFAULT SKU\n", __func__));
    LibPcdSetSku (SKU_ID_DEFAULT);
    return EFI_SUCCESS;
  }

  RootOffset = FdtPathOffset (Fdt, "/");
  if (RootOffset < 0) {
    DEBUG ((DEBUG_WARN, "%a: DTB root node not found, using DEFAULT SKU\n", __func__));
    LibPcdSetSku (SKU_ID_DEFAULT);
    return EFI_SUCCESS;
  }

  Compatible = (CONST CHAR8 *)FdtGetProp (Fdt, RootOffset, "compatible", &CompLen);
  Model      = FdtGetProp (Fdt, RootOffset, "model", &Len);

  if ((Model != NULL) && (Len > 0)) {
    DEBUG ((DEBUG_INFO, "%a: DTB model = \"%a\"\n", __func__, Model));
  } else {
    DEBUG ((DEBUG_WARN, "%a: DTB model property not found\n", __func__));
  }

  SkuId       = SKU_ID_DEFAULT;
  SkuSelected = FALSE;

  //
  // Match by 'compatible' (preferred, robust to model string changes) and
  // fall back to exact 'model' strings for legacy compatibility.
  //
  // U-Boot DTS (after commit f178a60b36) carries these strings:
  //   COM260    compatible = "spacemit,k3-com260"     model = "SpacemiT K3 Com260"
  //   FML13V05  compatible = "deepcomputing,fml13v05" model = "DeepComputing FML13V05"
  //
  if ((Compatible != NULL) && (CompLen > 0)) {
    DEBUG ((DEBUG_INFO, "%a: DTB compatible = \"%a\"\n", __func__, Compatible));

    if (FdtStringListContains (Compatible, CompLen, "spacemit,k3-com260") != 0) {
      SkuId       = SKU_ID_COM260;
      SkuSelected = TRUE;
      DEBUG ((DEBUG_INFO, "%a: SKU set to COM260 (%u)\n", __func__, SkuId));
    } else if (FdtStringListContains (Compatible, CompLen, "deepcomputing,fml13v05") != 0) {
      SkuId       = SKU_ID_FML13V05;
      SkuSelected = TRUE;
      DEBUG ((DEBUG_INFO, "%a: SKU set to FML13V05 (%u)\n", __func__, SkuId));
    }
  } else {
    DEBUG ((DEBUG_WARN, "%a: DTB compatible not found, falling back to model match\n", __func__));
  }

  //
  // Legacy fallback: exact model strings only. This avoids selecting COM260
  // for related boards such as COM260 IFX or COM260 Kit V02.
  //
  if (!SkuSelected && (Model != NULL) && (Len > 0)) {
    if ((AsciiStrCmp (Model, "SpacemiT K3 Com260") == 0) ||
        (AsciiStrCmp (Model, "spacemit k3 com260 board") == 0))
    {
      SkuId = SKU_ID_COM260;
      DEBUG ((DEBUG_INFO, "%a: SKU set to COM260 via model (%u)\n", __func__, SkuId));
    } else if ((AsciiStrCmp (Model, "DeepComputing FML13V05") == 0) ||
               (AsciiStrCmp (Model, "k3-deepcomputing-fml13v05") == 0))
    {
      SkuId = SKU_ID_FML13V05;
      DEBUG ((DEBUG_INFO, "%a: SKU set to FML13V05 via model (%u)\n", __func__, SkuId));
    } else {
      DEBUG ((DEBUG_INFO, "%a: SKU set to DEFAULT (%u)\n", __func__, SkuId));
    }
  } else if (!SkuSelected) {
    DEBUG ((DEBUG_INFO, "%a: SKU set to DEFAULT (%u)\n", __func__, SkuId));
  }

  LibPcdSetSku (SkuId);
  return EFI_SUCCESS;
}
