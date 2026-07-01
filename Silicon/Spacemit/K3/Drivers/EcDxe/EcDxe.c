/** @file
 *  SpacemiT K3 Embedded Controller DXE driver.
 *
 *  Reads EC firmware version at DXE init and logs it.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/EcLib.h>

EFI_STATUS
EFIAPI
EcDxeEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  UINT8       Major;
  UINT8       Minor;

  //
  // Use EcGetVersion() (OEM command 0x90) which is serviced directly by the EC
  // and returns the version unconditionally, without requiring ACPI mode to be
  // active. EcRead(0x00) would return stale/zero data at this pre-OS DXE stage.
  //
  Status = EcGetVersion (&Major, &Minor);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: failed to read EC version: %r\n", __func__, Status));
    return EFI_SUCCESS;   // non-fatal
  }

  DEBUG ((DEBUG_INFO, "%a: EC firmware version %02x.%02x\n", __func__, Major, Minor));
  return EFI_SUCCESS;
}
