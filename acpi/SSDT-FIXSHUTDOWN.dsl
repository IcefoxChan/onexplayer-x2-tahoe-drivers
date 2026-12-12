/*
 * ONEXPLAYER X2 (Panther Lake)
 * SSDT-FIXSHUTDOWN.dsl: Clear xHCI / TCSS xHCI / TDM0 PME_En on macOS S5 shutdown
 *
 * Verified against ONEXPLAYER X2 DSDT.dsl & SSDH.dsl (TcssSsdt):
 * - DSDT.dsl line 4532: Method (_PTS, 1, NotSerialized) (renamed to ZPTS via OpenCore ACPI>Patch,
 *   unique 5-byte match 5F 50 54 53 01 -> 5A 50 54 53 01 at offset 0x9715).
 * - SSDH.dsl line 785: \_SB.PC00.TXHC.PMEE (TCSS xHCI 00:0D.0, 8086:E431, PCI PMCSR offset 0x75 bit 0)
 * - SSDH.dsl line 1296: \_SB.PC00.TDM0.PMEE (USB4 Router 00:0D.2, 8086:E433, PCI PMCSR offset 0x75 bit 0)
 * - DSDT.dsl line 8401: \_SB.PC00.XHCI (PCH xHCI 00:14.0, 8086:E47D). We verify PM Cap ID == 0x01
 *   at PCI config offset 0x70 before clearing PME_En at offset 0x75 bit 0.
 *
 * Without clearing PME_En on S5, Intel Panther Lake laptops/handhelds often power straight back on
 * after macOS Shut Down. Runs strictly under _OSI ("Darwin") and only for S5 (Arg0 == 0x05).
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "FIXSHUT", 0x00000000)
{
    External (ZPTS, MethodObj)    // 1 Arguments (renamed firmware _PTS)
    External (_SB_.PC00.XHCI, DeviceObj)
    External (_SB_.PC00.XHCI.DVID, FieldUnitObj)
    External (_SB_.PC00.TXHC, DeviceObj)
    External (_SB_.PC00.TXHC._STA, MethodObj)    // 0 Arguments
    External (_SB_.PC00.TXHC.PMEE, FieldUnitObj)
    External (_SB_.PC00.TDM0, DeviceObj)
    External (_SB_.PC00.TDM0._STA, MethodObj)    // 0 Arguments
    External (_SB_.PC00.TDM0.PMEE, FieldUnitObj)

    Scope (\_SB.PC00.XHCI)
    {
        OperationRegion (XPME, PCI_Config, 0x70, 0x08)
        Field (XPME, ByteAcc, NoLock, Preserve)
        {
            PMCI,   8,
            Offset (0x05),
            XPMN,   1
        }
    }

    Method (_PTS, 1, NotSerialized)
    {
        ZPTS (Arg0)
        If (_OSI ("Darwin"))
        {
            If ((0x05 == Arg0))
            {
                If (CondRefOf (\_SB.PC00.XHCI.DVID))
                {
                    If ((\_SB.PC00.XHCI.DVID != 0xFFFF))
                    {
                        If ((\_SB.PC00.XHCI.PMCI == 0x01))
                        {
                            \_SB.PC00.XHCI.XPMN = Zero
                        }
                    }
                }

                If (CondRefOf (\_SB.PC00.TXHC.PMEE))
                {
                    If ((\_SB.PC00.TXHC._STA () & One))
                    {
                        \_SB.PC00.TXHC.PMEE = Zero
                    }
                }

                If (CondRefOf (\_SB.PC00.TDM0.PMEE))
                {
                    If ((\_SB.PC00.TDM0._STA () & One))
                    {
                        \_SB.PC00.TDM0.PMEE = Zero
                    }
                }
            }
        }
    }
}
