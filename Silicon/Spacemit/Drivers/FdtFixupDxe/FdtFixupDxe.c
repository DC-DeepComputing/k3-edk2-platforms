/** @file
*
*  Copyright (c) 2025, Spacemit Limited. All rights reserved.
*  Copyright (c) 2024, Rivos, Inc.
*
*  SPDX-License-Identifier: BSD-2-Clause-Patent
*
**/

#include <libfdt.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/HobLib.h>
#include <Library/PrintLib.h>
#include <Library/TimerLib.h>
#include <Uefi/UefiBaseType.h>

#include <Guid/Fdt.h>
#include <Protocol/PlatformInfo.h>
#include "FdtFixupDxe.h"

#define SHIFT1  29
#define MASK1   0x5555555555555555ULL
#define SHIFT2  17
#define MASK2   0x71d67fffeda60000ULL
#define SHIFT3  37
#define MASK3   0xfff7eee000000000ULL
#define SHIFT4  43

//
// Handle for the fdt fixup Protocol
//
STATIC EFI_HANDLE               mHandle               = NULL;
STATIC PLATFORM_INFO_PROTOCOL  *mPlatformInfoProtocol = NULL;
//
// Original FDT installed by FdtDxe (carries OpenSBI's reserved-memory fixups).
// Kept so we can merge those fixups into the OS-supplied (GRUB) DTB.
//
STATIC VOID  *mOriginalFdt = NULL;

//
// Forward declarations
//
STATIC
VOID
CacheOriginalFdt (
  VOID
  );

STATIC
UINT64
Rand (
  VOID
  )
{
  UINT64  Y = GetPerformanceCounter ();

  Y ^= (Y >> SHIFT1) & MASK1;
  Y ^= (Y << SHIFT2) & MASK2;
  Y ^= (Y << SHIFT3) & MASK3;
  Y ^= Y >> SHIFT4;

  return Y;
}

STATIC
VOID
GenerateRandomEthaddr (
  UINT8  *MacAddr
  )
{
  INT32  I;

  MacAddr[0] = 0xfe;
  MacAddr[1] = 0xfe;
  MacAddr[2] = 0xfe;

  DEBUG ((DEBUG_INFO, "Build random mac address\n"));
  for (I = 3; I < 6; I++) {
    MacAddr[I] = (UINT8)Rand ();
  }
}

STATIC
VOID
IncreaseEthaddr (
  UINT8  *MacAddr,
  UINT8  *NewMacAddr,
  UINT8  Offset
  )
{
  CopyMem (NewMacAddr, MacAddr, 6);

  NewMacAddr[5] += Offset;
  if (NewMacAddr[5] < MacAddr[5]) {
    NewMacAddr[4]++;
    if (0 == NewMacAddr[4]) {
      NewMacAddr[3]++;
    }
  }
}

STATIC
INT32
FdtPackReg (
  CONST VOID  *Fdt,
  VOID        *Buf,
  UINT64      Address,
  UINT64      Size
  )
{
  INT32  AddressCells = fdt_address_cells (Fdt, 0);
  INT32  SizeCells    = fdt_size_cells (Fdt, 0);
  CHAR8  *P           = Buf;

  if (AddressCells == 2) {
    *(fdt64_t *)P = cpu_to_fdt64 (Address);
  } else {
    *(fdt32_t *)P = cpu_to_fdt32 (Address);
  }

  P += 4 * AddressCells;

  if (SizeCells == 2) {
    *(fdt64_t *)P = cpu_to_fdt64 (Size);
  } else {
    *(fdt32_t *)P = cpu_to_fdt32 (Size);
  }

  P += 4 * SizeCells;

  return P - (CHAR8 *)Buf;
}

STATIC
VOID
UpdateSerialNumber (
  IN VOID  *Fdt
  )
{
  CHAR8  Serial[64], *P = Serial;
  INT32  Ret;

  SetMem (Serial, sizeof (Serial), 0);
  if (EFI_ERROR (
                 mPlatformInfoProtocol->GetPlatformInfo (
                                                         mPlatformInfoProtocol,
                                                         "serial#",
                                                         Serial,
                                                         sizeof (Serial)
                                                         )
                 ))
  {
    P = (CHAR8 *)PcdGetPtr (PcdDefaultSerialNumber);
  }

  Ret = fdt_setprop (Fdt, 0, "serial-number", P, AsciiStrLen (P) + 1);
  if (Ret < 0) {
    DEBUG ((DEBUG_WARN, "Set serial-number fail(%a).\n", fdt_strerror (Ret)));
  }
}

STATIC
VOID
UpdatePartNumber (
  IN VOID  *Fdt
  )
{
  CHAR8  Part[64], *P = Part;
  INT32  Ret;

  SetMem (Part, sizeof (Part), 0);
  if (EFI_ERROR (
                 mPlatformInfoProtocol->GetPlatformInfo (
                                                         mPlatformInfoProtocol,
                                                         "part#",
                                                         Part,
                                                         sizeof (Part)
                                                         )
                 ))
  {
    P = (CHAR8 *)PcdGetPtr (PcdDefaultPartNumber);
  }

  Ret = fdt_setprop (Fdt, 0, "part-number", P, AsciiStrLen (P) + 1);
  if (Ret < 0) {
    DEBUG ((DEBUG_WARN, "Set part-number fail(%a).\n", fdt_strerror (Ret)));
  }
}

STATIC
VOID
UpdateMacAddr (
  IN VOID  *Fdt
  )
{
  INT32        I, J, Prop, Offset, NodeOff;
  UINT8        Mac[6], MacTemp[6];
  CONST CHAR8  *Name, *Path;
  BOOLEAN      MacValid = FALSE;

  if (!EFI_ERROR (
                  mPlatformInfoProtocol->GetPlatformInfo (
                                                          mPlatformInfoProtocol,
                                                          "ethaddr",
                                                          Mac,
                                                          sizeof (Mac)
                                                          )
                  ))
  {
    MacValid = TRUE;
  }

  // enumerate all aliases
  for (Prop = 0; ; Prop++) {
    // refresh the offset while dtb may have been modified
    Offset = fdt_first_property_offset (Fdt, fdt_path_offset (Fdt, "/aliases"));
    // select the correct property
    for (I = 0; I < Prop; I++) {
      Offset = fdt_next_property_offset (Fdt, Offset);
    }

    if (Offset < 0) {
      break;
    }

    Path = fdt_getprop_by_offset (Fdt, Offset, &Name, NULL);
    if (0 == AsciiStrnCmp (Name, "ethernet", 8)) {
      I = -1;
      if (0 == AsciiStrCmp (Name, "ethernet")) {
        I = 0;
      } else {
        J = AsciiStrLen (Name) - 1;
        if ((J > 0) && IS_DIGIT (Name[J])) {
          I = Name[J] - '0';
        }
      }

      if ((I < 0) || (I > 8)) {
        continue;
      }

      if (MacValid) {
        IncreaseEthaddr (Mac, MacTemp, I);
      } else {
        GenerateRandomEthaddr (MacTemp);
      }

      NodeOff = fdt_path_offset (Fdt, Path);
      if (NodeOff < 0) {
        continue;
      }

      fdt_setprop (Fdt, NodeOff, "mac-address", MacTemp, 6);
      fdt_setprop (Fdt, NodeOff, "local-mac-address", MacTemp, 6);
    }
  }
}

STATIC
INT32
UpdateMemoryNode (
  IN VOID  *Fdt
  )
{
  EFI_PEI_HOB_POINTERS  Hob;
  INT32                 Offset, Ret, Length;
  UINT64                MemBase, MemSize;
  CHAR8                 MemoryInfo[64];
  CONST CHAR8           *NodeName;
  BOOLEAN               Deleted;

  /* delete memory nodes before adding new memory nodes. */
  do {
    Deleted = FALSE;
    fdt_for_each_subnode (Offset, Fdt, 0) {
      NodeName = fdt_get_name (Fdt, Offset, NULL);
      if ((NodeName != NULL) &&
          (AsciiStrnCmp (NodeName, "memory", sizeof ("memory") - 1) == 0) &&
          ((NodeName[sizeof ("memory") - 1] == '\0') ||
           (NodeName[sizeof ("memory") - 1] == '@')))
      {
        Ret = fdt_del_node (Fdt, Offset);
        if (Ret < 0) {
          DEBUG ((DEBUG_WARN, "Delete memory node %a fail(%a).\n", NodeName, fdt_strerror (Ret)));
          return Ret;
        }

        Deleted = (Ret == 0);
        break;
      }
    }
  } while (Deleted);

  //
  // Get the system memory bank info from memory hobs
  //
  Hob.Raw = GetFirstHob (EFI_HOB_TYPE_RESOURCE_DESCRIPTOR);
  ASSERT (Hob.Raw != NULL);
  while ((Hob.Raw != NULL) && (!END_OF_HOB_LIST (Hob))) {
    if (Hob.ResourceDescriptor->ResourceType == EFI_RESOURCE_SYSTEM_MEMORY) {
      // add memory node
      MemBase = Hob.ResourceDescriptor->PhysicalStart;
      MemSize = Hob.ResourceDescriptor->ResourceLength;
      DEBUG ((DEBUG_INFO, "Memory node: base=0x%lx, size=0x%lx\n", MemBase, MemSize));

      SetMem (MemoryInfo, sizeof (MemoryInfo), 0);
      AsciiSPrint (MemoryInfo, sizeof (MemoryInfo), "memory@%lx", MemBase);
      Offset = fdt_add_subnode (Fdt, 0, MemoryInfo);
      if (Offset < 0) {
        DEBUG ((DEBUG_WARN, "Add memory node %a fail(%a).\n", MemoryInfo, fdt_strerror (Offset)));
        return Offset;
      }

      Ret    = fdt_setprop (Fdt, Offset, "device_type", "memory", sizeof ("memory"));
      if (Ret < 0) {
        DEBUG ((DEBUG_WARN, "Set device_type fail(%a).\n", fdt_strerror (Ret)));
        return Ret;
      }

      SetMem (MemoryInfo, sizeof (MemoryInfo), 0);
      Length = FdtPackReg (Fdt, MemoryInfo, MemBase, MemSize);

      Ret = fdt_setprop (Fdt, Offset, "reg", MemoryInfo, Length);
      if (Ret < 0) {
        DEBUG ((DEBUG_WARN, "Set reg fail(%a).\n", fdt_strerror (Ret)));
        return Ret;
      }
    }

    Hob.Raw = GET_NEXT_HOB (Hob);
    Hob.Raw = GetNextHob (EFI_HOB_TYPE_RESOURCE_DESCRIPTOR, Hob.Raw);
  }

  return 0;
}

/**
  Recursively duplicate a subnode (with all properties and children) from the
  original FDT into the target FDT. libfdt has no "copy node" helper, so we
  walk properties and child nodes ourselves.
**/
STATIC
INT32
DuplicateSubtree (
  IN CONST VOID  *SrcFdt,
  IN INT32       SrcNode,
  IN VOID        *DstFdt,
  IN INT32       DstParent
  )
{
  INT32        Prop;
  INT32        Child;
  INT32        DstNode;
  CONST CHAR8  *NodeName;
  CONST VOID   *PropVal;
  CONST CHAR8  *PropName;
  INT32        PropLen;
  INT32        Ret;

  NodeName = fdt_get_name (SrcFdt, SrcNode, NULL);
  if (NodeName == NULL) {
    return -FDT_ERR_BADSTRUCTURE;
  }

  // Try to find an existing node first, otherwise create one.
  DstNode = fdt_subnode_offset (DstFdt, DstParent, NodeName);
  if (DstNode == -FDT_ERR_NOTFOUND) {
    DstNode = fdt_add_subnode (DstFdt, DstParent, NodeName);
    if (DstNode < 0) {
      DEBUG ((
        DEBUG_WARN,
        "DuplicateSubtree: cannot create '%a' (%a)\n",
        NodeName,
        fdt_strerror (DstNode)
        ));
      return DstNode;
    }
  } else if (DstNode < 0) {
    return DstNode;
  }

  // Copy all properties of this node.
  fdt_for_each_property_offset (Prop, SrcFdt, SrcNode) {
    PropVal = fdt_getprop_by_offset (SrcFdt, Prop, &PropName, &PropLen);
    if ((PropVal != NULL) && (PropLen >= 0)) {
      Ret = fdt_setprop (DstFdt, DstNode, PropName, PropVal, PropLen);
      if (Ret < 0) {
        DEBUG ((
          DEBUG_WARN,
          "DuplicateSubtree: fail to copy prop '%a' (len=%d, %a)\n",
          PropName,
          PropLen,
          fdt_strerror (Ret)
          ));
        return Ret;
      }
    }
  }

  // Recurse into child nodes.
  fdt_for_each_subnode (Child, SrcFdt, SrcNode) {
    Ret = DuplicateSubtree (SrcFdt, Child, DstFdt, DstNode);
    if (Ret < 0) {
      return Ret;
    }
  }

  return 0;
}

STATIC
BOOLEAN
ReadFdtRegEntry (
  IN CONST VOID  *Reg,
  IN INT32       AddressCells,
  IN INT32       SizeCells,
  OUT UINT64     *Address,
  OUT UINT64     *Size
  )
{
  CONST fdt32_t  *Cells;
  INT32          Index;

  if ((Reg == NULL) || (Address == NULL) || (Size == NULL) ||
      (AddressCells < 1) || (AddressCells > 2) ||
      (SizeCells < 1) || (SizeCells > 2))
  {
    return FALSE;
  }

  Cells    = Reg;
  *Address = 0;
  *Size    = 0;

  for (Index = 0; Index < AddressCells; Index++) {
    *Address = (*Address << 32) | fdt32_to_cpu (*Cells);
    Cells++;
  }

  for (Index = 0; Index < SizeCells; Index++) {
    *Size = (*Size << 32) | fdt32_to_cpu (*Cells);
    Cells++;
  }

  return TRUE;
}

STATIC
BOOLEAN
FdtNodeIsEnabled (
  IN CONST VOID  *Fdt,
  IN INT32       Node
  )
{
  CONST CHAR8  *Status;
  INT32        StatusLen;

  Status = fdt_getprop (Fdt, Node, "status", &StatusLen);
  if ((Status == NULL) || (StatusLen <= 0)) {
    return TRUE;
  }

  return AsciiStrCmp (Status, "disabled") != 0;
}

STATIC
BOOLEAN
IsOpenSbiReservedMemoryNode (
  IN CONST CHAR8  *NodeName
  )
{
  CONST CHAR8  *Cursor;

  if ((NodeName == NULL) ||
      (AsciiStrnCmp (NodeName, "mmode_resv", sizeof ("mmode_resv") - 1) != 0))
  {
    return FALSE;
  }

  Cursor = NodeName + sizeof ("mmode_resv") - 1;
  if (!IS_DIGIT (*Cursor)) {
    return FALSE;
  }

  while (IS_DIGIT (*Cursor)) {
    Cursor++;
  }

  return *Cursor == '@';
}

STATIC
VOID
ReserveMemoryRegion (
  IN UINT64   Address,
  IN UINT64   Size,
  IN BOOLEAN  NoMap
  )
{
  EFI_STATUS            Status;
  UINT64                EndAddress;
  EFI_PHYSICAL_ADDRESS  Start;
  EFI_PHYSICAL_ADDRESS  End;
  EFI_PHYSICAL_ADDRESS  ReservedAddress;
  EFI_MEMORY_TYPE       Type;
  UINTN                 Pages;

  if ((Size == 0) || (Address > MAX_UINT64 - Size)) {
    return;
  }

  EndAddress = Address + Size;
  if (EndAddress > MAX_UINT64 - EFI_PAGE_MASK) {
    return;
  }

  Start = (EFI_PHYSICAL_ADDRESS)(Address & ~(UINT64)EFI_PAGE_MASK);
  End   = (EFI_PHYSICAL_ADDRESS)((EndAddress + EFI_PAGE_MASK) & ~(UINT64)EFI_PAGE_MASK);
  if (End <= Start) {
    return;
  }

  Pages           = EFI_SIZE_TO_PAGES ((UINTN)(End - Start));
  ReservedAddress = Start;
  Type            = NoMap ? EfiReservedMemoryType : EfiBootServicesData;

  Status = gBS->AllocatePages (
                  AllocateAddress,
                  Type,
                  Pages,
                  &ReservedAddress
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_WARN,
      "ReserveMemoryRegion: cannot reserve [0x%lx, 0x%lx) (%r)\n",
      (UINT64)Start,
      (UINT64)End,
      Status
      ));
    return;
  }

  DEBUG ((
    DEBUG_INFO,
    "ReserveMemoryRegion: reserved [0x%lx, 0x%lx) as %a\n",
    (UINT64)Start,
    (UINT64)End,
    NoMap ? "EfiReservedMemoryType" : "EfiBootServicesData"
    ));
}

STATIC
VOID
ReserveFdtMemory (
  IN CONST VOID  *Fdt
  )
{
  INT32  RsvCount;
  INT32  Index;
  INT32  RsvNode;
  INT32  Child;
  INT32  AddressCells;
  INT32  SizeCells;

  RsvCount = fdt_num_mem_rsv (Fdt);
  for (Index = 0; Index < RsvCount; Index++) {
    UINT64  Address;
    UINT64  Size;

    if (fdt_get_mem_rsv (Fdt, Index, &Address, &Size) == 0) {
      ReserveMemoryRegion (Address, Size, TRUE);
    }
  }

  RsvNode = fdt_path_offset (Fdt, "/reserved-memory");
  if (RsvNode < 0) {
    return;
  }

  AddressCells = fdt_address_cells (Fdt, RsvNode);
  SizeCells    = fdt_size_cells (Fdt, RsvNode);
  if ((AddressCells < 1) || (SizeCells < 1)) {
    return;
  }

  fdt_for_each_subnode (Child, Fdt, RsvNode) {
    CONST VOID  *Reg;
    INT32       RegLen;
    INT32       EntryLen;
    INT32       Offset;
    BOOLEAN     NoMap;

    if (!FdtNodeIsEnabled (Fdt, Child)) {
      continue;
    }

    Reg = fdt_getprop (Fdt, Child, "reg", &RegLen);
    if ((Reg == NULL) || (RegLen <= 0)) {
      continue;
    }

    EntryLen = (AddressCells + SizeCells) * sizeof (fdt32_t);
    if (EntryLen <= 0) {
      continue;
    }

    NoMap = fdt_getprop (Fdt, Child, "no-map", NULL) != NULL;
    for (Offset = 0; Offset + EntryLen <= RegLen; Offset += EntryLen) {
      UINT64  Address;
      UINT64  Size;

      if (ReadFdtRegEntry ((CONST CHAR8 *)Reg + Offset, AddressCells, SizeCells, &Address, &Size)) {
        ReserveMemoryRegion (Address, Size, NoMap);
      }
    }
  }
}

STATIC
BOOLEAN
FdtHasMemReserve (
  IN CONST VOID  *Fdt,
  IN UINT64      Address,
  IN UINT64      Size
  )
{
  INT32  RsvCount;
  INT32  Index;

  RsvCount = fdt_num_mem_rsv (Fdt);
  if (RsvCount < 0) {
    return FALSE;
  }

  for (Index = 0; Index < RsvCount; Index++) {
    UINT64  ExistingAddress;
    UINT64  ExistingSize;

    if (fdt_get_mem_rsv (Fdt, Index, &ExistingAddress, &ExistingSize) != 0) {
      continue;
    }

    if ((ExistingAddress == Address) && (ExistingSize == Size)) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
UINT64
FdtRegionEnd (
  IN UINT64  Address,
  IN UINT64  Size
  )
{
  if (Address > MAX_UINT64 - Size) {
    return MAX_UINT64;
  }

  return Address + Size;
}

STATIC
BOOLEAN
FdtRegionsOverlap (
  IN UINT64  Address,
  IN UINT64  Size,
  IN UINT64  OtherAddress,
  IN UINT64  OtherSize
  )
{
  UINT64  End;
  UINT64  OtherEnd;

  if ((Size == 0) || (OtherSize == 0)) {
    return FALSE;
  }

  End      = FdtRegionEnd (Address, Size);
  OtherEnd = FdtRegionEnd (OtherAddress, OtherSize);

  return (Address < OtherEnd) && (OtherAddress < End);
}

STATIC
BOOLEAN
FdtHasOverlappingMemReserve (
  IN CONST VOID  *Fdt,
  IN UINT64      Address,
  IN UINT64      Size
  )
{
  INT32  RsvCount;
  INT32  Index;

  RsvCount = fdt_num_mem_rsv (Fdt);
  if (RsvCount < 0) {
    return FALSE;
  }

  for (Index = 0; Index < RsvCount; Index++) {
    UINT64  ExistingAddress;
    UINT64  ExistingSize;

    if (fdt_get_mem_rsv (Fdt, Index, &ExistingAddress, &ExistingSize) != 0) {
      continue;
    }

    if (FdtRegionsOverlap (Address, Size, ExistingAddress, ExistingSize)) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
BOOLEAN
ReservedMemoryNodeHasOverlappingReg (
  IN CONST VOID  *Fdt,
  IN INT32       RsvNode,
  IN UINT64      Address,
  IN UINT64      Size
  )
{
  INT32  AddressCells;
  INT32  SizeCells;
  INT32  Child;

  if ((RsvNode < 0) || (Size == 0)) {
    return FALSE;
  }

  AddressCells = fdt_address_cells (Fdt, RsvNode);
  SizeCells    = fdt_size_cells (Fdt, RsvNode);
  if ((AddressCells < 1) || (SizeCells < 1)) {
    return FALSE;
  }

  fdt_for_each_subnode (Child, Fdt, RsvNode) {
    CONST VOID  *Reg;
    INT32       RegLen;
    INT32       EntryLen;
    INT32       Offset;

    if (!FdtNodeIsEnabled (Fdt, Child)) {
      continue;
    }

    Reg = fdt_getprop (Fdt, Child, "reg", &RegLen);
    if ((Reg == NULL) || (RegLen <= 0)) {
      continue;
    }

    EntryLen = (AddressCells + SizeCells) * sizeof (fdt32_t);
    if (EntryLen <= 0) {
      continue;
    }

    for (Offset = 0; Offset + EntryLen <= RegLen; Offset += EntryLen) {
      UINT64  ExistingAddress;
      UINT64  ExistingSize;

      if (!ReadFdtRegEntry ((CONST CHAR8 *)Reg + Offset, AddressCells, SizeCells, &ExistingAddress, &ExistingSize)) {
        continue;
      }

      if (FdtRegionsOverlap (Address, Size, ExistingAddress, ExistingSize)) {
        return TRUE;
      }
    }
  }

  return FALSE;
}

STATIC
BOOLEAN
ReservedMemorySubnodeOverlaps (
  IN CONST VOID  *SrcFdt,
  IN INT32       SrcRsv,
  IN INT32       SrcNode,
  IN CONST VOID  *DstFdt,
  IN INT32       DstRsv
  )
{
  CONST VOID  *Reg;
  INT32       RegLen;
  INT32       AddressCells;
  INT32       SizeCells;
  INT32       EntryLen;
  INT32       Offset;

  Reg = fdt_getprop (SrcFdt, SrcNode, "reg", &RegLen);
  if ((Reg == NULL) || (RegLen <= 0)) {
    return FALSE;
  }

  AddressCells = fdt_address_cells (SrcFdt, SrcRsv);
  SizeCells    = fdt_size_cells (SrcFdt, SrcRsv);
  if ((AddressCells < 1) || (SizeCells < 1)) {
    return FALSE;
  }

  EntryLen = (AddressCells + SizeCells) * sizeof (fdt32_t);
  if (EntryLen <= 0) {
    return FALSE;
  }

  for (Offset = 0; Offset + EntryLen <= RegLen; Offset += EntryLen) {
    UINT64  Address;
    UINT64  Size;

    if (!ReadFdtRegEntry ((CONST CHAR8 *)Reg + Offset, AddressCells, SizeCells, &Address, &Size)) {
      continue;
    }

    if (ReservedMemoryNodeHasOverlappingReg (DstFdt, DstRsv, Address, Size) ||
        FdtHasOverlappingMemReserve (DstFdt, Address, Size))
    {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  Merge OpenSBI's /reserved-memory fixups (created in M-mode by
  fdt_reserved_memory_fixup) into the OS-supplied DTB. Without this merge,
  the kernel booted via GRUB cannot honour reservations for OpenSBI's
  protected memory regions and may crash on early SBI calls.

  Required by the EFI_DT_FIXUP_PROTOCOL contract (Heinrich Schuchardt,
  "SpacemiT EDK II", 2026-06-24).
**/
STATIC
INT32
UpdateReservedMemory (
  IN VOID  *Fdt
  )
{
  CONST VOID  *SrcFdt;
  INT32       SrcRoot;
  INT32       SrcRsv;
  INT32       DstRsv;
  INT32       Child;
  INT32       Na;
  INT32       Ns;
  INT32       Ret;
  INT32       Prop;
  CONST VOID  *PropVal;
  CONST CHAR8 *PropName;
  INT32       PropLen;
  BOOLEAN     DstRsvCreated;
  UINTN       I;

  SrcFdt = mOriginalFdt;
  if ((SrcFdt == NULL) || (SrcFdt == Fdt)) {
    return 0;
  }

  Ret = fdt_check_header ((VOID *)SrcFdt);
  if (Ret != 0) {
    return Ret;
  }

  SrcRoot = fdt_path_offset (SrcFdt, "/");
  SrcRsv  = fdt_path_offset (SrcFdt, "/reserved-memory");
  if ((SrcRoot < 0) || (SrcRsv < 0)) {
    return 0;
  }

  Na = fdt_address_cells (SrcFdt, SrcRsv);
  Ns = fdt_size_cells (SrcFdt, SrcRsv);
  if ((Na < 1) || (Ns < 1)) {
    return -FDT_ERR_BADNCELLS;
  }

  DstRsv = fdt_path_offset (Fdt, "/reserved-memory");
  DstRsvCreated = FALSE;
  if (DstRsv < 0) {
    DstRsv = fdt_add_subnode (Fdt, 0, "reserved-memory");
    if (DstRsv < 0) {
      DEBUG ((
        DEBUG_WARN,
        "UpdateReservedMemory: cannot create /reserved-memory (%a)\n",
        fdt_strerror (DstRsv)
        ));
      return DstRsv;
    }

    DstRsvCreated = TRUE;
    Ret = fdt_setprop_empty (Fdt, DstRsv, "ranges");
    if (Ret < 0) {
      return Ret;
    }

    Ret = fdt_setprop_u32 (Fdt, DstRsv, "#address-cells", (UINT32)Na);
    if (Ret < 0) {
      return Ret;
    }

    Ret = fdt_setprop_u32 (Fdt, DstRsv, "#size-cells", (UINT32)Ns);
    if (Ret < 0) {
      return Ret;
    }
  } else if ((fdt_address_cells (Fdt, DstRsv) != Na) ||
             (fdt_size_cells (Fdt, DstRsv) != Ns))
  {
    DEBUG ((DEBUG_ERROR, "UpdateReservedMemory: incompatible reserved-memory cell sizes\n"));
    return -FDT_ERR_BADNCELLS;
  }

  fdt_for_each_property_offset (Prop, SrcFdt, SrcRsv) {
    PropVal = fdt_getprop_by_offset (SrcFdt, Prop, &PropName, &PropLen);
    if ((PropVal != NULL) && (PropLen >= 0)) {
      if (DstRsvCreated || (fdt_getprop (Fdt, DstRsv, PropName, NULL) == NULL)) {
        Ret = fdt_setprop (Fdt, DstRsv, PropName, PropVal, PropLen);
        if (Ret < 0) {
          DEBUG ((
            DEBUG_WARN,
            "UpdateReservedMemory: fail to copy /reserved-memory prop '%a' (%a)\n",
            PropName,
            fdt_strerror (Ret)
            ));
          return Ret;
        }
      }
    }
  }

  fdt_for_each_subnode (Child, SrcFdt, SrcRsv) {
    CONST CHAR8  *ChildName;

    ChildName = fdt_get_name (SrcFdt, Child, NULL);
    if (!IsOpenSbiReservedMemoryNode (ChildName)) {
      continue;
    }

    if (fdt_subnode_offset (Fdt, DstRsv, ChildName) >= 0) {
      continue;
    }

    if (ReservedMemorySubnodeOverlaps (SrcFdt, SrcRsv, Child, Fdt, DstRsv)) {
      DEBUG ((
        DEBUG_INFO,
        "UpdateReservedMemory: skip overlapping OpenSBI reservation '%a'\n",
        ChildName
        ));
      continue;
    }

    Ret = DuplicateSubtree (SrcFdt, Child, Fdt, DstRsv);
    if (Ret < 0) {
      return Ret;
    }
  }

  for (I = 0; ; I++) {
    UINT64  Addr;
    UINT64  Size;

    Ret = fdt_get_mem_rsv (SrcFdt, I, &Addr, &Size);
    if (Ret < 0) {
      break;
    }

    if ((Addr == 0) && (Size == 0)) {
      break;
    }

    if (ReservedMemoryNodeHasOverlappingReg (Fdt, DstRsv, Addr, Size) ||
        FdtHasOverlappingMemReserve (Fdt, Addr, Size))
    {
      DEBUG ((
        DEBUG_INFO,
        "UpdateReservedMemory: skip overlapping memreserve addr=0x%lx size=0x%lx\n",
        Addr,
        Size
        ));
    } else if (!FdtHasMemReserve (Fdt, Addr, Size)) {
      Ret = fdt_add_mem_rsv (Fdt, Addr, Size);
      if (Ret < 0) {
        DEBUG ((
          DEBUG_WARN,
          "UpdateReservedMemory: cannot add memreserve addr=0x%lx size=0x%lx (%a)\n",
          Addr,
          Size,
          fdt_strerror (Ret)
          ));
        return Ret;
      }
    }
  }

  DEBUG ((
    DEBUG_INFO,
    "UpdateReservedMemory: merged OpenSBI reservations into target DTB\n"
    ));

  return 0;
}

STATIC
VOID
UpdatePlatformInfo (
  IN VOID  *Fdt
  )
{
}

STATIC
EFI_STATUS
EFIFdtUpdate (
  IN OUT VOID  *Fdt,
  OUT UINTN    *DtbSize
  )
{
  INTN  Error;

  Error = fdt_check_header (Fdt);
  if (0 != Error) {
    DEBUG ((DEBUG_ERROR, "ERROR: Device Tree header not valid (%a)\n", fdt_strerror (Error)));
    return EFI_INVALID_PARAMETER;
  }

  UpdateSerialNumber (Fdt);
  UpdatePartNumber (Fdt);
  UpdateMacAddr (Fdt);

  Error = UpdateMemoryNode (Fdt);
  if (Error < 0) {
    goto FdtUpdateError;
  }

  Error = UpdateReservedMemory (Fdt);
  if (Error < 0) {
    goto FdtUpdateError;
  }

  UpdatePlatformInfo (Fdt);

  *DtbSize = (UINTN)fdt_totalsize (Fdt);
  return EFI_SUCCESS;

FdtUpdateError:
  DEBUG ((DEBUG_ERROR, "Device Tree fixup failed (%a)\n", fdt_strerror (Error)));
  if (Error == -FDT_ERR_NOSPACE) {
    *DtbSize += 0x10000;
    return EFI_BUFFER_TOO_SMALL;
  }

  return EFI_DEVICE_ERROR;
}

STATIC
EFI_STATUS EFIAPI
EfiDeviceTreeFixup (
  IN EFI_DT_FIXUP_PROTOCOL  *This,
  IN OUT VOID               *Dtb,
  IN OUT UINTN              *BufferSize,
  IN UINT32                 Flags
  )
{
  UINTN  RequiredSize;
  UINTN  TotalSize;
  EFI_STATUS  Status;

  DEBUG ((DEBUG_VERBOSE, "Dtb address: %p, %d", Dtb, Flags));

  if (!Dtb || !BufferSize || !Flags || (Flags & ~EFI_DT_ALL)) {
    return EFI_INVALID_PARAMETER;
  }

  if (fdt_check_header (Dtb)) {
    return EFI_INVALID_PARAMETER;
  }

  //
  // Cache the original FDT (installed by FdtDxe) lazily on first invocation.
  // All DXE drivers have dispatched by the time an OS loader calls us, so
  // the Configuration Table is guaranteed to be populated now.
  //
  if (mOriginalFdt == NULL) {
    CacheOriginalFdt ();
  }

  if (Flags & EFI_DT_APPLY_FIXUPS) {
    // reserve more dtb space
    RequiredSize = fdt_off_dt_strings (Dtb) +
                   fdt_size_dt_strings (Dtb) + 0x4000;
    TotalSize = fdt_totalsize (Dtb);
    if (RequiredSize < TotalSize) {
      RequiredSize = TotalSize;
    }

    if (RequiredSize > *BufferSize) {
      *BufferSize = RequiredSize;
      return EFI_BUFFER_TOO_SMALL;
    }

    // expand dtb size for further modification
    fdt_set_totalsize (Dtb, *BufferSize);
    Status = EFIFdtUpdate (Dtb, BufferSize);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "failed to process device tree (%r)\n", Status));
      return Status;
    }

    // set the correct size
    fdt_set_totalsize (Dtb, *BufferSize);
  }

  if (Flags & EFI_DT_RESERVE_MEMORY) {
    ReserveFdtMemory (Dtb);
  }

  //
  // EFI_DT_INSTALL_TABLE: replace the FDT in the UEFI System Configuration
  // Table with the patched copy, so subsequent DXE drivers and OS loaders
  // see the patched DTB when consulting gFdtTableGuid.
  //
  if (Flags & EFI_DT_INSTALL_TABLE) {
    Status = gBS->InstallConfigurationTable (&gFdtTableGuid, Dtb);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "FdtFixup: failed to install patched DTB (%r)\n", Status));
      return Status;
    }

    DEBUG ((DEBUG_INFO, "FdtFixup: installed patched DTB in Configuration Table\n"));
  }

  return EFI_SUCCESS;
}

//
// fdt fixup Protocol instance
//
STATIC EFI_DT_FIXUP_PROTOCOL  mFdtFixup = {
  EFI_DT_FIXUP_PROTOCOL_REVISION,
  EfiDeviceTreeFixup
};

/**
  Cache the FDT installed in the UEFI Configuration Table by FdtDxe, so we
  can copy OpenSBI's reserved-memory fixups into the OS-supplied DTB when
  EFI_DT_FIXUP_PROTOCOL.Fixup is invoked.
**/
STATIC
VOID
CacheOriginalFdt (
  VOID
  )
{
  UINTN  Index;

  if ((gST == NULL) || (gST->ConfigurationTable == NULL)) {
    return;
  }

  for (Index = 0; Index < gST->NumberOfTableEntries; Index++) {
    if (CompareGuid (
          &gST->ConfigurationTable[Index].VendorGuid,
          &gFdtTableGuid
          ))
    {
      mOriginalFdt = gST->ConfigurationTable[Index].VendorTable;
      if ((mOriginalFdt == NULL) || (fdt_check_header (mOriginalFdt) != 0)) {
        DEBUG ((DEBUG_WARN, "FdtFixup: Configuration Table FDT is invalid\n"));
        mOriginalFdt = NULL;
        return;
      }

      DEBUG ((
        DEBUG_INFO,
        "FdtFixup: cached original FDT at %p (size=0x%lx)\n",
        mOriginalFdt,
        (UINT64)fdt_totalsize (mOriginalFdt)
        ));
      return;
    }
  }

  DEBUG ((DEBUG_WARN, "FdtFixup: original FDT not found in Configuration Table\n"));
}

EFI_STATUS
EFIAPI
FdtFixupInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;

  ASSERT_PROTOCOL_ALREADY_INSTALLED (NULL, &gEfiFdtFixupProtocolGuid);
  Status = gBS->InstallMultipleProtocolInterfaces (
                                                   &mHandle,
                                                   &gEfiFdtFixupProtocolGuid,
                                                   &mFdtFixup,
                                                   NULL
                                                   );
  ASSERT_EFI_ERROR (Status);

  // Locate the PlatformInfo protocol
  Status = gBS->LocateProtocol (
                                &gSpacemitPlatformInfoProtocolGuid,
                                NULL,
                                (void **)&mPlatformInfoProtocol
                                );
  ASSERT_EFI_ERROR (Status);

  return Status;
}
