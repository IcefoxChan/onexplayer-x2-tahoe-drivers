/*
 * SSDT-XOSI.dsl — Tailored for ONEXPLAYER X2 (Intel Panther Lake-P)
 *
 * Verified against dumped ONEXPLAYER X2 DSDT.aml (_SB.PC00._INI) & SSDD.aml (CpuSsdt):
 *   - DSDT _SB.PC00._INI checks _OSI ("Windows 2001" .. "Windows 2015") to set OSYS.
 *   - Returning One for "Windows 2015" sets OSYS = 0x07DF (Windows 10/11 path),
 *     enabling modern ACPI behavior in SSDD (GCAP: OSYS >= 0x07DF) while avoiding
 *     Windows 2012 (0x07DC) legacy XHCI DUAM quirks in DSDT.
 *   - Note: ONEXPLAYER X2 TPL1 (NVTK0603) and GPI0..GPI5 do NOT gate _STA/_CRS on OSYS,
 *     so SSDT-XOSI is supplementary rather than the sole I2C enabler on this firmware.
 *
 * REQUIRED paired OpenCore ACPI -> Patch entry:
 *   Comment: Change _OSI to XOSI
 *   Count:   0
 *   Enabled: true
 *   Find:    5F4F5349 (HEX)
 *   Replace: 584F5349 (HEX)
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "XOSI", 0x00001000)
{
    Method (XOSI, 1, NotSerialized)
    {
        Local0 = Package (0x0E)
        {
            "Windows",
            "Windows 2001",
            "Windows 2001 SP2",
            "Windows 2006",
            "Windows 2006 SP1",
            "Windows 2006.1",
            "Windows 2009",
            "Windows 2012",
            "Windows 2013",
            "Windows 2015",
            "Windows 2016",
            "Windows 2017",
            "Windows 2018",
            "Windows 2020"
        }
        If (_OSI ("Darwin"))
        {
            Return ((Ones != Match (Local0, MEQ, Arg0, MTR, Zero, Zero)))
        }
        Else
        {
            Return (_OSI (Arg0))
        }
    }
}
