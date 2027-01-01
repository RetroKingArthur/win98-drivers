/* SPDX-License-Identifier: GPL-2.0-only
 * chdvid - an H.264 decoder on the BCM70015: feed it Annex B data, take YUY2
 * pictures. Polled: call vid_poll() often. One user at a time. */
#ifndef CHDVID_H
#define CHDVID_H
#include <windows.h>

typedef struct { DWORD width, height, number, flags; } VID_PIC;

#define VID_CHUNK 60000                         /* most bytes per vid_send() */

int  vid_open(const char *folder, const char *log); /* folder of W98CHD.VXD and BCM70015.FW, 8.3 names */
int  vid_busy(void);                            /* vid_open failed because another program has the chip */
void vid_close(void);
int  vid_poll(void);                            /* 0 = the chip failed */
int  vid_can_send(DWORD bytes);
int  vid_send(const BYTE *p, DWORD n);          /* only after vid_can_send() */
int  vid_send_end(void);                        /* after the last data: lets the last pictures out */
int  vid_picture(BYTE *buf, DWORD max, VID_PIC *pic);  /* 1 = copied one */
int  vid_restart(void);                         /* forget everything sent so far: a jump, or after the end */
int  vid_ended(void);                           /* the chip passed the end marker and all pictures are taken */
#endif
