# win98-drivers: drivers for Windows 98 SE <a href="https://buymeacoffee.com/retrokingarthur"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="32"></a>

Drivers for hardware that has none on Windows 98 SE. Unofficial: not made or
supported by Microsoft or the hardware's makers.

| Folder | Hardware | Drivers |
|---|---|---|
| [`cards/`](cards/README.md) | Ricoh SD card (R5C822) and Memory Stick (R5C592) readers | `RICOHSD.MPD`, `RICOHMS.MPD` |
| [`camera/`](camera/README.md) | USB Video Class cameras; tried with the VAIO VPCW11S1E's and the Samsung N150's | `W98CAM.SYS` |
| [`laptop/`](laptop/README.md) | Fn keys, backlight, battery and processor speed of the Sony VAIO VPCW11S1E; battery of the Samsung N150 | `W98KEYS.VXD`, `W98CPU.VXD` |
| [`network/`](network/README.md) | Wi-Fi: Atheros AR9285; Ethernet: Atheros AR8132 | `W98ATH.SYS`, `W98ALC.SYS`, `W98NET.VXD` |
| [`bluetooth/`](bluetooth/README.md) | USB Bluetooth radios; tried with the VAIO's Broadcom BCM2046 | `W98BT.SYS` |
| [`video/`](video/README.md) | Broadcom Crystal HD video decoder (BCM70015), in some Samsung N150s: H.264 up to 1080p | `W98CHD.VXD`, `W98CHD.AX`, `W98FILE.AX` |
| [`disk/`](disk/README.md) | SATA hard disks and SSDs | none: how to get Windows' own driver to take the disk |

Each folder's README says what works and on which computer it was tried.
`tools/` has the build tools the folders share.

## How programs reach the drivers

A program never needs a driver's source. It looks for what is installed, asks
it, and shows what it can do. How it asks depends on what Windows 98 offers:

| Driver | How a program reaches it | Why |
|---|---|---|
| Camera, `W98CAM.SYS` | Windows' own video capture | Windows has a standard way to use a camera, so any camera program works |
| Video decoder, `W98CHD.AX` | DirectShow | Windows has a standard way to use a decoder, so any DirectShow player works |
| Card readers, `.MPD` | as normal drive letters | Windows has a standard way to use a disk |
| Laptop controls, `W98KEYS.VXD`, `W98CPU.VXD` | the program opens the driver and asks it | Windows 98 has no standard way; see [`laptop/`](laptop/README.md) |
| Bluetooth, `W98BT.SYS` | the program opens `\\.\W98BT` and asks it | the same |
| Wi-Fi and Ethernet, `W98ATH.SYS`, `W98ALC.SYS` | internet traffic: Windows networking. Control (scan, join, is the cable in): through `W98NET.VXD`, which asks NDIS; see [`network/`](network/README.md) | NDIS owns network drivers and gives programs nothing to open |

### `.SYS` or `.VXD`

- `.SYS` (WDM) works on Windows 98 and ME, and is installed with an INF for a
  device. Cameras and network cards need it here.
- `.VXD` works on Windows 95, 98 and ME. A program can load one just by opening
  the file, with no INF and no entry in Device Manager.
- To a program that opens a driver and asks it questions, the two look nearly
  the same. What matters more is which questions the driver answers.

### Ideas, not done yet

- **`W98NET.DLL`**, simple network calls (scan, connect) on top of `W98NET.VXD`, if
  more programs need them.
- **Could a network `.SYS` create its own entry, as Bluetooth does?** Perhaps;
  it has not been tried on Windows 98, and every network driver would need the
  same extra code.
- **Driver names stay specific to the chip** (`W98ATH`, `W98ALC`), not
  `W98WIFI.SYS` or `W98ETH.SYS`: two drivers cannot share a file name in
  Windows' driver folder. Folders, Setup and programs show the clear names.

## Build

    ./build.sh

builds every driver and runs the tests that need no Windows; the results are
in `build/<folder>/`. `./build.sh cards` builds one folder.

Releases and GitHub's builds use

    ./docker-build.sh

which does the same in a container with exact compiler versions (GCC 16.2, clang 21)
and needs only Docker. It gives the same files on a Mac, on Linux and on GitHub.
`./build.sh` alone uses the compilers installed here: `clang`, `python3`, `perl`,
`openssl`, `zip` and `mingw-w64`; another compiler version gives other files.

## Licence

MIT: see `LICENSE`. Three parts carry their own: `video/` is GPL v2
(`video/LICENSE`), FFmpeg's files in it are LGPL 2.1 or later, and the files from FreeBSD in `network/` have their licence at
the top of each.
