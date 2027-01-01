/* SPDX-License-Identifier: GPL-2.0-only
 * w98chd.c - W98CHD.VXD: access to the Broadcom BCM70015 "Crystal HD" video
 * decoder (PCI 14E4:1615) on Windows 98. The chip's start-up and decoder logic
 * lives in the program; this VxD only reaches the chip:
 *   - BAR0: registers, directly or through the FFF8h/FFFCh index pair;
 *   - BAR2: a 64 KB window on the chip's memory, moved by a register;
 *   - one physically contiguous buffer for the chip's bus-master transfers.
 * It takes no interrupt: the chip's INTx line is switched off in its PCI
 * command register while the VxD is open, and programs poll. When the program
 * closes it or dies, the chip is reset before the buffer is freed.
 * Register access follows crystalhd_flea_reg_rd/_wr and _mem_rd/_wr of
 * Broadcom's Linux driver (GPL v2).
 */
#include "w98chd_api.h"

typedef unsigned char u8;
typedef unsigned long u32;

#define REG_RESET       0x00502200ul    /* MISC3_RESET_CTRL */
#define REG_WINDOW      0x00502120ul    /* MISC2_DIRECT_WINDOW_CONTROL */
#define CHIP_ID         0x161514E4ul
#define DRAM_SIZE       0x04000000ul
#define WIN_SIZE        0x10000ul
/* the memory controller is at 0180xxxxh; bit 28 selects the register bus */
#define REG_LIMIT       0x10000000ul
#define DMA_MAX         0x00900000ul    /* two 1920x1088 pictures */

static u32 g_pci;               /* bus << 16 | dev << 11; 0 = not found */
static u32 g_cmd;               /* the PCI command register as found */
static volatile u8 *g_reg, *g_win;
static u32 g_dma, g_dma_phys, g_dma_size;
static u32 g_touched;           /* a chip register was written */

void *memcpy(void *d, const void *s, unsigned int n)
{
    void *p = d;
    unsigned int k = n >> 2;
    __asm__ volatile("cld\n\trep movsl\n\tmovl %3, %%ecx\n\trep movsb"
                     : "+D"(p), "+S"(s), "+c"(k) : "d"(n & 3) : "memory", "cc");
    return d;
}

static inline u32 inl(unsigned short port)
{
    u32 v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void outl(unsigned short port, u32 v)
{
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}

static inline u32 irq_off(void)
{
    u32 f;
    __asm__ volatile("pushfl\n\tpopl %0\n\tcli" : "=r"(f) : : "memory");
    return f;
}

static inline void irq_restore(u32 f)
{
    __asm__ volatile("pushl %0\n\tpopfl" : : "r"(f) : "memory", "cc");
}

static u32 pci_rd(u32 a)
{
    u32 v, f = irq_off();
    outl(0xCF8, 0x80000000ul | a);
    v = inl(0xCFC);
    irq_restore(f);
    return v;
}

static void pci_wr(u32 a, u32 v)
{
    u32 f = irq_off();
    outl(0xCF8, 0x80000000ul | a);
    outl(0xCFC, v);
    irq_restore(f);
}

/* ---- VMM services (C calling convention) */

static u32 map_phys(u32 phys, u32 bytes)        /* _MapPhysToLinear */
{
    u32 r;
    __asm__ volatile("pushl $0\n\tpushl %2\n\tpushl %1\n\t"
                     "int $0x20\n\t.long 0x0001006C\n\taddl $12, %%esp"
                     : "=a"(r) : "r"(phys), "r"(bytes) : "ecx", "edx", "memory", "cc");
    return r == 0xFFFFFFFFul ? 0 : r;
}

/* _PageAllocate(pages, PG_SYS, 0, align 0, 0, FFFFFh, &phys,
 *               ZEROINIT | USEALIGN | CONTIG | FIXED) */
static u32 page_alloc(u32 pages, u32 *phys)
{
    u32 r;
    __asm__ volatile("pushl $0x0F\n\tpushl %2\n\tpushl $0xFFFFF\n\tpushl $0\n\t"
                     "pushl $0\n\tpushl $0\n\tpushl $1\n\tpushl %1\n\t"
                     "int $0x20\n\t.long 0x00010053\n\taddl $32, %%esp"
                     : "=a"(r) : "r"(pages), "r"(phys) : "ecx", "edx", "memory", "cc");
    return r;
}

static void page_free(u32 lin)                  /* _PageFree(lin, 0) */
{
    u32 r;
    __asm__ volatile("pushl $0\n\tpushl %1\n\t"
                     "int $0x20\n\t.long 0x00010055\n\taddl $8, %%esp"
                     : "=a"(r) : "r"(lin) : "ecx", "edx", "memory", "cc");
    (void)r;
}

/* ---- the chip */

static u32 rd(volatile u8 *p) { return *(volatile u32 *)p; }
static void wr(volatile u8 *p, u32 v) { *(volatile u32 *)p = v; }

static int direct(u32 r) { return (r >> 16) == 0 || (r >> 16) == 0x50; }

static u32 reg_rd(u32 r)
{
    u32 v, f;
    if (direct(r))
        return rd(g_reg + (r & 0xFFFF));
    f = irq_off();
    wr(g_reg + 0xFFF8, r | 0x10000000ul);
    v = rd(g_reg + 0xFFFC);
    irq_restore(f);
    return v;
}

static void reg_wr(u32 r, u32 v)
{
    u32 f;
    if (direct(r)) {
        wr(g_reg + (r & 0xFFFF), v);
        return;
    }
    f = irq_off();
    wr(g_reg + 0xFFF8, r | 0x10000000ul);
    wr(g_reg + 0xFFFC, v);
    irq_restore(f);
}

static void mem_copy(u32 a, u32 *buf, u32 n, int write)
{
    u32 base = 1;
    for (; n; n -= 4, a += 4, buf++) {
        if ((a & ~(WIN_SIZE - 1)) != base) {
            base = a & ~(WIN_SIZE - 1);
            reg_wr(REG_WINDOW, base | 1);
        }
        if (write)
            wr(g_win + (a & (WIN_SIZE - 1)), *buf);
        else
            *buf = rd(g_win + (a & (WIN_SIZE - 1)));
    }
    if (write)                  /* flush the memory arbiter, as Linux does */
        (void)rd(g_win + ((a - 4) & (WIN_SIZE - 1)));
}

static u32 find_chip(void)
{
    u32 b, d, a, bar0, bar2;
    if (g_reg)
        return CHD_OK;
    for (b = 0; b < 256; b++)
        for (d = 0; d < 32; d++) {
            a = b << 16 | d << 11;
            if (pci_rd(a) == CHIP_ID)
                goto found;
        }
    return CHD_NO_CHIP;
found:
    bar0 = pci_rd(a | 0x10);
    bar2 = pci_rd(a | 0x18);
    /* both memory bars, below 4 GB, assigned, decoding on, powered up (D0) */
    if ((bar0 & 1) || (bar2 & 1) || pci_rd(a | 0x14) || pci_rd(a | 0x1C) ||
        !(bar0 & ~0xFul) || !(bar2 & ~0xFul) || !(pci_rd(a | 4) & 2) ||
        (pci_rd(a | 0x4C) & 3))
        return CHD_NO_CHIP;
    g_win = (volatile u8 *)map_phys(bar2 & ~0xFul, WIN_SIZE);
    if (!g_win)
        return CHD_NO_MAP;
    g_reg = (volatile u8 *)map_phys(bar0 & ~0xFul, 0x10000);
    if (!g_reg)
        return CHD_NO_MAP;
    g_pci = a;
    g_cmd = pci_rd(a | 4) & 0xFFFF;
    /* INTx off, bus master on; the status half is write-1-to-clear: write 0 */
    pci_wr(a | 4, g_cmd | 0x0404);
    return CHD_OK;
}

static void shut(void)
{
    u32 i;
    if (g_reg && g_touched) {
        reg_wr(REG_RESET, 1);           /* stops every transfer */
        for (i = 0; i < 100000 && (reg_rd(REG_RESET) & 1); i++)
            ;
        g_touched = 0;
    }
    if (g_reg)
        pci_wr(g_pci | 4, g_cmd);
    if (g_dma)
        page_free(g_dma);
    g_dma = g_dma_size = 0;
    g_reg = 0;                          /* the mapping itself stays with Windows */
}

static void request(CHD_REQ *r)
{
    u32 i;
    r->status = CHD_REFUSED;
    if (r->op != CHD_OP_FIND && !g_reg)
        return;
    switch (r->op) {
    case CHD_OP_FIND:
        r->status = find_chip();
        if (r->status)
            return;
        r->addr = g_pci;
        r->value = W98CHD_VERSION;
        for (i = 0; i < 256; i += 4)
            *(u32 *)(r->data + i) = pci_rd(g_pci | i);
        return;
    case CHD_OP_REG_RD:
    case CHD_OP_REG_WR:
        if ((r->addr & 3) || r->addr >= REG_LIMIT)
            return;
        if (r->op == CHD_OP_REG_RD)
            r->value = reg_rd(r->addr);
        else {
            g_touched = 1;
            reg_wr(r->addr, r->value);
        }
        break;
    case CHD_OP_MEM_RD:
    case CHD_OP_MEM_WR:
        if ((r->addr & 3) || (r->value & 3) || !r->value || r->value > CHD_DATA ||
            r->addr >= DRAM_SIZE || r->addr + r->value > DRAM_SIZE)
            return;
        g_touched = 1;
        mem_copy(r->addr, (u32 *)r->data, r->value, r->op == CHD_OP_MEM_WR);
        break;
    case CHD_OP_DMA_ALLOC:
        if (!g_dma) {
            if (!r->value || r->value > DMA_MAX)
                return;
            r->value = (r->value + 4095) & ~4095ul;
            g_dma = page_alloc(r->value >> 12, &g_dma_phys);
            if (!g_dma) {
                r->status = CHD_NO_MEMORY;
                return;
            }
            g_dma_size = r->value;
        }
        r->addr = g_dma_phys;
        r->value = g_dma_size;
        break;
    case CHD_OP_DMA_RD:
    case CHD_OP_DMA_WR:
        if (!r->value || r->value > CHD_DATA || r->addr >= g_dma_size ||
            r->value > g_dma_size - r->addr)
            return;
        if (r->op == CHD_OP_DMA_RD)
            memcpy(r->data, (void *)(g_dma + r->addr), (unsigned int)r->value);
        else
            memcpy((void *)(g_dma + r->addr), r->data, (unsigned int)r->value);
        break;
    default:
        return;
    }
    r->status = CHD_OK;
}

typedef struct {
    u32 Internal1, VMHandle, Internal2, dwIoControlCode;
    u8 *lpvInBuffer;
    u32 cbInBuffer;
    u8 *lpvOutBuffer;
    u32 cbOutBuffer;
    u32 *lpcbBytesReturned;
    void *lpoOverlapped;
    u32 hDevice, tagProcess;
} DIOCPARAMS;

static u32 g_owner;             /* one program at a time */

/* The request is worked on in place, in the caller's buffer: in and out must
 * be the same CHD_REQ. */
u32 __stdcall vxd_ioctl(u32 code, u32 ddb, u32 hdevice, DIOCPARAMS *p)
{
    (void)ddb; (void)hdevice;
    switch (code) {
    case 0:                     /* open */
        if (g_owner)
            return 32;          /* ERROR_SHARING_VIOLATION */
        g_owner = p->tagProcess ? p->tagProcess : 1;
        return 0;
    case 0xFFFFFFFF:            /* close, also when the program dies */
        if (g_owner == (p->tagProcess ? p->tagProcess : 1)) {
            shut();
            g_owner = 0;
        }
        return 0;
    case W98CHD_IOCTL:
        if (p->cbInBuffer < sizeof(CHD_REQ) || p->cbOutBuffer < sizeof(CHD_REQ) ||
            p->lpvInBuffer != p->lpvOutBuffer)
            return 87;          /* ERROR_INVALID_PARAMETER */
        request((CHD_REQ *)p->lpvOutBuffer);
        if (p->lpcbBytesReturned)
            *p->lpcbBytesReturned = sizeof(CHD_REQ);
        return 0;
    }
    return 1;                   /* ERROR_INVALID_FUNCTION */
}

__asm__(
    ".text\n"
    ".globl _W98CHD_Control\n"
    "_W98CHD_Control:\n"
    "\tcmpl $0x23, %eax\n"          /* W32_DEVICEIOCONTROL */
    "\tjne 1f\n"
    "\tpushl %esi\n"
    "\tpushl %edx\n"
    "\tpushl %ebx\n"
    "\tpushl %ecx\n"
    "\tcall _vxd_ioctl@16\n"
    "\tcmpl $1, %eax\n"
    "\tret\n"
    "1:\tclc\n"
    "\tret\n"
    ".data\n"
    ".p2align 2\n"
    ".globl _W98CHD_DDB\n"
    "_W98CHD_DDB:\n"
    "\t.long 0\n"
    "\t.short 0x0400\n"
    "\t.short 0\n"
    "\t.byte 1, 0\n"
    "\t.short 0\n"
    "\t.ascii \"W98CHD  \"\n"
    "\t.long 0x80000000\n"
    "\t.long _W98CHD_Control\n"
    "\t.long 0, 0, 0, 0, 0, 0, 0, 0\n"
    "\t.ascii \"verP\"\n"
    "\t.long 0x50\n"
    "\t.ascii \"1vsR2vsR3vsR\"\n"
);
