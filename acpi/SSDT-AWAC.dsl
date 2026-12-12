/*
 * ONEXPLAYER X2 (Panther Lake)
 * SSDT-AWAC.dsl: Disable AWAC (ACPI000E) and enable legacy RTC (PNP0B00) under macOS
 *
 * Verified against ONEXPLAYER X2 DSDT.dsl:
 * - Line 1743: STAS (8-bit field in GNVS)
 * - Line 5191: \_SB.PC00.AWAC (ACPI000E) -> _STA returns 0x0F when STAS == Zero, else Zero
 * - Line 37575: \_SB.PC00.LPCB.RTC (PNP0B00) -> _STA returns 0x0F when STAS == One, else Zero
 * - STAS is not modified anywhere else in DSDT or any SSDT.
 *
 * Under Darwin only, setting STAS = One turns off AWAC and activates the real DSDT RTC
 * so AppleRTC attaches natively without duplicating PNP0B00.
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "NOAWAC", 0x00000000)
{
    External (STAS, FieldUnitObj)

    Scope (\)
    {
        Method (_INI, 0, NotSerialized)
        {
            If (_OSI ("Darwin"))
            {
                STAS = One
            }
        }
    }
}
