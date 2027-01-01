/* SPDX-License-Identifier: GPL-2.0-only
 * w98chd_api.h - interface between W98CHD.VXD and programs (DeviceIoControl).
 * The VxD finds the Broadcom BCM70015 (PCI 14E4:1615) and gives access to that
 * chip's registers, its video memory window and one DMA buffer, nothing else. */
#ifndef W98CHD_API_H
#define W98CHD_API_H

#define W98CHD_VERSION   1
#define W98CHD_IOCTL     1

#define CHD_OP_FIND      0   /* -> addr = PCI address, value = version, data[] = config space (256 bytes) */
#define CHD_OP_REG_RD    1   /* addr = chip register -> value */
#define CHD_OP_REG_WR    2   /* addr, value */
#define CHD_OP_MEM_RD    3   /* addr = chip memory, value = bytes -> data */
#define CHD_OP_MEM_WR    4   /* addr, value = bytes, data */
#define CHD_OP_DMA_ALLOC 5   /* value = bytes (once) -> addr = physical, value = bytes */
#define CHD_OP_DMA_RD    6   /* addr = offset, value = bytes -> data */
#define CHD_OP_DMA_WR    7   /* addr = offset, value = bytes, data */

#define CHD_OK           0
#define CHD_REFUSED      1
#define CHD_NO_CHIP      2
#define CHD_NO_MAP       3
#define CHD_NO_MEMORY    4

#define CHD_DATA         32768

typedef struct {
    unsigned long op, addr, value, status;
    unsigned char data[CHD_DATA];
} CHD_REQ;
#define CHD_HEAD 16
#endif
