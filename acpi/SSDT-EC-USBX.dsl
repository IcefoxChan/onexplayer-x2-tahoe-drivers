/*
 * ONEXPLAYER X2 (Panther Lake)
 * SSDT-EC-USBX.dsl: Dummy Darwin-only EC device + USBX power properties
 *
 * Verified against ONEXPLAYER X2 DSDT.dsl:
 * - PCI root bridge is \_SB.PC00; LPC/eSPI bridge is \_SB.PC00.LPCB (0x001F0000, 8086:E402).
 * - Real embedded controller is \_SB.PC00.LPCB.H_EC (PNP0C09, lines 6105-6669), which owns
 *   BAT0 (PNP0C0A), ADP1 (ACPI0003), LID0 (PNP0C0D), and EC OperationRegion ECF2 (0x62/0x66).
 * - H_EC MUST remain enabled and untouched for battery/AC/lid support (with ECEnabler.kext
 *   handling 16-bit ECF2 battery fields B1DC/B1FV/B1FC/B1CR/B1RC/B1VT).
 * - macOS AppleBusPowerController / AppleUSBHostResources waits indefinitely for an ACPI
 *   device literally named "EC" (without it, xHCI startup stalls before Recovery GUI).
 * - Adding a Darwin-only fake Device (EC) with _HID "ACID0001" under \_SB.PC00.LPCB satisfies
 *   macOS without conflicting with H_EC.
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "SsdtEC", 0x00001000)
{
    External (_SB_, DeviceObj)
    External (_SB_.PC00.LPCB, DeviceObj)

    Scope (\_SB.PC00.LPCB)
    {
        Device (EC)
        {
            Name (_HID, "ACID0001")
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

    Scope (\_SB)
    {
        Device (USBX)
        {
            Name (_ADR, Zero)
            Method (_DSM, 4, NotSerialized)
            {
                If ((Arg2 == Zero))
                {
                    Return (Buffer (One)
                    {
                        0x03
                    })
                }

                Return (Package (0x08)
                {
                    "kUSBSleepPowerSupply",
                    0x13EC,
                    "kUSBSleepPortCurrentLimit",
                    0x0834,
                    "kUSBWakePowerSupply",
                    0x13EC,
                    "kUSBWakePortCurrentLimit",
                    0x0834
                })
            }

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
