/*
 * SSDT-EC-USBX-OXPX2.dsl — Embedded Controller Stub, USBX Power & USB4 FW-CM Reset
 * Tailored for ONEXPLAYER X2 (Intel Panther Lake-P)
 *
 * Verified directly from dumped ONEXPLAYER X2 DSDT.aml & SSDH.aml (TcssSsdt):
 *   1. Real Embedded Controller is \_SB.PC00.LPCB.H_EC (PNP0C09, I/O 0x62/0x66),
 *      which owns BAT0 (PNP0C0A), ADP1 (ACPI0003), and LID0 (PNP0C0D).
 *      Because macOS AppleUSBHostResources (TypeCBPC) waits indefinitely for an ACPI
 *      device named literally "EC" (documented on Panther Lake by lems-hardware Attempt 33),
 *      we publish a Darwin-only dummy \_SB.PC00.LPCB.EC (ACID0001) with NO register
 *      resources while leaving H_EC completely untouched and active.
 *   2. Publishes \_SB.USBX with standard Apple USB power properties.
 *   3. Windows 11 switches \_SB.PC00.TDM0 (8086:E433 USB4 Host Router) into Software
 *      Connection Manager (USB4_MS_CM) mode. macOS has no USB4 SW-CM driver for Panther
 *      Lake TDM0, which can leave Type-C ports dead or in RTD3 D3Cold after warm-rebooting
 *      from Windows. Under _OSI ("Darwin"), \_SB.PC00.TBFX invokes TDM0.CHCM (Zero) to
 *      restore Firmware CM + Connect Topology and sets TDM0.SD3C = One to block D3Cold
 *      (exact methods verified in ONEXPLAYER X2 SSDH.dsl lines 1265-1927).
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "ECUSBX", 0x00001000)
{
    External (_SB_.OSCM, FieldUnitObj)
    External (_SB_.PC00, DeviceObj)
    External (_SB_.PC00.LPCB, DeviceObj)
    External (_SB_.PC00.TDM0, DeviceObj)
    External (_SB_.PC00.TDM0._STA, MethodObj)    // 0 Arguments
    External (_SB_.PC00.TDM0.CHCM, MethodObj)    // 1 Arguments
    External (_SB_.PC00.TDM0.SCME, IntObj)
    External (_SB_.PC00.TDM0.SD3C, IntObj)
    External (_SB_.PC00.TDM0.VDID, FieldUnitObj)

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

    Scope (\_SB.PC00)
    {
        Device (TBFX)
        {
            Name (_HID, "ACID0002")

            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }

            Method (_INI, 0, Serialized)
            {
                If (_OSI ("Darwin"))
                {
                    If ((CondRefOf (\_SB.PC00.TDM0._STA) && (\_SB.PC00.TDM0._STA () != Zero)))
                    {
                        If ((CondRefOf (\_SB.PC00.TDM0.VDID) && (\_SB.PC00.TDM0.VDID != 0xFFFFFFFF)))
                        {
                            If (CondRefOf (\_SB.PC00.TDM0.CHCM))
                            {
                                \_SB.PC00.TDM0.CHCM (Zero)
                            }

                            If (CondRefOf (\_SB.PC00.TDM0.SCME))
                            {
                                \_SB.PC00.TDM0.SCME = Zero
                            }

                            If (CondRefOf (\_SB.OSCM))
                            {
                                \_SB.OSCM = Zero
                            }

                            If (CondRefOf (\_SB.PC00.TDM0.SD3C))
                            {
                                \_SB.PC00.TDM0.SD3C = One
                            }
                        }
                    }
                }
            }
        }
    }
}
