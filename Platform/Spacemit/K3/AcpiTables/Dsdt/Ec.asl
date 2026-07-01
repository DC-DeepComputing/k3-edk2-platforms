/** @file
  Embedded Controller (ACPI EC) device. Child of the eSPI host bridge.

  The EC command/data registers appear as SystemIO ports 0x62 (data) and
  0x66 (command/status). On this RISC-V platform those ports are serviced by
  the eSPI controller's host I/O window; the kernel registers that window as a
  logic_pio range so the standard acpi/ec.c inb/outb path reaches them.

  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.<BR>

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

Scope (_SB.ESPI)
{
  Device (EC0) {
    Name (_HID, EISAID ("PNP0C09"))
    Name (_UID, 0)

    Name (_CRS, ResourceTemplate () {
      IO (Decode16, 0x0062, 0x0062, 0x01, 0x01)
      IO (Decode16, 0x0066, 0x0066, 0x01, 0x01)
    })

    OperationRegion (ECF2, EmbeddedControl, 0x00, 0x100)
    Field (ECF2, ByteAcc, Lock, Preserve) {
      ECVR, 8,
      ECST, 8,
      Offset (0x10),
      ACPR, 8,
      PSRC, 8,
      Offset (0x20),
      BSTA, 8,
      BCAP, 8,
      BVLT, 16,
      BCUR, 16,
      BDCP, 16,
      BFCP, 16,
      BPRS, 8,
      Offset (0x30),
      TMP0, 8,
      TMP1, 8,
      TMP2, 8,
      TMP3, 8,
      Offset (0x38),
      FAN0, 16,
      FDTY, 8,
      FTGT, 16,
      Offset (0x40),
      LEDS, 8,
      Offset (0x48),
      LIDS, 8,
      PWRB, 8,
      KBST, 8
    }

    Method (_Q01, 0, NotSerialized) {
      Notify (\_SB.ESPI.EC0, 0x80)
    }

    Method (SLED, 1, Serialized) {
      Store (Arg0, LEDS)
    }

    Method (GLED, 0, NotSerialized) {
      Return (LEDS)
    }
  }
}
