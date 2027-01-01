/* SPDX-License-Identifier: GPL-2.0-only
 * CHDDEC: decodes C:\CHD\CLIP.PES (from tools/mkpes.py) and logs a CRC of each
 * picture to C:\CHD\CHDDEC.TXT; picture 12 goes to C:\CHD\FRAME.BIN (YUY2,
 * the only layout this chip sends besides UYVY).
 * Transfers follow crystalhd_flea_start_tx_dma_engine and _hw_fire_rxdma. */
#include <windows.h>
#include "chdio.h"

/* the DMA buffer: descriptors, input data, picture */
#define TX_DESC   0
#define Y_DESC    0x1000
#define TX_DATA   0x5000
#define TX_MAX    0x10000
#define Y_DATA    0x15000
#define Y_MAX     0x1C3000   /* 1280 x 720 and the picture record */
#define DMA_SIZE  (Y_DATA + Y_MAX)

/* bchp_misc2.h: bit 1 picks YUY2 over UYVY */
#define BCHP_MISC2_GLOBAL_CTRL 0x00502100
#define CMD 0x73763000ul
static int g_speed;
static DWORD cmd[64], rsp[64], g_phys, g_crc[256];
static BYTE g_file[1048576], g_y[Y_MAX], g_luma[Y_MAX / 2];

static DWORD crc(DWORD c, const BYTE *p, DWORD n)
{
    c = ~c;
    while (n--) c = g_crc[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}

static DWORD load(const char *name, void *buf, DWORD max)
{
    HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE) { chd_log("no %s", name); return 0; }
    ReadFile(f, buf, max, &n, 0);
    CloseHandle(f);
    return n;
}

/* 32-byte descriptors, one per 4 KB page */
static int desc(DWORD at, DWORD data, DWORD bytes, int tx, DWORD dram)
{
    static DWORD d[4096];
    DWORD i, n = (bytes + 4095) / 4096;
    memset(d, 0, n * 32);
    for (i = 0; i < n; i++) {
        DWORD len = i == n - 1 ? bytes - i * 4096 : 4096, *q = d + i * 8;
        q[0] = tx ? dram + i * 4096 : 0;
        q[1] = g_phys + data + i * 4096;
        q[3] = (len / 4) << 2;
        if (tx) q[4] = 0x40000000;
        if (i == n - 1) { q[3] |= 0x80000000; q[4] |= 0x80000000; }
        else q[5] = g_phys + at + (i + 1) * 32;
    }
    return dma_wr(at, d, n * 32);
}

static int command(const char *name, DWORD code)
{
    cmd[0] = CMD + code;
    if (!fw_cmd(name, cmd, rsp)) { chd_log("%s FAILED", name); return 0; }
    memset(cmd, 0, sizeof cmd);
    return 1;
}

static int decode(void)
{
    DWORD size, pos = 0, chan, txinfo, info[5], t0, last, st, k;
    DWORD txlist = 0, rxlist = 0, rxseq = 0, pics = 0, fll = 4;
    DWORD avail = 0, dram = 0, txbusy = 0, rxbusy = 0, picq = 0, txn = 0, ye, ue, rxlog = 0;
    int eos = 0;
    DWORD first = 0, final = 0, good = 0;

    size = load("C:\\CHD\\BCM70015.FW", g_file, sizeof g_file);
    if (size != 864276) return 0;
    if (crystalhd_flea_download_fw(&g_hw, g_file, size) != BC_STS_SUCCESS) return 0;
    size = load(g_speed ? "C:\\CHD\\CLIP720.PES" : "C:\\CHD\\CLIP.PES", g_file, sizeof g_file) & ~3ul;
    chd_log("clip: %lu bytes", size);
    if (!size || !dma_alloc(DMA_SIZE, &g_phys)) return 0;
    chd_log("DMA buffer at %lx", g_phys);
    if (!desc(Y_DESC, Y_DATA, Y_MAX, 0, 0)) return 0;

    setreg(BCHP_MISC2_GLOBAL_CTRL, (reg(BCHP_MISC2_GLOBAL_CTRL) & 0x7C) | 2);  /* YUY2 */
    memset(cmd, 0, sizeof cmd);
    cmd[2] = 64; cmd[3] = 200000000; cmd[4] = 38400; cmd[5] = 3; cmd[6] = 1; cmd[8] = 2; cmd[9] = 1;
    if (!command("INIT", 0x001)) return 0;
    cmd[4] = 1;                                 /* PES; H.264 is 0 */
    if (!command("OPEN", 0x100)) return 0;
    chan = rsp[3]; txinfo = rsp[11];
    chd_log("channel %lu, input buffer record at %lx", chan, txinfo);
    if (chan > 31 || !txinfo || txinfo >= 0x4000000) return 0;
    cmd[3] = 1;                                 /* sync pin mode */
    if (!command("INPUT_PARAMS", 0x108)) return 0;
    cmd[2] = chan;
    if (!command("ACTIVATE", 0x102)) return 0;
    cmd[2] = chan; cmd[18] = 1; cmd[20] = 1;    /* ignore PTS timing, user data on */
    if (!command("START_VIDEO", 0x11A)) return 0;
    mem_wr(g_hw.FleaFLLUpdateAddr, &fll, 4);

    t0 = last = GetTickCount();
    while (!eos && !g_io_errors) {
        DWORD now = GetTickCount();
        if (now - last > 4000 || now - t0 > 30000) {
            chd_log("stopped: nothing for %lu ms; sent %lu of %lu, tx busy %lx, rx busy %lx, status %lx",
                    now - last, pos, size, txbusy, rxbusy, reg(BCHP_INTR_INTR_STATUS));
            break;
        }
        st = reg(BCHP_INTR_INTR_STATUS);
        ye = rxbusy ? reg(BCHP_MISC1_Y_RX_ERROR_STATUS) : 0;
        ue = rxbusy ? reg(BCHP_MISC1_HIF_RX_ERROR_STATUS) : 0;
        if (st | ye | ue) {
            if (st & 0x07000000) { chd_log("hardware error %08lx", st); break; }
            if (st & 0x0303) {                  /* input transfer finished */
                DWORD v;
                if (st & 0x0202) {
                    v = reg(BCHP_MISC1_TX_DMA_ERROR_STATUS);
                    chd_log("tx error %08lx status %08lx", v, st);
                    setreg(BCHP_MISC1_TX_DMA_ERROR_STATUS, v);
                    break;
                }
                mem_rd(txinfo + 16, &v, 4); v++; mem_wr(txinfo + 16, &v, 4);
                setreg(INDICATE_TX_DONE_REG, reg(INDICATE_TX_DONE_REG) + 1);
                txbusy = 0; last = now;
            }
            if (ye | ue | (st & 0x3C3C)) {      /* output transfer finished */
                DWORD b = rxlist ? st >> 8 : st, under = rxlist ? 0x2000 : 0x800;
                if (rxlog++ < 12) chd_log("rx list %lu: int %08lx, y status %lx, uv status %lx", rxlist, st, ye, ue);
                if (ye) setreg(BCHP_MISC1_Y_RX_ERROR_STATUS, ye);
                if (ue) setreg(BCHP_MISC1_HIF_RX_ERROR_STATUS, ue);
                /* a picture smaller than the buffer ends as an underrun: normal */
                if ((b & 0x0C) || (ye & under)) rxbusy &= ~1ul;
                if (!rxbusy && picq != 0xFFFFFFFF) {
                    DWORD yn = reg(rxlist ? BCHP_MISC1_Y_RX_LIST1_CUR_BYTE_CNT : BCHP_MISC1_Y_RX_LIST0_CUR_BYTE_CNT) * 4;
                    DWORD line, wf, w;
                    if (yn < 1024 || yn > Y_MAX) {
                        chd_log("odd picture: %lu bytes, int %08lx, status %lx %lx", yn, st, ye, ue);
                    } else if (g_speed) {       /* 1: decode only, 2: and copy the picture out */
                        if (g_speed == 2) dma_rd(Y_DATA, g_y, yn);
                        final = GetTickCount();
                        if (!first) first = final;
                        good++;
                    } else {
                        dma_rd(Y_DATA, g_y, yn);
                        line = *(DWORD *)(g_y + yn - 4); wf = *(DWORD *)(g_y + yn - 8); w = wf & 0x3FFFFFFF;
                        if (line > 1092 || w > 2048 || line * w * 2 + 8 > yn)
                            chd_log("bad picture record: line %lx width %lx, %lu bytes", line, wf, yn);
                        else {
                            for (k = 0; k < line * w; k++) g_luma[k] = g_y[k * 2];
                            chd_log("pic %lu: %lu bytes, lines %lu width %08lx, number %lu, luma crc %08lx",
                                    pics, yn, line, wf, *(DWORD *)(g_y + line * w * 2), crc(0, g_luma, line * w));
                            if (pics == 12) {
                                HANDLE f = CreateFileA("C:\\CHD\\FRAME.BIN", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
                                WriteFile(f, g_y, line * w * 2, &k, 0); CloseHandle(f);
                            }
                            if (wf & 0x40000000) eos = 1;
                        }
                    }
                    pics++; rxlist ^= 1; last = now;
                }
            }
            if (st & 0x20000) picq = reg(RX_DMA_PIC_QSTS_MBOX);
            if (st & 0x40000) {
                mem_rd(txinfo, info, 20);
                dram = info[0]; avail = info[1];
                if (txn < 3) chd_log("firmware offers %lu bytes at %lx, flags %lx", avail, dram, info[3]);
                if (info[3] & 1) { chd_log("firmware stopped taking input"); break; }
            }
            setreg(BCHP_INTR_INTR_CLR_REG, st);
            setreg(BCHP_INTR_EOI_CTRL, 1);
        }
        if (!rxbusy && (picq & (1ul << chan))) {
            DWORD p[7];
            picq &= ~(1ul << chan);
            p[0] = rxlist; p[1] = g_phys + Y_DESC; p[2] = 0; p[3] = 0; p[4] = 0;
            p[5] = rxseq++; p[6] = 0;
            rxbusy = 1;
            mem_wr(g_hw.FleaRxPicDelAddr, p, 28);
            setreg(RX_POST_MAILBOX, chan);
            mem_wr(g_hw.FleaFLLUpdateAddr, &fll, 4);
        }
        if (!txbusy && pos < size && dram && !(dram & 3) && avail >= 4) {
            DWORD n = size - pos, z[3];
            if (n > TX_MAX) n = TX_MAX;
            if (n > avail) n = avail & ~3ul;
            dma_wr(TX_DATA, g_file + pos, n);
            if (!desc(TX_DESC, TX_DATA, n, 1, dram)) break;
            z[0] = 0; z[1] = 0; z[2] = n;
            mem_wr(txinfo, z, 12);
            k = reg(BCHP_MISC1_TX_SW_DESC_LIST_CTRL_STS);
            if (!(k & 1)) setreg(BCHP_MISC1_TX_SW_DESC_LIST_CTRL_STS, k | 1);
            setreg(txlist ? BCHP_MISC1_TX_FIRST_DESC_U_ADDR_LIST1 : BCHP_MISC1_TX_FIRST_DESC_U_ADDR_LIST0, 0);
            setreg(txlist ? BCHP_MISC1_TX_FIRST_DESC_L_ADDR_LIST1 : BCHP_MISC1_TX_FIRST_DESC_L_ADDR_LIST0,
                   (g_phys + TX_DESC) | 1);
            if (txn++ < 6) chd_log("sent %lu bytes to %lx (list %lu)", n, dram, txlist);
            pos += n; txlist ^= 1; txbusy = 1; dram = avail = 0;
        } else if (!st)
            Sleep(1);
    }
    t0 = GetTickCount() - t0;
    chd_log("%lu pictures in %lu ms, end of stream %d", pics, t0, eos);
    if (g_speed && good > 1)
        chd_log("SPEED %d: %lu pictures, %lu ms from first to last, %lu.%lu a second", g_speed, good, final - first,
                (good - 1) * 1000 / (final - first + 1), (good - 1) * 10000 / (final - first + 1) % 10);
    cmd[2] = chan; cmd[3] = 1;
    command("STOP_VIDEO", 0x11B);
    memset(cmd, 0, sizeof cmd);
    cmd[2] = chan; cmd[3] = 1;
    command("CLOSE", 0x101);
    return pics > 1;
}

void __stdcall start(void)
{
    int ok = 0;
    DWORD i, j, c;
    char *a = GetCommandLineA();
    while (a[0] && a[1]) a++;
    g_speed = *a == '1' ? 1 : *a == '2' ? 2 : 0;       /* CHDDEC speed1 | speed2 */
    for (i = 0; i < 256; i++) {
        for (c = i, j = 0; j < 8; j++) c = c & 1 ? (c >> 1) ^ 0xEDB88320ul : c >> 1;
        g_crc[i] = c;
    }
    if (chd_open("\\\\.\\C:\\CHD\\W98CHD.VXD", "C:\\CHD\\CHDDEC.TXT")) {
        crystalhd_flea_start_device(&g_hw);
        ok = !g_io_errors && (reg(BCHP_DDR23_PHY_CONTROL_REGS_PLL_STATUS) & 1);
        if (ok) ok = decode();
        crystalhd_flea_stop_device(&g_hw);
        if (g_io_errors) ok = 0;
        chd_log(ok ? "RESULT: PASS" : "RESULT: FAIL");
    }
    chd_close();
    ExitProcess(ok ? 0 : 1);
}
