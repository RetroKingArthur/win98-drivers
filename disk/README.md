# Hard disk or SATA SSD

There is no driver of ours here: Windows 98 can run a SATA disk with its own
driver, `ESDI_506.PDR`, if two things are right. This page says which, and why.

## What to do

1. **BIOS:** set the SATA controller to *Compatibility* or *IDE*, with AHCI off.
   On the Samsung N150: *SATA Controller Mode: Compatibility*, *SATA AHCI: Disabled*.
2. Start Windows, let it find the new hardware, and restart.
3. Run [Setup](https://github.com/RetroKingArthur/win98-setup). If Windows still
   uses the disk through DOS, it offers "Faster hard disk (Windows' own driver)".
   Restart.

The file `C:\WINDOWS\IOS.LOG` tells whether Windows uses the disk through DOS:
"Unit number 02 going through real mode drivers" (02 is C:). Once Windows' own
driver has every drive, the file is gone.

## Why the setting is needed

`ESDI_506.PDR` first looks the disk up in the BIOS's old table in CMOS memory
(the drive type, byte 12h). Newer BIOSes leave it empty, so the driver takes it
that there is no disk, and Windows goes on using C: through DOS. The value

    NoCMOSorFDPT = 01 (binary)

in the key of the first IDE channel (`HKLM\Enum\MF\CHILD0000\PCI&VEN_...`) makes
the driver ask the disk itself. It is an addition of the modified `ESDI_506.PDR`
that Windows 9x QuickInstall installs; it was not tried with Microsoft's original.

It is a setting and not an INF here, because an INF would apply it to every
computer with such a controller. Setup sets it only where Windows really uses DOS,
and takes it out again at a full uninstall.

## Results on the Samsung N150 (its own 160 GB hard disk)

| | AHCI mode, with R. Loew's `AHCI.PDR` | Compatibility mode, with the setting |
|---|---|---|
| Who reads the disk | DOS and the BIOS: the AHCI driver loads but never takes the disk | Windows' own driver, with DMA |
| Wrong 1 KB blocks in 130 MB read | 2 to 24 | 0, in 15 passes |
| Reading 130 MB | 11 seconds | 3 seconds |

Compatibility mode without the setting also gave no wrong blocks (6 passes), at
the slow speed. So the wrong data came from AHCI mode or from the AHCI driver;
which of the two is not known.

## Limits

- **137 GB:** keep every partition below it. A partition past it can lose data.
- Only a disk on the controller's first channel gets the setting.
- No SSD was tried. Setup looks at the controller, not the disk, so a SATA SSD
  should be treated the same. Windows 98 has no TRIM: an SSD may get slower at
  writing over time.
- Sleep and wake were not tried with the disk on this driver.
- Files copied to C: while the disk gave wrong data can be damaged for good.

## Idea, not done yet

- **Our own AHCI driver**, for laptops whose BIOS has no Compatibility mode. It is
  a big job, and a mistake in it can destroy files.
