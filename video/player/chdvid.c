/* SPDX-License-Identifier: GPL-2.0-only
 * chdvid.c - see chdvid.h. The transfers follow Broadcom's Linux driver:
 * crystalhd_flea_start_tx_dma_engine and crystalhd_flea_hw_fire_rxdma. */
#include "chdvid.h"
#include "chdio.h"

void chd_log(const char *fmt, ...);

/* the DMA buffer: descriptors, input, two pictures */
#define TX_DESC   0
#define RX_DESC   0x1000                        /* two, 9000h each */
#define TX_DATA   0x14000
#define TX_MAX    0x10000
#define PIC_DATA  0x24000
#define PIC_1080  0x3FD000                      /* 1920 x 1088 x 2 and the record behind it */
#define PIC_720   0x1C3000

#define CMD 0x73763000ul
#define BCHP_MISC2_GLOBAL_CTRL 0x00502100       /* bchp_misc2.h: bit 1 picks YUY2 over UYVY */
#define RECORD_MAX 4096

static DWORD cmd[64], rsp[64];
static DWORD phys, picmax, chan, txinfo;
static DWORD txlist, txbusy, dram, avail, rxlist, rxbusy, rxseq, picq;
static DWORD put, take;                       /* the picture buffer to fill and to empty next; not the
                                                 * chip's list number: a notice uses a list but fills no buffer */
static DWORD full[2];                           /* bytes waiting in each picture buffer */
static int running, ended, failed, busy, closing;
static BYTE pkt[TX_MAX];
static char path[MAX_PATH], home[MAX_PATH];

static int fail(const char *why)
{
    if (!failed) chd_log("FAILED: %s", why);
    failed = 1;
    return 0;
}

static int command(const char *name, DWORD code)
{
    cmd[0] = CMD + code;
    if (!fw_cmd(name, cmd, rsp)) return fail(name);
    memset(cmd, 0, sizeof cmd);
    return 1;
}

/* 32-byte descriptors, one per 4 KB page */
static int desc(DWORD at, DWORD data, DWORD bytes, int tx, DWORD to)
{
    static DWORD d[8192];
    DWORD i, n = (bytes + 4095) / 4096;
    memset(d, 0, n * 32);
    for (i = 0; i < n; i++) {
        DWORD len = i == n - 1 ? bytes - i * 4096 : 4096, *q = d + i * 8;
        q[0] = tx ? to + i * 4096 : 0;
        q[1] = phys + data + i * 4096;
        q[3] = (len / 4) << 2;
        if (tx) q[4] = 0x40000000;
        if (i == n - 1) { q[3] |= 0x80000000; q[4] |= 0x80000000; }
        else q[5] = phys + at + (i + 1) * 32;
    }
    return dma_wr(at, d, n * 32);
}

static int firmware(const char *folder)
{
    HANDLE f;
    DWORD n = 0, size;
    BYTE *p;
    int ok = 0;
    wsprintfA(path, "%s\\BCM70015.FW", folder);
    f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return fail("no BCM70015.FW");
    size = GetFileSize(f, 0);
    p = size == 864276 ? VirtualAlloc(0, size, MEM_COMMIT, PAGE_READWRITE) : 0;
    if (p && ReadFile(f, p, size, &n, 0) && n == size)
        ok = crystalhd_flea_download_fw(&g_hw, p, size) == BC_STS_SUCCESS;
    if (p) VirtualFree(p, 0, MEM_RELEASE);
    CloseHandle(f);
    return ok ? 1 : fail("the chip did not take its firmware");
}

/* a decoder for one stream */
static int channel(void)
{
    DWORD fll = 4;
    memset(cmd, 0, sizeof cmd);
    cmd[4] = 1;                                 /* PES; H.264 is 0 */
    if (!command("OPEN", 0x100)) return 0;
    chan = rsp[3]; txinfo = rsp[11];
    if (chan > 31 || !txinfo || txinfo >= 0x4000000) return fail("OPEN gave a strange answer");
    cmd[3] = 1;                                 /* sync pin mode */
    if (!command("INPUT_PARAMS", 0x108)) return 0;
    cmd[2] = chan;
    if (!command("ACTIVATE", 0x102)) return 0;
    cmd[2] = chan; cmd[18] = 1; cmd[20] = 1;    /* ignore PTS timing, user data on */
    if (!command("START_VIDEO", 0x11A)) return 0;
    mem_wr(g_hw.FleaFLLUpdateAddr, &fll, 4);
    return !g_io_errors;
}

/* from reset to a decoder that waits for data */
static int chip(const char *folder)
{
    txlist = txbusy = dram = avail = rxlist = rxbusy = rxseq = picq = put = take = full[0] = full[1] = 0;
    failed = ended = closing = 0;
    crystalhd_flea_start_device(&g_hw);
    if (g_io_errors || !(reg(BCHP_DDR23_PHY_CONTROL_REGS_PLL_STATUS) & 1)) return fail("chip start");
    if (!firmware(folder)) return 0;
    picmax = PIC_1080;
    if (!dma_alloc(PIC_DATA + 2 * picmax, &phys)) {
        g_io_errors = 0;                        /* no such large block: a smaller one, up to 1280 x 720 */
        picmax = PIC_720;
        if (!dma_alloc(PIC_DATA + 2 * picmax, &phys)) return fail("no memory");
    }
    chd_log("DMA buffer at %lx, 2 pictures of %lu bytes", phys, picmax);
    if (!desc(RX_DESC, PIC_DATA, picmax, 0, 0) || !desc(RX_DESC + 0x9000, PIC_DATA + picmax, picmax, 0, 0))
        return fail("descriptors");
    setreg(BCHP_MISC2_GLOBAL_CTRL, (reg(BCHP_MISC2_GLOBAL_CTRL) & 0x7C) | 2);
    memset(cmd, 0, sizeof cmd);
    cmd[2] = 64; cmd[3] = 200000000; cmd[4] = 38400; cmd[5] = 3; cmd[6] = 1; cmd[8] = 2; cmd[9] = 1;
    if (!command("INIT", 0x001)) return 0;
    return channel();
}

int vid_open(const char *folder, const char *log)
{
    failed = running = 0;
    g_fw_wait = 0;
    lstrcpynA(home, folder, sizeof home);
    wsprintfA(path, "\\\\.\\%s\\W98CHD.VXD", folder);
    busy = 0;
    SetLastError(0);
    if (!chd_open(path, log)) { busy = GetLastError() == ERROR_SHARING_VIOLATION; return fail("no chip, or it is in use"); }
    running = 1;
    return chip(folder);
}

int vid_busy(void) { return busy; }

void vid_close(void)
{
    if (running) {
        /* at rest the firmware is told; in mid-stream the reset ends it */
        if (!failed && ended && !txbusy && !rxbusy) {
            memset(cmd, 0, sizeof cmd);
            cmd[2] = chan; cmd[3] = 1;
            if (command("STOP_VIDEO", 0x11B)) { cmd[2] = chan; cmd[3] = 1; command("CLOSE", 0x101); }
        }
        crystalhd_flea_stop_device(&g_hw);
    }
    running = 0;
    chd_close();
}

static void received(DWORD ye, DWORD ue)
{
    DWORD t[2], n = reg(rxlist ? BCHP_MISC1_Y_RX_LIST1_CUR_BYTE_CNT : BCHP_MISC1_Y_RX_LIST0_CUR_BYTE_CNT) * 4;
    if (n < 8 || n > picmax || !dma_rd(PIC_DATA + put * picmax + n - 8, t, 8)) {
        chd_log("picture of %lu bytes, status %lx %lx", n, ye, ue);
    } else if (n < 1024) {                      /* no picture, a notice: new format or end of stream */
        chd_log("notice: %08lx %08lx", t[0], t[1]);
        if (t[0] & 0x40000000) ended = 1;
    } else {
        full[put] = n;
        put ^= 1;
        if (t[0] & 0x40000000) ended = 1;
    }
    rxlist ^= 1;
}

int vid_poll(void)
{
    DWORD st, ye = 0, ue = 0, v, b, under;
    if (failed || g_io_errors) return 0;
    st = reg(BCHP_INTR_INTR_STATUS) & ~0x10000ul;       /* that one is fw_cmd's */
    if (st & 0x07000000) return fail("hardware error");
    if (st & 0x0202) {
        chd_log("input error %lx", reg(BCHP_MISC1_TX_DMA_ERROR_STATUS));
        return fail("input transfer");
    }
    if (st & 0x0101) {                          /* input transfer finished */
        mem_rd(txinfo + 16, &v, 4); v++; mem_wr(txinfo + 16, &v, 4);
        setreg(INDICATE_TX_DONE_REG, reg(INDICATE_TX_DONE_REG) + 1);
        txbusy = 0;
    }
    if (rxbusy) {                               /* a picture smaller than the buffer ends as an underrun */
        ye = reg(BCHP_MISC1_Y_RX_ERROR_STATUS);
        ue = reg(BCHP_MISC1_HIF_RX_ERROR_STATUS);
        if (ye) setreg(BCHP_MISC1_Y_RX_ERROR_STATUS, ye);
        if (ue) setreg(BCHP_MISC1_HIF_RX_ERROR_STATUS, ue);
        b = rxlist ? st >> 8 : st;
        under = rxlist ? 0x2000 : 0x800;
        if ((b & 0x0C) || (ye & under)) { rxbusy = 0; received(ye, ue); }
    }
    if (st & 0x20000) picq = reg(RX_DMA_PIC_QSTS_MBOX);
    if (st & 0x40000) {
        DWORD info[5];
        mem_rd(txinfo, info, 20);
        dram = info[0]; avail = info[1];
        if ((info[3] & 1) && !closing) return fail("the firmware stopped taking input");
    }
    if (st) {
        setreg(BCHP_INTR_INTR_CLR_REG, st);
        setreg(BCHP_INTR_EOI_CTRL, 1);
    }
    if (!rxbusy && !full[put] && (picq & (1ul << chan))) {
        DWORD p[7], fll = 4;
        picq &= ~(1ul << chan);
        memset(p, 0, sizeof p);
        p[0] = rxlist; p[1] = phys + RX_DESC + put * 0x9000; p[5] = rxseq++;
        rxbusy = 1;
        mem_wr(g_hw.FleaRxPicDelAddr, p, 28);
        setreg(RX_POST_MAILBOX, chan);
        mem_wr(g_hw.FleaFLLUpdateAddr, &fll, 4);
    }
    return !g_io_errors;
}

int vid_can_send(DWORD bytes)
{
    return !failed && !txbusy && dram && !(dram & 3) && avail >= bytes + 64;
}

static int transfer(DWORD n)                    /* pkt[0..n), n a multiple of 4 */
{
    DWORD z[3], k;
    dma_wr(TX_DATA, pkt, n);
    if (!desc(TX_DESC, TX_DATA, n, 1, dram)) return 0;
    z[0] = 0; z[1] = 0; z[2] = n;
    mem_wr(txinfo, z, 12);
    k = reg(BCHP_MISC1_TX_SW_DESC_LIST_CTRL_STS);
    if (!(k & 1)) setreg(BCHP_MISC1_TX_SW_DESC_LIST_CTRL_STS, k | 1);
    setreg(txlist ? BCHP_MISC1_TX_FIRST_DESC_U_ADDR_LIST1 : BCHP_MISC1_TX_FIRST_DESC_U_ADDR_LIST0, 0);
    setreg(txlist ? BCHP_MISC1_TX_FIRST_DESC_L_ADDR_LIST1 : BCHP_MISC1_TX_FIRST_DESC_L_ADDR_LIST0,
           (phys + TX_DESC) | 1);
    txlist ^= 1; txbusy = 1; dram = avail = 0;
    return !g_io_errors;
}

/* one PES packet at pkt + at; private = the 16 private bytes libcrystalhd marks its end packet with */
static DWORD pes(DWORD at, const BYTE *p, DWORD n, int private)
{
    BYTE *q = pkt + at;
    DWORD h = private ? 20 : 0, len = n + 3 + h;
    q[0] = 0; q[1] = 0; q[2] = 1; q[3] = 0xE0;
    q[4] = (BYTE)(len >> 8); q[5] = (BYTE)len; q[6] = 0x81; q[7] = private ? 1 : 0; q[8] = (BYTE)h;
    if (private) {
        memset(q + 9, 0, 20);
        q[9] = 0x80; q[10] = 'B'; q[11] = 'R'; q[12] = 'C'; q[13] = 'M';
        q[26] = q[27] = q[28] = 0xFF;
    }
    memcpy(q + 9 + h, p, n);
    return at + 9 + h + n;
}

static DWORD pad(DWORD n) { while (n & 3) pkt[n++] = 0; return n; }

int vid_send(const BYTE *p, DWORD n)
{
    if (!n || n > VID_CHUNK) return 0;
    return transfer(pad(pes(0, p, n, 0)));
}

int vid_send_end(void)
{
    static const BYTE eos[8] = { 0, 0, 1, 10, 0, 0, 1, 10 };
    BYTE m[155];
    DWORD n;
    memset(m, 0xFF, sizeof m);                  /* btp_video_done_es */
    memset(m, 0, 13); m[4] = 0x0C; m[15] = 0; m[16] = 1;
    memset(m + 29, 0, 7); m[36] = 0xBC;
    n = pes(0, eos, 8, 0);
    n = pes(n, m, sizeof m, 1);
    n = pes(n, eos, 8, 0);
    n = pes(n, eos, 8, 0);
    return transfer(pad(n));
}

int vid_picture(BYTE *buf, DWORD max, VID_PIC *pic)
{
    DWORD n = full[take], at = PIC_DATA + take * picmax, t[2], size;
    if (!n) return 0;
    full[take] = 0;                             /* the chip gets it back at the next vid_poll() */
    take ^= 1;
    if (!dma_rd(at + n - 8, t, 8)) return 0;
    pic->flags = t[0] & 0xC0000000;
    pic->width = t[0] & 0x3FFFFFFF;
    pic->height = t[1];
    size = pic->width * pic->height * 2;
    if (pic->width > 1920 || pic->height > 1088 || size + 8 > n || size > max) {
        chd_log("strange picture: %lu bytes, %lx %lx", n, t[0], t[1]);
        return 0;
    }
    dma_rd(at + size, &pic->number, 4);
    return dma_rd(at, buf, size);
}

/* while the firmware is told to stop: take what it still wants to give */
static void drain(void)
{
    vid_poll();
    full[0] = full[1] = 0;
    put = take = 0;
}

static int reopen(void)
{
    DWORD t = GetTickCount();
    /* let the transfers under way finish; a picture asked for may never come */
    while (GetTickCount() - t < (txbusy ? 300u : 30u)) { drain(); if (failed) return 0; Sleep(1); }
    closing = 1;
    g_fw_wait = drain;
    memset(cmd, 0, sizeof cmd);
    cmd[2] = chan; cmd[3] = 2;
    if (!command("FLUSH", 0x104)) return 0;
    cmd[2] = chan; cmd[3] = 1;
    if (!command("STOP_VIDEO", 0x11B)) return 0;
    cmd[2] = chan; cmd[3] = 1;
    if (!command("CLOSE", 0x101)) return 0;
    t = GetTickCount();
    while (rxbusy && GetTickCount() - t < 100) { drain(); Sleep(1); }
    g_fw_wait = 0;
    if (rxbusy) return fail("a picture transfer never ended");
    setreg(BCHP_INTR_INTR_CLR_REG, reg(BCHP_INTR_INTR_STATUS));
    setreg(BCHP_INTR_EOI_CTRL, 1);
    dram = avail = picq = put = take = full[0] = full[1] = rxseq = 0;
    ended = closing = 0;
    return channel();
}

/* The firmware closes the stream and opens a new one; if it will not, the chip
 * is started afresh, which takes a second more. */
int vid_restart(void)
{
    DWORD t = GetTickCount();
    int ok;
    if (g_io_errors) return 0;
    ok = !failed && reopen();
    g_fw_wait = 0;
    if (!ok) {
        chd_log("starting the chip again");
        crystalhd_flea_stop_device(&g_hw);
        ok = chip(home);
    }
    chd_log("ready for a new place after %lu ms", GetTickCount() - t);
    return ok;
}

int vid_ended(void) { return ended && !full[0] && !full[1]; }
