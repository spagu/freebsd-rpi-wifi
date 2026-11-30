# Raspberry Pi 5 UEFI firmware: no OS-visible control of the Wi-Fi chip's WL_ON line

Facts about a gap seen from an operating system driver. Board: Raspberry Pi 5 Model B (8 GB). Firmware: UEFI v0.3, ACPI boot (no device tree). OS used for the readings: FreeBSD 15.0-RELEASE arm64.

## What is observed

The firmware raises the Wi-Fi chip's power line, `WL_ON` (GIO pin 28), once during boot and never lowers it. The ACPI tables give the OS no way to change that line: the Wi-Fi slot (`SDC1`, child device `WLAN`) has no power method, power resource, `_RST` or GPIO region. The SD card slot (`SDC0`) does have a GPIO region, over a different GPIO block.

## Why an OS driver needs it

A Wi-Fi chip on an SDIO slot that has been reset over the bus, or whose firmware is stuck, cannot be brought back by the host over SDIO alone: the reset puts the core the host talks through into a state that only a chip reset from outside clears. The recovery is a power cycle of the chip, that is, `WL_ON` low and high again. Under Linux this is what the MMC core does, because `WL_ON` is the slot's supply regulator. With this firmware, the only way to get the chip back is to restart the board.

## Evidence

Each item is marked **read on the board** or **read in source**.

- **Read on the board** (`acpidump -dt`, DSDT only; the XSDT lists 7 tables, none an SSDT): the whole disassembly (1185 lines) was searched for `OperationRegion`, `_PS0`, `_PS3`, `_PR0`, `_RST`, `PowerResource`, `GpioIo`, `GpioInt` and `_DEP`. The only hits are four `OperationRegion`s: three PCIe config words and the `SDC0` GPIO region at `0x107D517C00` (GIO_AON). No region covers GIO at `0x107D508500`, where `WL_ON` is pin 28.
- **Read on the board**: `SDC1` has `_HID`, `_CID`, `_UID`, `_CCA`, `_CRS`, a `_DSM` that only reports UHS modes, and a `_DSD` with `sdhci-caps-mask`. Its child `WLAN` has only `_ADR` (1) and `_RMV` (0).
- **Read on the board**: the OS (FreeBSD) has no GPIO device on this board (no `dev.gpio`, no `/dev/gpioc*`).
- **Read in source**, `bcm2712-rpi-5-b.dts` (Raspberry Pi Linux, `rpi-6.12.y`), lines 68-80, 424-430 and 585: `WL_ON` is pin 28 of the GIO block at `0x107d508500` (data register at +4, direction at +8, bit 28). Linux models it as the fixed regulator `wl_on_reg` (startup delay 150 ms), used as the slot's `vmmc-supply`.
- **Read in source**, `worproject/edk2-platforms` at the v0.3 pointer `8e1779b5`, `Platform/RaspberryPi/RPi5/Drivers/RpiPlatformDxe/Peripherals.c` lines 36-42 and 67-94, with `Bcm2712.h` line 21 and `Bcm2712GpioLib.c` lines 15-22: the firmware does `GpioWrite (BCM2712_GIO, 28, TRUE)` and then sets the pin to output, once. It routes the slot's pins to SD2 and registers only the SD card's controller (SDIO1) as an SD host.
- **Read on the board**: after the driver reset the chip over SDIO (SDIO core reset; and, in a separate boot state, a chip common watchdog write), every later load in the same boot got no answer to CMD5 (three loads after the core reset, two after the watchdog write). A restart of the board restored the chip. For the core reset this follows from the code (the reset bit can be cleared only through the core that is in reset); for the watchdog write it is the likely reading and was not proven.

## ACPI excerpts

`SDC0` has a GPIO region over GIO_AON, with a `DATA` field at offset 4, which `_INI` uses to clear bit 3 (the card slot's 1.8 V switch, per the table's own use):

```
Device (SDC0)
{
    OperationRegion (GPIO, SystemMemory, 0x000000107D517C00, 0x40)
    Field (GPIO, DWordAcc, NoLock, Preserve)
    {
        Offset (0x04),
        DATA,   32
    }

    Method (_INI, 0, Serialized)  // _INI: Initialize
    {
        DATA &= 0xFFFFFFFFFFFFFFF7
    }
```

`SDC1` and its `WLAN` child, which has only `_ADR` and `_RMV`:

```
Device (SDC1)
{
    Name (_HID, "BRCM5D12")  // _HID: Hardware ID
    ...
    Method (_DSD, 0, Serialized)  // _DSD: Device-Specific Data
    {
        ... "sdhci-caps-mask", 0x0000C00300000000 ...
    }

    Device (WLAN)
    {
        Name (_ADR, One)  // _ADR: Address
        Method (_RMV, 0, NotSerialized)  // _RMV: Removal Status
        {
            Return (Zero)
        }
    }
}
```

## Not known

- Whether lowering `WL_ON` also resets the chip's Bluetooth side.
- Whether the chip comes out of a watchdog reset with its SDIO side asleep, held by the PMU, or waiting for CMD0.
- Whether the OS could use a GIO region for pin 28 safely alongside the firmware's own use of the block; the firmware sources read do not say.

## Possible shape

A power resource or `_RST` on the `WLAN` device, backed by an `OperationRegion` over the GIO block at `0x107D508500` in the way `SDC0`'s region is described, would give the OS a path to power-cycle the chip.
