/*
 * SSDT-GPI0.dsl — Tailored for ONEXPLAYER X2 (Intel Panther Lake-P, ACPI\INTC10BC)
 *
 * Verified directly from dumped ONEXPLAYER X2 DSDT.aml and SSDP.aml (I2C_DEVT):
 *   1. Panther Lake-P exposes FIVE separate GPIO ACPI devices under \_SB:
 *        - \_SB.GPI0 (_UID 0, SBREG +0x590000, GPP_V[24] + GPP_C[24] = 48 pads)
 *        - \_SB.GPI1 (_UID 1, SBREG +0x5A0000, GPP_F[26] + GPP_E[25] = 51 pads)
 *        - \_SB.GPI3 (_UID 3, SBREG +0x5B0000, CPUJTAG[15] + GPP_H[28] + GPPASPI0[28] + vGPIO_3[14] = 85 pads)
 *        - \_SB.GPI4 (_UID 4, SBREG +0x5C0000, GPP_S[8] = 8 pads)
 *        - \_SB.GPI5 (_UID 5, SBREG +0x5D0000, GPP_B[27] + GPP_D[27] + vGPIO[18] = 72 pads)
 *      All five evaluate GHID() -> "INTC10BC" (when GPHD == 0), _CID = "INTC105F",
 *      and GSTA() -> 0x0F (when GPHD == 0).
 *   2. ONEXPLAYER X2's Novatek I2C-HID touchscreen (\_SB.PC00.I2C0.TPL1, _HID="NVTK0603",
 *      _CID="PNP0C50", 7-bit I2C addr 0x01 @ 400 kHz, HID desc reg 0x0000) routes its
 *      GpioInt to:
 *        - ResourceSource: \_SB.GPI3 (_UID = 3)
 *        - Firmware pad handle: GPLI = 0x001A088F (Community index 2 = GPI3, Group 1 = GPP_H, Pad 15 = GPP_H15)
 *        - GNUM(0x001A088F) = 0x1E (30)
 *        - Trigger: Level, ActiveHigh, Exclusive (SBFG byte[7] = 0x00)
 *   3. DO NOT inject a generic Skylake/Comet Lake fake GPI0 stub on Panther Lake:
 *      the real \_SB.GPI0..GPI5 devices already exist in DSDT with exact QWordMemory
 *      BARs and _DSD layouts.
 *
 * What this SSDT does under _OSI ("Darwin"):
 *   - Guarantees \GPHD = Zero so GHID() returns "INTC10BC" (never "PNP0C02") and
 *     GSTA() returns 0x0F (enabled/visible) for all five GPIO community nodes.
 *   - NOTE on VoodooI2C multi-community selection:
 *       * WITH voodooi2c-pantherlake-pci.patch (recommended): VoodooI2CDeviceNub matches
 *         the exact VoodooGPIO instance under \_SB.GPI3 automatically — no GPIO node
 *         needs to be disabled.
 *       * WITHOUT VoodooI2C C++ patch (using VoodooGPIOPantherLake with stock VoodooI2C):
 *         pass boot-arg `ptl-gpio-uid=3` so only \_SB.GPI3 registers as VoodooGPIO,
 *         preventing stock VoodooI2CDeviceNub from binding to \_SB.GPI0 by mistake.
 */
DefinitionBlock ("", "SSDT", 2, "OXPX2", "GPI0", 0x00001000)
{
    External (\GPHD, FieldUnitObj)
    External (_SB_.GPI0, DeviceObj)
    External (_SB_.GPI1, DeviceObj)
    External (_SB_.GPI3, DeviceObj)
    External (_SB_.GPI4, DeviceObj)
    External (_SB_.GPI5, DeviceObj)

    Scope (\_SB)
    {
        Device (GPFX)
        {
            Name (_HID, "OXP00001")

            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }

            Method (_INI, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    If (CondRefOf (\GPHD))
                    {
                        \GPHD = Zero
                    }
                }
            }
        }
    }
}
