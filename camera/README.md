# Camera driver

A driver that makes a USB camera a Windows 98 SE video capture device.
Written for the Sony VAIO VPCW11S1E's built-in camera (Chicony, USB
04F2:B172). Unofficial: not made or supported by Chicony, Sony or Microsoft.

| Folder | What | State |
|---|---|---|
| `windows/` | the Windows side of `W98CAM.SYS`: a Stream Class (STREAM.SYS) minidriver with one capture pin, and Windows 98's USB (`usb98.c`) | works on the VAIO and a Samsung N150 |
| `uvc/` | USB Video Class cameras: descriptors, probe / commit, payloads into frames (`uvc.c`), and the camera type (`uvc_cam.c`) | host-tested against a simulated camera |
| `cam/` | `cam.h`, the line between the Windows side and a camera type; `yuy2.c`, the pictures programs get (RGB24, I420) | |
| `docs/KS-NOTES.md` | the sources for every choice in the driver | |
| `kit/README.TXT` | the text that goes next to the driver | |
| `tools/` | `check_imports.py`, `check_layers.sh` | |

Video for Windows programs (NetMeeting, CAMERA.EXE) use the camera through
Windows' "Microsoft WDM Image Capture"; DirectShow programs see it
directly. Uncompressed (YUY2) cameras only: one that sends nothing but MJPEG
gives no picture.

## Layers

    windows/stream.c   Windows 98's video capture (STREAM.SYS): picture
                       formats, the waiting reads, picture controls as KS
                       properties, the values DevScan reads from the registry
    ------------------------------------------------------- cam/cam.h
    uvc/uvc_cam.c      a USB Video Class camera: its sizes and controls,
                       probe / commit, the bandwidth it needs, frames
    uvc/uvc.c          descriptors, the probe block, payload headers
    -------------------------------------------------- windows/usb98.h
    windows/usb98.c    Windows 98's USB: descriptors, class requests,
                       alternate settings, isochronous transfers

- **Another UVC camera** needs nothing new; the driver already accepts any,
  as "USB Video Camera". The Samsung N150's (USB 0AC8:C33F) works that way.
- **A camera that is not UVC** (the older vendor-specific webcams) is a new
  camera type: a folder like `uvc/` implementing `cam.h` on top of
  `usb98.h`. The Windows side stays as it is.
- **MJPEG cameras** would need a JPEG decoder in the camera type, turning
  frames into YUY2 before `cam_frame`.

`tools/check_layers.sh` fails the build if `windows/` or `cam/yuy2.*` name a
camera type, or if `uvc/` calls Windows itself.

## Build

    ./build.sh [outdir]

runs the host tests, then builds `W98CAM.SYS` and `W98CAM.INF`
(default: `build/`). Needs `clang`, `python3`, `perl` and
`mingw-w64` (`i686-w64-mingw32-gcc` with its DDK headers).

The tests:
- `uvc/tests/test_uvc.c`: descriptors, controls, probe / commit, frame assembly;
- `uvc/tests/test_cam.c`: the camera type against a simulated camera behind a
  stand-in for `usb98.h` (sizes and controls, the setting it picks, frames
  from packets, lost packets, starting and stopping, failures);
- `cam/tests/test_yuy2.c`: RGB24, I420 and BMP from YUY2.

The Windows side (`windows/`) is not host-tested: only a laptop runs it. The
build checks that the driver imports only what Windows 98 SE exports
(`tools/check_imports.py`).
