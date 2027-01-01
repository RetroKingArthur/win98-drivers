/* SPDX-License-Identifier: GPL-2.0-only
 * chdio.c - reaching the chip from a program: W98CHD.VXD, the log, and the
 * register/memory functions the start-up code calls. */
#include <windows.h>
#include <stdarg.h>
#include "chdio.h"

static CHD_REQ g_q;
static HANDLE g_vxd = INVALID_HANDLE_VALUE, g_log = INVALID_HANDLE_VALUE;
struct crystalhd_hw g_hw;
static struct crystalhd_adp g_adp;
int g_io_errors;

void *memcpy(void *d, const void *s, size_t n)
{
    void *p = d;
    size_t k = n >> 2;
    __asm__ volatile("cld\n\trep movsl\n\tmovl %3, %%ecx\n\trep movsb"
                     : "+D"(p), "+S"(s), "+c"(k) : "d"(n & 3) : "memory", "cc");
    return d;
}
void *memset(void *d, int c, size_t n)
{
    unsigned char *a = d;
    while (n--) *a++ = (unsigned char)c;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *a = d; const unsigned char *b = s;
    if (a <= b) while (n--) *a++ = *b++;
    else while (n--) a[n] = b[n];
    return d;
}
int memcmp(const void *x, const void *y, size_t n)
{
    const unsigned char *a = x, *b = y;
    for (; n--; a++, b++) if (*a != *b) return *a - *b;
    return 0;
}

/* every line reaches the disk before the next step: the log must survive a
 * freeze */
void chd_log(const char *fmt, ...)
{
    char line[1100];
    DWORD n;
    va_list ap;
    int k = wsprintfA(line, "%8lu ", GetTickCount());
    va_start(ap, fmt);
    k += wvsprintfA(line + k, fmt, ap);
    va_end(ap);
    while (k && (line[k - 1] == '\n' || line[k - 1] == ' '))
        k--;
    line[k++] = '\r'; line[k++] = '\n';
    WriteFile(g_log, line, (DWORD)k, &n, 0);
    FlushFileBuffers(g_log);
}

static int call(DWORD op, DWORD addr, DWORD value)
{
    DWORD n;
    if (g_io_errors) return 0;  /* one refused access: the chip is not in a known state */
    g_q.op = op; g_q.addr = addr; g_q.value = value; g_q.status = 99;
    if (!DeviceIoControl(g_vxd, W98CHD_IOCTL, &g_q, sizeof g_q, &g_q, sizeof g_q, &n, 0) ||
        g_q.status != CHD_OK) {
        g_io_errors++;
        chd_log("driver: op %lu addr %lx value %lx -> status %lu", op, addr, value, g_q.status);
        return 0;
    }
    return 1;
}

DWORD reg(DWORD r) { return call(CHD_OP_REG_RD, r, 0) ? g_q.value : 0xFFFFFFFF; }
void setreg(DWORD r, DWORD v) { call(CHD_OP_REG_WR, r, v); }

int mem_rd(DWORD a, void *buf, DWORD n)
{
    char *p = buf;
    while (n) {
        DWORD k = n > CHD_DATA ? CHD_DATA : n;
        if (!call(CHD_OP_MEM_RD, a, k)) return 0;
        memcpy(p, g_q.data, k);
        p += k; a += k; n -= k;
    }
    return 1;
}

int mem_wr(DWORD a, const void *buf, DWORD n)
{
    const char *p = buf;
    while (n) {
        DWORD k = n > CHD_DATA ? CHD_DATA : n;
        memcpy(g_q.data, p, k);
        if (!call(CHD_OP_MEM_WR, a, k)) return 0;
        p += k; a += k; n -= k;
    }
    return 1;
}

int dma_alloc(DWORD n, DWORD *phys)
{
    if (!call(CHD_OP_DMA_ALLOC, 0, n)) return 0;
    *phys = g_q.addr;
    return 1;
}
int dma_rd(DWORD off, void *buf, DWORD n)
{
    char *p = buf;
    while (n) {
        DWORD k = n > CHD_DATA ? CHD_DATA : n;
        if (!call(CHD_OP_DMA_RD, off, k)) return 0;
        memcpy(p, g_q.data, k);
        p += k; off += k; n -= k;
    }
    return 1;
}
int dma_wr(DWORD off, const void *buf, DWORD n)
{
    const char *p = buf;
    while (n) {
        DWORD k = n > CHD_DATA ? CHD_DATA : n;
        memcpy(g_q.data, p, k);
        if (!call(CHD_OP_DMA_WR, off, k)) return 0;
        p += k; off += k; n -= k;
    }
    return 1;
}

/* the start-up code's accesses; with g_trace each is on the disk before it
 * happens, so after a freeze the last line names the access that did it */
int g_trace;
static uint32_t h_rd(struct crystalhd_adp *a, uint32_t r)
{
    uint32_t v;
    (void)a;
    if (g_trace) chd_log("rd %08lx", (DWORD)r);
    v = reg(r);
    if (g_trace) chd_log("   = %08lx", (DWORD)v);
    return v;
}
static void h_wr(struct crystalhd_adp *a, uint32_t r, uint32_t v)
{
    (void)a;
    if (g_trace) chd_log("wr %08lx %08lx", (DWORD)r, (DWORD)v);
    setreg(r, v);
}
static BC_STATUS h_mrd(struct crystalhd_hw *h, uint32_t a, uint32_t dw, uint32_t *b)
{ (void)h; return mem_rd(a, b, dw * 4) ? BC_STS_SUCCESS : BC_STS_ERROR; }
static BC_STATUS h_mwr(struct crystalhd_hw *h, uint32_t a, uint32_t dw, uint32_t *b)
{
    static DWORD back[CHD_DATA / 4];
    DWORD off, i, bad = 0;
    (void)h;
    if (!mem_wr(a, b, dw * 4)) return BC_STS_ERROR;
    if (dw < 1024) return BC_STS_SUCCESS;
    for (off = 0; off < dw; off += CHD_DATA / 4) {      /* the firmware: read it back */
        DWORD n = dw - off > CHD_DATA / 4 ? CHD_DATA / 4 : dw - off;
        if (!mem_rd(a + off * 4, back, n * 4)) return BC_STS_ERROR;
        for (i = 0; i < n; i++)
            if (back[i] != b[off + i] && bad++ < 8)
                chd_log("  at %lx wrote %08lx read %08lx", a + (off + i) * 4, (DWORD)b[off + i], back[i]);
    }
    chd_log("read back %lu words: %lu wrong", dw, bad);
    return BC_STS_SUCCESS;
}

int chd_open(const char *vxd, const char *log)
{
    DWORD i;
    g_log = CreateFileA(log, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, 0, 0);
    if (g_log == INVALID_HANDLE_VALUE) return 0;
    g_vxd = CreateFileA(vxd, 0, 0, 0, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, 0);
    if (g_vxd == INVALID_HANDLE_VALUE) {
        chd_log("W98CHD.VXD did not open, error %lu", GetLastError());
        return 0;
    }
    if (!call(CHD_OP_FIND, 0, 0)) return 0;
    chd_log("driver version %lu, chip at PCI %lx", g_q.value, g_q.addr);
    for (i = 0; i < 64; i += 16) {
        DWORD *c = (DWORD *)(g_q.data + i);
        chd_log("  config %02lx: %08lx %08lx %08lx %08lx", i, c[0], c[1], c[2], c[3]);
    }
    g_hw.adp = &g_adp;
    g_hw.pfnReadDevRegister = h_rd;
    g_hw.pfnWriteDevRegister = h_wr;
    g_hw.pfnDevDRAMRead = h_mrd;
    g_hw.pfnDevDRAMWrite = h_mwr;
    return 1;
}

void chd_close(void)
{
    if (g_vxd != INVALID_HANDLE_VALUE) CloseHandle(g_vxd);
    chd_log("closed");
    CloseHandle(g_log);
}

/* one firmware command: 64 words out, 64 back, by mailbox; polled. The firmware
 * may first want to be rid of a picture: g_fw_wait sees to that meanwhile. */
void (*g_fw_wait)(void);
int fw_cmd(const char *name, DWORD *cmd, DWORD *rsp)
{
    DWORD t0 = GetTickCount(), a, s;
    static DWORD seq;
    cmd[1] = ++seq;
    if (!mem_wr(g_hw.fwcmdPostAddr, cmd, 256)) return 0;
    setreg(g_hw.fwcmdPostMbox, g_hw.fwcmdPostAddr);
    for (;;) {
        s = reg(BCHP_INTR_INTR_STATUS);
        if (s & 0x10000) break;             /* ArmMbox0: command done */
        if (GetTickCount() - t0 > 2000) {
            chd_log("%s: no answer in 2 s, interrupt status %lx", name, s);
            return 0;
        }
        if (g_fw_wait) g_fw_wait();
        Sleep(1);
    }
    setreg(BCHP_INTR_INTR_CLR_REG, 0x10000);
    setreg(BCHP_INTR_EOI_CTRL, 1);
    a = reg(g_hw.fwcmdRespMbox);
    if (!mem_rd(a, rsp, 256)) return 0;
    chd_log("%s: answer after %lu ms at %lx: %08lx %08lx status %08lx %08lx %08lx %08lx %08lx %08lx", name,
            GetTickCount() - t0, a, rsp[0], rsp[1], rsp[2], rsp[3], rsp[4], rsp[5], rsp[6], rsp[7]);
    return rsp[0] == cmd[0] && rsp[2] == 0;
}
