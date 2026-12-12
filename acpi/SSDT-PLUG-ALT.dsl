/*
 * ONEXPLAYER X2 (Intel Arc G3 / Panther Lake 14-core, CPUID 0x000C06C2)
 * SSDT-PLUG-ALT.dsl: Legacy ACPI Processor objects + XCPM plugin-type=1
 *
 * Verified against ONEXPLAYER X2 firmware dumps:
 * - DSDT.dsl lines 24624-24908 declare PR00..PR47 as Device (ACPI0007) under \_SB
 *   with NO legacy Processor objects.
 * - APIC.dsl (MADT, Type-0 Local APIC) exposes exactly 14 enabled cores:
 *     Processor IDs 0x00..0x0D (Local APIC IDs: 0x00,0x08 [P]; 0x10..0x1E [E]; 0x40..0x46 [LP-E])
 * - FADT.dsl PM1A Event Block = 0x00001800 -> PBlockAddress = 0x00001810 (length 0x06).
 *
 * Scoped strictly to _OSI ("Darwin"); Windows/Linux see the native firmware objects untouched.
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "CpuPlugA", 0x00003000)
{
    External (_SB_, DeviceObj)

    Scope (\_SB)
    {
        Processor (CP00, 0x00, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, Zero)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }

            Method (_DSM, 4, NotSerialized)
            {
                If ((Arg2 == Zero))
                {
                    Return (Buffer (One)
                    {
                        0x03
                    })
                }

                Return (Package (0x02)
                {
                    "plugin-type",
                    One
                })
            }
        }

        Processor (CP01, 0x01, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x01)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP02, 0x02, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x02)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP03, 0x03, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x03)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP04, 0x04, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x04)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP05, 0x05, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x05)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP06, 0x06, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x06)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP07, 0x07, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x07)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP08, 0x08, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x08)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP09, 0x09, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x09)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP10, 0x0A, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x0A)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP11, 0x0B, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x0B)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP12, 0x0C, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x0C)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }
        }

        Processor (CP13, 0x0D, 0x00001810, 0x06)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0x0D)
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
