/*
 * ONEXPLAYER X2 (Panther Lake, Intel Arc B370 8086:B081)
 * SSDT-PNLF.dsl: Minimal Xe3-safe ACPI backlight device (APP0002) under \_SB.PC00.GFX0
 *
 * Verified against ONEXPLAYER X2 DSDT.dsl & SSDF.dsl (IgfxSsdt):
 * - \_SB.PC00.GFX0 (_ADR 0x00020000) owns DD1F (_BCL/_BCM/_BQC); NO PNLF exists in firmware.
 * - Intentionally does NOT touch legacy Skylake/CoffeeLake BAR1 PWM MMIO registers
 *   (0xC8250 etc.), which have a completely different register map on Xe3 (Panther Lake).
 * - Matches Mubai Panther Lake verified SSDT-PNLF layout (_UID 0x13, _STA 0x0B under Darwin).
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "PNLF", 0x00000000)
{
    External (_SB_.PC00.GFX0, DeviceObj)

    Scope (\_SB.PC00.GFX0)
    {
        Device (PNLF)
        {
            Name (_HID, EisaId ("APP0002"))
            Name (_CID, "backlight")
            Name (_UID, 0x13)
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0B)
                }

                Return (Zero)
            }
        }
    }
}
