/*
 * ONEXPLAYER X2 (Panther Lake)
 * SSDT-SBUS.dsl: Expose SMBus BUS0 child under \_SB.PC00.SBUS for AppleSMBusController
 *
 * Verified against ONEXPLAYER X2 DSDT.dsl:
 * - Line 7749: \_SB.PC00.SBUS (_ADR 0x001F0004, Intel SMBus 8086:E422) exists with NO BUS0 child.
 * - Line 4553: \_SB.PC00.MC (_ADR Zero, PCI 00:00.0 Host Bridge 8086:B022) ALREADY exists,
 *   so we intentionally do NOT create a duplicate MCHC device at _ADR Zero.
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "SBUS", 0x00000000)
{
    External (_SB_.PC00.SBUS, DeviceObj)

    Scope (\_SB.PC00.SBUS)
    {
        Device (BUS0)
        {
            Name (_CID, "smbus")
            Name (_ADR, Zero)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }
    }
}
