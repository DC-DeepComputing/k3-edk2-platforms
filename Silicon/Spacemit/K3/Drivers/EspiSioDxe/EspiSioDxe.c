/** @file
 *  SpacemiT K3 eSPI Super-I/O bridge DXE driver.
 *
 *  Installs EFI_SIO_PROTOCOL and a PNP0303 ACPI device path on a new
 *  handle so that the upstream Ps2KeyboardDxe driver binding can locate
 *  and attach to the KBC exposed through the eSPI I/O window.
 *
 *  The SIO protocol methods are stubs: Ps2KeyboardDxe only uses the
 *  protocol as a binding token and never calls RegisterAccess or
 *  GetResources.  Port addresses (0x60/0x64) are hardcoded in
 *  Ps2KeyboardDxe itself.
 *
 *  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 **/

#include <Uefi.h>
#include <Guid/ConsoleInDevice.h>
#include <IndustryStandard/Acpi.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/Espi.h>
#include <Protocol/SuperIo.h>

#define KBC_DATA_PORT  0x60
#define KBC_CMD_PORT   0x64
#define KBC_STS_OBF    BIT0
#define KBC_STS_IBF    BIT1
#define KBC_CMD_SELF_TEST  0xAA
#define KBC_CMD_WRITE_CCB  0x60
#define KBC_CMD_READ_CCB   0x20
#define KBC_SELF_TEST_OK   0x55
#define KBC_CCB_VALUE      0x67
#define KBC_HANDSHAKE_TIMEOUT_US  500000
#define KBC_POLL_STEP_US          10
#define ESPI_LINK_WAIT_US         2000000
#define ESPI_LINK_POLL_US         1000

//
// Minimal ACPI device path for a standard PS/2 keyboard controller
// (PNP0303, UID 0).  Ps2KeyboardDxe::Supported() walks the device
// path on the controller handle and checks for exactly this node.
//
#pragma pack(1)
typedef struct {
  ACPI_HID_DEVICE_PATH        Kbc;
  EFI_DEVICE_PATH_PROTOCOL    End;
} KBC_DEVICE_PATH;
#pragma pack()

STATIC KBC_DEVICE_PATH  mKbcDevicePath = {
  {
    {
      ACPI_DEVICE_PATH,
      ACPI_DP,
      { sizeof (ACPI_HID_DEVICE_PATH),     0 }
    },
    EISA_PNP_ID (0x303), // PNP0303 — standard 8042 PS/2 KBC
    0                    // UID 0
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 }
  }
};

/* ------------------------------------------------------------------ */
/*  EFI_SIO_PROTOCOL stubs                                             */
/* ------------------------------------------------------------------ */

STATIC
EFI_STATUS
EFIAPI
SioRegisterAccess (
  IN CONST EFI_SIO_PROTOCOL  *This,
  IN       BOOLEAN           Write,
  IN       BOOLEAN           ExitCfgMode,
  IN       UINT8             Register,
  IN OUT   UINT8             *Value
  )
{
  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
EFIAPI
SioGetResources (
  IN  CONST EFI_SIO_PROTOCOL          *This,
  OUT       ACPI_RESOURCE_HEADER_PTR  *Resources
  )
{
  *Resources = (ACPI_RESOURCE_HEADER_PTR) {
    .SmallHeader = NULL
  };
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
SioSetResources (
  IN CONST EFI_SIO_PROTOCOL          *This,
  IN       ACPI_RESOURCE_HEADER_PTR  Resources
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
SioPossibleResources (
  IN  CONST EFI_SIO_PROTOCOL          *This,
  OUT       ACPI_RESOURCE_HEADER_PTR  *ResourceList
  )
{
  *ResourceList = (ACPI_RESOURCE_HEADER_PTR) {
    .SmallHeader = NULL
  };
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
SioModify (
  IN CONST EFI_SIO_PROTOCOL         *This,
  IN CONST EFI_SIO_REGISTER_MODIFY  *Command,
  IN       UINTN                    Count
  )
{
  return EFI_UNSUPPORTED;
}

STATIC EFI_SIO_PROTOCOL  mSioProtocol = {
  SioRegisterAccess,
  SioGetResources,
  SioSetResources,
  SioPossibleResources,
  SioModify
};

STATIC
EFI_STATUS
KbcWaitIbfClear (
  IN SPACEMIT_K3_ESPI_PROTOCOL  *Espi
  )
{
  UINTN       Waited;
  UINT8       Sts;
  EFI_STATUS  Status;

  for (Waited = 0; Waited < KBC_HANDSHAKE_TIMEOUT_US; Waited += KBC_POLL_STEP_US) {
    Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    if (Sts == 0xFF) {
      return EFI_NO_RESPONSE;
    }

    if ((Sts & KBC_STS_IBF) == 0) {
      return EFI_SUCCESS;
    }

    MicroSecondDelay (KBC_POLL_STEP_US);
  }

  return EFI_TIMEOUT;
}

STATIC
EFI_STATUS
KbcWaitObfSet (
  IN  SPACEMIT_K3_ESPI_PROTOCOL  *Espi,
  OUT UINT8                      *Data
  )
{
  UINTN       Waited;
  UINT8       Sts;
  EFI_STATUS  Status;

  for (Waited = 0; Waited < KBC_HANDSHAKE_TIMEOUT_US; Waited += KBC_POLL_STEP_US) {
    Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    if (Sts == 0xFF) {
      return EFI_NO_RESPONSE;
    }

    if ((Sts & KBC_STS_OBF) != 0) {
      return Espi->IoRead8 (Espi, KBC_DATA_PORT, Data);
    }

    MicroSecondDelay (KBC_POLL_STEP_US);
  }

  return EFI_TIMEOUT;
}

STATIC
EFI_STATUS
KbcWriteCmd (
  IN SPACEMIT_K3_ESPI_PROTOCOL  *Espi,
  IN UINT8                      Cmd
  )
{
  EFI_STATUS  Status;

  Status = KbcWaitIbfClear (Espi);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return Espi->IoWrite8 (Espi, KBC_CMD_PORT, Cmd);
}

STATIC
EFI_STATUS
KbcWriteData (
  IN SPACEMIT_K3_ESPI_PROTOCOL  *Espi,
  IN UINT8                      Data
  )
{
  EFI_STATUS  Status;

  Status = KbcWaitIbfClear (Espi);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return Espi->IoWrite8 (Espi, KBC_DATA_PORT, Data);
}

STATIC
EFI_STATUS
EspiWaitLinkReady (
  IN SPACEMIT_K3_ESPI_PROTOCOL  *Espi
  )
{
  UINTN  Waited;

  if (Espi->LinkReady (Espi)) {
    return EFI_SUCCESS;
  }

  Espi->Recover (Espi);
  for (Waited = 0; Waited < ESPI_LINK_WAIT_US; Waited += ESPI_LINK_POLL_US) {
    if (Espi->LinkReady (Espi)) {
      return EFI_SUCCESS;
    }

    MicroSecondDelay (ESPI_LINK_POLL_US);
  }

  return EFI_NOT_READY;
}

STATIC
EFI_STATUS
KbcPreflight8042 (
  IN SPACEMIT_K3_ESPI_PROTOCOL  *Espi
  )
{
  EFI_STATUS  Status;
  UINT8       Sts;
  UINT8       Rsp;
  UINT8       Ccb;

  Status = Espi->IoRead8 (Espi, KBC_CMD_PORT, &Sts);
  if (EFI_ERROR (Status) || (Sts == 0xFF)) {
    return EFI_ERROR (Status) ? Status : EFI_NO_RESPONSE;
  }

  if ((Sts & KBC_STS_OBF) != 0) {
    Espi->IoRead8 (Espi, KBC_DATA_PORT, &Rsp);
  }

  Status = KbcWriteCmd (Espi, KBC_CMD_SELF_TEST);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = KbcWaitObfSet (Espi, &Rsp);
  if (EFI_ERROR (Status) || (Rsp != KBC_SELF_TEST_OK)) {
    return EFI_ERROR (Status) ? Status : EFI_DEVICE_ERROR;
  }

  Status = KbcWriteCmd (Espi, KBC_CMD_WRITE_CCB);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = KbcWriteData (Espi, KBC_CCB_VALUE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = KbcWriteCmd (Espi, KBC_CMD_READ_CCB);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = KbcWaitObfSet (Espi, &Ccb);
  if (EFI_ERROR (Status) || (Ccb != KBC_CCB_VALUE)) {
    return EFI_ERROR (Status) ? Status : EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

/* ------------------------------------------------------------------ */
/*  Driver entry point                                                  */
/* ------------------------------------------------------------------ */

EFI_STATUS
EFIAPI
EspiSioDxeEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                 Status;
  EFI_HANDLE                 Handle;
  SPACEMIT_K3_ESPI_PROTOCOL  *Espi;

  Status = gBS->LocateProtocol (
                  &gSpacemitK3EspiProtocolGuid,
                  NULL,
                  (VOID **)&Espi
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EspiWaitLinkReady (Espi);
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Status = KbcPreflight8042 (Espi);
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gEfiSioProtocolGuid,
                  &mSioProtocol,
                  &gEfiDevicePathProtocolGuid,
                  &mKbcDevicePath,
                  &gEfiConsoleInDeviceGuid,
                  NULL,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: InstallMultipleProtocolInterfaces failed: %r\n",
      __func__,
      Status
      ));
  }

  return Status;
}
