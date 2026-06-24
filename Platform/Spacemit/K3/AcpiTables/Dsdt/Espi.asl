/** @file
  eSPI host controller bridge (parent scope for the Embedded Controller
  and the 8042-compatible PS/2 Keyboard Controller).

  Copyright (c) 2026, SpacemiT Co., Ltd. All rights reserved.<BR>

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

Scope (_SB)
{
  Device (ESPI) {
    Name (_HID, "SPMT0010")
    Name (_UID, 0)

    Name (_DEP, Package () { \_SB.IC00 })

    Name (_CRS, ResourceTemplate () {
      QWordMemory (
        ResourceProducer,
        PosDecode,
        MinFixed,
        MaxFixed,
        NonCacheable,
        ReadWrite,
        0x0,
        0xCAC8C000,
        0xCAC8CFFF,
        0x00000000000,
        0x1000
      )
      QWordMemory (
        ResourceProducer,
        PosDecode,
        MinFixed,
        MaxFixed,
        NonCacheable,
        ReadWrite,
        0x0,
        0x86000000,
        0x87FFFFFF,
        0x00000000000,
        0x2000000
      )
      Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 153 }
      Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 152 }
    })

    Name (_DSD, Package () {
      ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
      Package () {
        Package (2) { "pr-mem-base-shm", 0x84000000 },
        Package (2) { "pr-mem-size-shm", 0x02000000 },
        Package (2) { "pr-mem-base-io", 0x86000000 },
        Package (2) { "pr-mem-size-io", 0x02000000 },
        Package (2) { "operating-frequency", 20 },
        Package (2) { "watchdog-timeout", 0xFFFF },
        Package (2) { "io-mode", "single" },
        Package (2) { "alert-mode", "io1" },
        Package (2) { "alert-type", "open-drain" },
        Package (2) { "crc-enable", 1 },
        Package (2) { "auto-gating-enable", 1 },
        Package (2) { "peripheral-channel-enable", 1 },
        Package (2) { "vwire-channel-enable", 1 },
        Package (2) { "oob-channel-enable", 1 },
        Package (2) { "flash-channel-enable", 1 }
      }
    })

    //
    // PS/2 Keyboard Controller (8042-compatible KBC).
    //
    // IO resources 0x0060 (data) and 0x0064 (cmd/status) are routed
    // through the eSPI host I/O window and translated to logic_pio
    // logical addresses by the eSPI parent driver before the child
    // platform_device is created.
    //
    // The "espi-vw-irq" _DSD property tells the spacemit-k3-kbc serio
    // driver which eSPI VW SERIRQ line carries the KBC OBF (output-buffer-
    // full) interrupt: SERIRQ 1 is the standard PC keyboard interrupt.
    //
    Device (KBC0) {
      Name (_HID, EISAID ("PNP0303"))   // Standard 101/102-Key Keyboard
      Name (_UID, 0)
      Name (_CRS, ResourceTemplate () {
        IO (Decode16, 0x0060, 0x0060, 0x01, 0x01)   // Data port
        IO (Decode16, 0x0064, 0x0064, 0x01, 0x01)   // Command/status port
      })
      Name (_DSD, Package () {
        ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "espi-vw-irq", 1 }   // VW SERIRQ 1 = KBC OBF
        }
      })
    }
  }
}
