# Laptop drivers

Windows 98 runs the Sony VAIO VPCW11S1E without ACPI, so nothing in Windows
knows its Fn keys, its backlight, its battery or how to slow its processor
down. These drivers let a program get at them. Unofficial: not made or
supported by Sony, Samsung, Intel or Microsoft.

| Folder | What | State |
|---|---|---|
| `w98keys/` | `W98KEYS.VXD`: the embedded controller (read; the hotkey bytes and nothing else written; events) and the backlight register | works on the VAIO; on the Samsung N150 it reads the battery |
| `w98cpu/` | `W98CPU.VXD`: halts the processor when Windows is idle (HLT or MWAIT C2), switches the processor's own speeds (SpeedStep), reads the thermal sensor. Only on the Intel Atom N2xx; elsewhere it only halts | works on the VAIO |
| `machine/` | `machine.h`, and one file for each laptop with every number that belongs to it: `vaio_vpcw11.h`, `samsung_n150.h` (battery and processor speeds) | |
| `probe/` | `LAPPROBE.EXE` + `W98PROBE.VXD`: reads what a machine file for a new laptop is worked out from, and writes it next to itself. Read only; Setup does not install it. `probe/dos/` is `LAPDOS.COM`, the same from plain DOS | `LAPPROBE` ran on a Samsung netbook, which then froze when Fn keys were pressed; `LAPDOS.COM` has run only in QEMU under FreeDOS |
| `tools/` | `check_layers.sh` | |

The programs that use them, FnKeys and Laptop Manager, are in win98-apps.
They have their own copies of `w98keys_api.h`, `w98cpu_api.h` and `machine/`:
a change to one of these has to be made in both repositories.

## Another laptop

The embedded controller's addresses, the hotkey event and its codes, the Fn
keys' scan codes and which F key carries which action, the backlight register
and its levels, and the battery's bytes are all in the machine file. Another
laptop is another machine file, built with `-DMACHINE_FILE='"other.h"'`;
`machine.h` lists what one must define. `tools/check_layers.sh` fails the
build if a machine number appears anywhere else.

The processor driver is about the processor, not the laptop: it checks for the
processor itself.

## Build

    ./build.sh [outdir]

builds the drivers and the probe (default: `build/`), and the Samsung N150's
`W98KEYS.VXD` in `samsung-n150/` below it. There are no host tests: the
drivers only run on a laptop. Needs `clang`, `python3` and `mingw-w64`.
