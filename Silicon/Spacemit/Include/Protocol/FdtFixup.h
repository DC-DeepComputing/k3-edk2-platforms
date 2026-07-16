/** @file
  EFI device tree fixup protocol definitions.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SPACEMIT_FDT_FIXUP_PROTOCOL_H_
#define SPACEMIT_FDT_FIXUP_PROTOCOL_H_

#include <Uefi/UefiBaseType.h>

#define EFI_DT_FIXUP_PROTOCOL_GUID \
  { \
    0xe617d64c, 0xfe08, 0x46da, { 0xf4, 0xdc, 0xbb, 0xd5, 0x87, 0x0c, 0x73, 0x00 } \
  }

#define EFI_DT_FIXUP_PROTOCOL_REVISION  0x00010000

#define EFI_DT_APPLY_FIXUPS    0x00000001
#define EFI_DT_RESERVE_MEMORY  0x00000002
#define EFI_DT_INSTALL_TABLE   0x00000004

#define EFI_DT_ALL  (EFI_DT_APPLY_FIXUPS | EFI_DT_RESERVE_MEMORY | EFI_DT_INSTALL_TABLE)

typedef struct _EFI_DT_FIXUP_PROTOCOL EFI_DT_FIXUP_PROTOCOL;

typedef
EFI_STATUS
(EFIAPI *EFI_FDT_FIXUP_PROTOCOL_FIXUP)(
  IN     EFI_DT_FIXUP_PROTOCOL  *This,
  IN OUT VOID                   *Dtb,
  IN OUT UINTN                  *BufferSize,
  IN     UINT32                 Flags
  );

struct _EFI_DT_FIXUP_PROTOCOL {
  UINT64                        Revision;
  EFI_FDT_FIXUP_PROTOCOL_FIXUP  Fixup;
};

#endif
