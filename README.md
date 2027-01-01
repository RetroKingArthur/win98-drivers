# win98-drivers: drivers for Windows 98 SE

Drivers for hardware that has none on Windows 98 SE. Unofficial: not made or
supported by Microsoft or the hardware's makers.

| Folder | Hardware | Drivers |
|---|---|---|
| [`cards/`](cards/README.md) | Ricoh SD card (R5C822) and Memory Stick (R5C592) readers | `RICOHSD.MPD`, `RICOHMS.MPD` |
| [`camera/`](camera/README.md) | USB Video Class cameras; tried with the VAIO VPCW11S1E's and the Samsung N150's | `W98CAM.SYS` |
| [`laptop/`](laptop/README.md) | Fn keys, backlight, battery and processor speed of the Sony VAIO VPCW11S1E; battery of the Samsung N150 | `W98KEYS.VXD`, `W98CPU.VXD` |

Each folder's README says what works and on which computer it was tried.
`tools/` has the build tools the folders share.

## Build

    ./build.sh

builds every driver and runs the tests that need no Windows; the results are
in `build/<folder>/`. `./build.sh cards` builds one folder. Needs `clang`,
`python3`, `perl` and `mingw-w64` (macOS with Homebrew, or Ubuntu as in
`.github/workflows/build.yml`).

## Licence

MIT: see `LICENSE`.
