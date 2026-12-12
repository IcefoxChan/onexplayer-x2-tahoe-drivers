/*
 * ONEXPLAYER X2 (Panther Lake, USB4 Router TDM0 8086:E433 at 00:0D.2)
 * SSDT-TDM0-FWCM.dsl: OPTIONAL — Switch USB4/Thunderbolt TDM0 from Windows SW CM to Firmware CM
 *
 * Verified against ONEXPLAYER X2 SSDH.dsl (TcssSsdt):
 * - Line 1265: \_SB.PC00.TDM0
 * - Line 1309: Name (SCME, Zero)
 * - Line 1480: Name (SD3C, Zero)
 * - Line 1864: Method (CHCM, 1, Serialized) — "iTBT CHCM - Switch CM mode to Arg0"
 *
 * Disabled by default in config.plist. Enable if booting macOS after Windows leaves USB4 / Type-C
 * ports dead (Windows switches TDM0 into OS Software Connection Manager mode, which macOS lacks
 * a driver for; invoking CHCM (Zero) restores Firmware CM and blocks RTD3 D3Cold via SD3C=1).
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "TDM0FWCM", 0x00000000)
{
    External (_SB_.OSCM, IntObj)
    External (_SB_.PC00, DeviceObj)
    External (_SB_.PC00.TDM0, DeviceObj)
    External (_SB_.PC00.TDM0._STA, MethodObj)    // 0 Arguments
    External (_SB_.PC00.TDM0.CHCM, MethodObj)    // 1 Arguments
    External (_SB_.PC00.TDM0.SCME, IntObj)
    External (_SB_.PC00.TDM0.SD3C, IntObj)
    External (_SB_.PC00.TDM0.VDID, FieldUnitObj)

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
