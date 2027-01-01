/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CHDIO_H
#define CHDIO_H
#include "crystalhd_hw.h"
#include "w98chd_api.h"
extern struct crystalhd_hw g_hw;
extern int g_io_errors, g_trace;
int chd_open(const char *vxd, const char *log);
void chd_close(void);
unsigned long reg(unsigned long r);
void setreg(unsigned long r, unsigned long v);
int mem_rd(unsigned long a, void *buf, unsigned long n);
int mem_wr(unsigned long a, const void *buf, unsigned long n);
int dma_alloc(unsigned long n, unsigned long *phys);
int dma_rd(unsigned long off, void *buf, unsigned long n);
int dma_wr(unsigned long off, const void *buf, unsigned long n);
extern void (*g_fw_wait)(void);
int fw_cmd(const char *name, unsigned long *cmd, unsigned long *rsp);
#endif
