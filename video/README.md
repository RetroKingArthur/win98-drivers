# Video decoder: Broadcom Crystal HD

Hardware video decoding on Windows 98 with the Broadcom BCM70015 "Crystal HD"
chip (PCI 14E4:1615), as fitted to some Samsung N150 netbooks. It decodes H.264 up to 1920x1080, through
a DirectShow filter (tested with an AVI with MP3 sound, playing and jumping) or a small
player for raw `.264` files. Every test picture's luma is identical to FFmpeg's.

- `driver/`: W98CHD.VXD, access to the chip: registers, memory window, one DMA buffer. No interrupt: programs poll.
- `flea/`: chip start-up, memory and firmware code taken from Broadcom's Linux driver (GPL v2).
- `test/`: CHDTEST (start-up, memory, firmware) and CHDDEC (decodes a clip, logs a CRC per picture).
- `player/`: chdvid, the decoder as a module, and CHDPLAY, a small player for `.264` files.
- `filter/`: W98CHD.AX, the DirectShow filter. `regsvr32 W98CHD.AX` installs it, `regsvr32 /u` removes it;
  W98CHD.VXD and BCM70015.FW belong in the same folder.
- `tools/mkpes.py`: turns an H.264 file into the packets the chip takes.

## How it works

    Windows Media Player ──► DirectShow ──► W98CHD.AX ──► W98CHD.VXD ──► the chip

Windows has a standard way for programs to use a decoder, DirectShow, so a player
needs to know nothing about this one: it asks for H.264, and the filter offers
it. The filter opens the VxD, which only gives access to the chip. CHDPLAY and the
test programs open the VxD themselves; they are for trying the chip, which is why
they are here and not in win98-apps.

It has nothing to do with the display driver: the chip only decodes, and hands the
pictures back to the program.

## Licence and firmware

**This folder is GPL v2** (`LICENSE` here), because of the Linux code; the rest of the
repository is MIT. The firmware is the
program that runs inside the chip; the chip forgets it without power, and takes only
one with Broadcom's signature. It (`bcm70015fw.bin`) is Broadcom's and is not in this
repository; the test programs read it from `C:\CHD\BCM70015.FW`. Broadcom's licence allows
passing it on unchanged, with their copyright and licence text (Debian did, in
[firmware-crystalhd](https://sources.debian.org/src/firmware-crystalhd/)).

## Measured

Samsung N150 (Atom N450, 1 core), Windows 98 SE, clips from Big Buck Bunny (H.264 Main,
720p 5 Mbit/s, 1080p 9 Mbit/s, 24 pictures a second). Software is FFmpeg 4.4.5's decoder with
its SSSE3 code, one thread, decoding only. "Playing" is CHDPLAY at normal speed, drawing at 712x400.

| Clip, processor speed | Software, pictures/s | Chip, pictures/s | Processor load playing with the chip |
|---|---|---|---|
| 720p, 1.00 GHz | 41.8 | 51.0 | 31 % |
| 1080p, 1.00 GHz | 19.1 (too slow for 24) | 28.2 | 46 % |
| 720p, 1.66 GHz | 68.0 | 50.7 | 24 % |
| 1080p, 1.66 GHz | 31.1 | 28.0 | 33 % |

At full speed the chip is no faster than the processor; it takes the work off it.

## Known problems

In one Windows session the chip refused its firmware ("signature failure", c00018h) until a
restart. Linux users have reported the same. Cause unknown.

Not tested: MP4 and MKV files (they need a splitter filter Windows 98 does not have),
interlaced video, 16-bit colour, standby.

## Limitations

- H.264 only, and only the BCM70015.
- No installer: Setup does not know this driver yet.
- No host tests: only a computer with the chip runs it.
- The firmware has to be found separately for now. It may be passed on with
  Broadcom's licence text, so Setup could bring it.

## Ideas, not done yet

- A splitter for MP4, MOV and MKV files (`W98FILE.AX`) is written but has not run on
  Windows 98; it is on its own branch.
