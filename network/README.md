# Network drivers

Wi-Fi and Ethernet drivers for Windows 98 SE, made from FreeBSD's drivers, and
the VxD through which a program reaches them. Unofficial: not made or supported
by Atheros, Microsoft or the FreeBSD project.

| Folder | What | State |
|---|---|---|
| [`wifi/atheros/`](wifi/atheros/README.md) | `W98ATH.SYS`: Atheros AR9285 (PCI 168C:002B), 802.11n, WPA and WPA2 | passes its tests on a simulated card; runs on the Sony VAIO VPCW11S1E |
| [`ethernet/atheros/`](ethernet/atheros/README.md) | `W98ALC.SYS`: Atheros AR8132 (PCI 1969:1062) | passes its tests on a simulated card; has run on the VAIO (the port worked; nothing measured yet) |
| [`vxd/`](vxd/README.md) | `W98NET.VXD`: carries a program's requests to any network driver | passes its tests; not yet run on a laptop |
| `bsd/` | the stand-in for FreeBSD's kernel that both drivers are built on | |
| `windows/` | `ndis98.h`: NDIS 5.0 as Windows 98 SE has it, for both drivers | |
| `tools/` | `check_imports.py`: the build fails if a driver needs something Windows 98 SE lacks | |

## How it works

    Browser, mail ... ──► Windows networking ──► NDIS ──► W98ATH.SYS / W98ALC.SYS
    Network Tray ───────► W98NET.VXD ──────────► NDIS ──► W98ATH.SYS / W98ALC.SYS

NDIS, the part of Windows that runs network cards, owns these drivers. Internet
traffic reaches them through it, and no program needs to know about them.
Network Tray (in win98-apps) also wants to scan for networks, join one, or ask
whether the cable is in. NDIS gives a program nothing to open for that, so
`W98NET.VXD` asks on its behalf. It knows no chip, so a new driver needs no change
in it or in Network Tray.

## Another card

Each chip's driver is a file of its own (`W98ATH`, `W98ALC`), because two drivers
cannot share a file name on Windows. A new one is a new folder beside
`wifi/atheros/` or `ethernet/atheros/`, on the same `bsd/` and `windows/`, and
changes nothing in the others. The driver in the middle of each has a header for
this: `wifi/atheros/full/chip.h` and `ethernet/atheros/drv/nic.h`. The code above
`chip.h` is still in the Atheros folder; it moves out when a second Wi-Fi chip
needs it.

## Limitations

- One Wi-Fi chip and one Ethernet chip. The Samsung N150's Ethernet (Marvell
  88E8040) has no driver here.
- Tried on one computer, under Windows 98 SE. Windows ME has not been tried.
- No Wi-Fi driver here can load a firmware file, which most other makers' cards
  need.

## Ideas, not done yet

- Marvell 88E8040 Ethernet, from FreeBSD's `msk`.
- Intel 4965 and 5xxx Wi-Fi, from FreeBSD's `iwn`. It needs Intel's firmware
  file, and somebody with a card to try it.

## Build

    ./build.sh [outdir]

runs the host tests and writes the drivers to `wifi/` and `ethernet/`, and the
VxD beside them (default: `build/`).
