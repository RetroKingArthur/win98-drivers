/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef YUV_H
#define YUV_H
#ifdef __cplusplus
extern "C"
#endif
/* one line of YUY2 to 32-bit colour, w a multiple of 4; hd: BT.709, else BT.601 */
void yuy2_rgb32(unsigned long *d, const unsigned char *s, int w, int hd);
#ifdef __cplusplus
extern "C"
#endif
void yuv_done(void);                            /* after the last line: gives the FPU back */
#endif
