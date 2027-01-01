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

## How it works

    FnKeys ─────────┬──► W98KEYS.VXD ──► embedded controller (Fn keys, battery)
                    │                    and backlight
    Laptop Manager ─┤
                    └──► W98CPU.VXD ───► processor (speed, temperature, idle)

The program opens the `.VXD`, which makes Windows load it, and sends it
requests (`DeviceIoControl`). For example, Fn+F6 on the VAIO:

1. the embedded controller notes the key;
2. FnKeys keeps asking `W98KEYS.VXD` whether there is an event;
3. the driver gives it the key's code;
4. FnKeys knows from `machine/` that this code means "brighter", and asks the
   driver to set the next brightness level.

## Why drivers, and why VxDs

What Windows 98 can do by itself on these laptops, which run without ACPI:

| Feature | Without a driver of ours |
|---|---|
| Volume, mute | yes; FnKeys uses Windows for them |
| Hiding empty card drives | yes; Laptop Manager uses Windows for it |
| Battery | there is a standard way to ask, but Windows does not know the answer here |
| Brightness, and its Fn keys | no |
| Processor speed and temperature | no |

A `.SYS` could do the same work:

| | `.VXD` (used) | `.SYS` |
|---|---|---|
| Works on | Windows 95, 98, ME | Windows 98, ME |
| Installing | copy one file; the program loads it | an INF and an entry in Device Manager |
| Halting the idle processor | uses a service Windows has for VxDs | would need reworking |
| State | tried on the laptops | would have to be written and tried again |

It would add work and no feature, so these stay VxDs.

## Limitations

- **`W98KEYS.VXD` passes raw bytes on.** The program has to know what they mean
  on each laptop, so the VAIO and the N150 have separate builds of Laptop
  Manager and of `W98KEYS.VXD`.
- **`machine/` and the two `_api.h` files are in two repositories**, and nothing
  checks that the copies are the same.
- **Samsung N150:** no Fn keys or brightness.
- **VAIO:** the battery has only been seen as "no battery".
- **`W98CPU.VXD` stays loaded until Windows restarts**, because its idle hook
  cannot be taken out. A new version takes effect after a restart.
- **Processor speed and temperature** only on Intel Atoms of the N2xx's model
  (6, 1Ch); on any other processor the driver only halts it when idle.
- **No host tests** for the drivers.

`W98CPU.VXD` is further along: it reports its version and what the processor
can do, and Laptop Manager goes by that.

## Ideas, not done yet

- **`W98KEYS.VXD` version 2 answers questions**: what it supports, "battery is
  at 80 %", "brightness up was pressed", "set brightness to level 5". The
  laptop's numbers would then be in the driver only, with one Laptop Manager
  for every laptop, showing what the driver says it supports.
- **Another laptop** would then mostly be a change to the driver.
- Both need trying on the VAIO and the N150.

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
