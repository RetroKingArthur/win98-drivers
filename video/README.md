# Video decoder: Broadcom Crystal HD

Hardware video decoding on Windows 98 with the Broadcom BCM70015 "Crystal HD"
chip (PCI 14E4:1615), as fitted to some Samsung N150 netbooks. It decodes H.264 up to 1920x1080, through
a DirectShow filter or a small player for raw `.264` files. A second filter opens MP4,
MOV and MKV files, which Windows 98 cannot. Every test picture's luma is identical to FFmpeg's.

- `driver/`: W98CHD.VXD, access to the chip: registers, memory window, one DMA buffer. No interrupt: programs poll.
- `flea/`: chip start-up, memory and firmware code taken from Broadcom's Linux driver (GPL v2).
- `test/`: CHDTEST (start-up, memory, firmware) and CHDDEC (decodes a clip, logs a CRC per picture).
- `player/`: chdvid, the decoder as a module, and CHDPLAY, a small player for `.264` files.
- `filter/`: W98CHD.AX, the DirectShow filter. `regsvr32 W98CHD.AX` installs it, `regsvr32 /u` removes it;
  W98CHD.VXD and BCM70015.FW belong in the same folder.
- `splitter/`: W98FILE.AX, the DirectShow filter for MP4, MOV and MKV files: see below.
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

## MP4, MOV and MKV files

    film.mkv ──► W98FILE.AX ──┬─ H.264 ──► W98CHD.AX ──► the picture
                              └─ sound, decoded ──► DirectSound

A splitter is the part that takes a film file apart into picture and sound. Windows 98
has one for AVI only. `regsvr32 W98FILE.AX` names this one for `.mp4`, `.m4v`, `.mov` and
`.mkv`, unless another filter is named there already; `regsvr32 /u` removes it.

- Picture: H.264 goes to the decoder as it is in the file. Any other kind (MPEG-4 ASP,
  H.265) is left out, and only the sound plays.
- Sound: AAC, AC-3, E-AC-3, MP3, Vorbis, FLAC and 16-bit PCM, decoded by the processor;
  more than two channels are mixed down to stereo. The first track it can decode plays.
- No subtitles and no choice of sound track.
- Files of 2 GB and more should work, up to FAT32's limit of 4 GB; not tried.
- `W98FILE.TXT` beside the filter says what was in the last file.

Reading the files and decoding the sound is **FFmpeg 4.4.9**, the last series whose code
still builds for Windows 98 with few additions (`win98.c`). `ffmpeg/` holds the 400 files
of it that are used, **unchanged**; `ffmpeg.txt` lists the ones to compile; `config/` is
what FFmpeg's `configure` made, for Windows 98 and for the tests. Our own code: `media.c`
(FFmpeg's side), `w98file.cpp` (DirectShow's side).

The build runs `tests/run.py` on this computer: six small files with each kind of sound,
then hundreds of damaged copies with the address checker on, because a film file can come
from anywhere. It needs a processor with SSE2.

## Licence and firmware

**This folder is GPL v2** (`LICENSE` here), because of the Linux code; the rest of the
repository is MIT. `splitter/ffmpeg/` is FFmpeg's, LGPL 2.1 or later
(`splitter/ffmpeg/COPYING.LGPLv2.1`). The firmware is the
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

Not tested: interlaced video, 16-bit colour, standby.

## Limitations

- H.264 only, and only the BCM70015.
- No host tests of the decoder: only a computer with the chip runs it.
- The firmware is not in this repository. [win98-setup](https://github.com/RetroKingArthur/win98-setup)
  includes it with Broadcom's licence text and installs it with the driver.
