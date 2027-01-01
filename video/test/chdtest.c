/* SPDX-License-Identifier: GPL-2.0-only
 * CHDTEST: starts the chip one stage at a time and logs to C:\CHD\CHDTEST.TXT.
 *   CHDTEST regs   read a few registers, change nothing in the chip
 *   CHDTEST init   start the chip, check its memory controller, stop it
 *   CHDTEST ram    start the chip, test its memory, stop it
 *   CHDTEST fw     start it, load the firmware, ask its version, stop it */
#include <windows.h>
#include "chdio.h"

static DWORD g_buf[262144 / 4 * 4];
static DWORD cmd[64], rsp[64];

static DWORD pat(DWORD a) { return (a * 0x9E3779B1ul) ^ (a >> 7) ^ 0xA5C35A3Cul; }

static int ram_test(void)
{
    static const DWORD at[] = { 0, 0x10000, 0xFFF00, 0x1000000, 0x1FFE000, 0x2ABC000, 0x3FFE000 };
    DWORD i, k, bad = 0;
    for (k = 0; k < 7; k++) {
        for (i = 0; i < 2048; i++) g_buf[i] = pat(at[k] + i * 4);
        if (!mem_wr(at[k], g_buf, 8192)) return 0;
    }
    for (k = 0; k < 7; k++) {
        DWORD b = 0;
        if (!mem_rd(at[k], g_buf, 8192)) return 0;
        for (i = 0; i < 2048; i++)
            if (g_buf[i] != pat(at[k] + i * 4)) {
                if (b++ < 3) chd_log("  %lx: wrote %08lx read %08lx", at[k] + i * 4, pat(at[k] + i * 4), g_buf[i]);
            }
        chd_log("memory at %07lx: %lu of 2048 words wrong", at[k], b);
        bad += b;
    }
    return bad == 0;
}

/* status only: the registers holding keys are not read */
static void security(const char *when)
{
    int t = g_trace; g_trace = 0;
    chd_log("security %s: scrub %lx, otp ecc done %lx fault %lx fail %lx, sharf rev %lx status %lx error %lx", when,
            reg(0x000F601C), reg(0x000F6030), reg(0x000F6034), reg(0x000F6038),
            reg(0x000F4000), reg(0x000F4004), reg(0x000F4094));
    chd_log("  product %lx, straps %lx %lx, clocks %lx, pll lock %lx, status bits %lx", reg(0x00404000),
            reg(0x0040401C), reg(0x00404020), reg(BCHP_CLK_PM_CTRL), reg(0x00070200), reg(0x000F2018));
    g_trace = t;
}

static int firmware(void)
{
    HANDLE f = CreateFileA("C:\\CHD\\BCM70015.FW", GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    DWORD n = 0, t = GetTickCount();
    if (f == INVALID_HANDLE_VALUE) { chd_log("no firmware file"); return 0; }
    ReadFile(f, g_buf, sizeof g_buf, &n, 0);
    CloseHandle(f);
    chd_log("firmware file: %lu bytes", n);
    if (n != 864276) return 0;
    security("before");
    if (crystalhd_flea_download_fw(&g_hw, (uint8_t *)g_buf, n) != BC_STS_SUCCESS) {
        security("after"); chd_log("firmware NOT running"); return 0;
    }
    chd_log("firmware running after %lu ms", GetTickCount() - t);
    memset(cmd, 0, sizeof cmd);
    cmd[0] = 0x73763001; cmd[2] = 64; cmd[3] = 200000000; cmd[4] = 38400;
    cmd[5] = 3; cmd[6] = 1; cmd[8] = 2; cmd[9] = 1;
    if (!fw_cmd("INIT", cmd, rsp)) return 0;
    memset(cmd, 0, sizeof cmd);
    cmd[0] = 0x73763004;
    if (!fw_cmd("GET_VERSION", cmd, rsp)) return 0;
    chd_log("firmware version: stream %lx decoder %lx chip %lx", rsp[3], rsp[4], rsp[5]);
    return 1;
}

void __stdcall start(void)
{
    char *a = GetCommandLineA();
    int stage = 0, ok = 0;
    for (; *a; a++) {
        if (a[0] == ' ' && a[1] == 'i' && a[2] == 'n') stage = -1;
        if (a[0] == ' ' && a[1] == 'r' && a[2] == 'a') stage = 1;
        if (a[0] == ' ' && a[1] == 'f' && a[2] == 'w') stage = 2;
    }
    g_trace = 1;
    if (chd_open("\\\\.\\C:\\CHD\\W98CHD.VXD", "C:\\CHD\\CHDTEST.TXT")) {
        chd_log("stage %d", stage);
        chd_log("id register %08lx", reg(0x00500000));
        chd_log("reset %08lx", reg(BCHP_MISC3_RESET_CTRL));
        chd_log("interrupt status %08lx", reg(BCHP_INTR_INTR_STATUS));
        ok = reg(0x00500000) == 0x161514E4;
        if (ok && stage) {
            crystalhd_flea_start_device(&g_hw);
            chd_log("started; clocks %08lx, temperature %08lx, interrupts %08lx", reg(BCHP_CLK_PM_CTRL),
                    reg(BCHP_CLK_TEMP_MON_STATUS), reg(BCHP_INTR_INTR_STATUS));
            {
                DWORD pll = reg(BCHP_DDR23_PHY_CONTROL_REGS_PLL_STATUS);
                DWORD ctl = reg(BCHP_DDR23_CTL_REGS_0_CTL_STATUS);
                chd_log("memory: pll status %08lx, controller status %08lx, driver errors %d", pll, ctl, g_io_errors);
                ok = !g_io_errors && (pll & 1) && pll != 0xFFFFFFFF;
            }
            if (!ok) chd_log("memory controller NOT ready: memory is not touched");
            if (ok && stage == 1) ok = ram_test();
            if (ok && stage == 2) {
                int k;
                g_trace = 0;
                ok = firmware();
                for (k = 2; !ok && !g_io_errors && k <= 6; k++) {
                    chd_log("---- attempt %d: reset and start again, no shutdown", k);
                    Sleep(200);
                    crystalhd_flea_start_device(&g_hw);
                    if (!(reg(BCHP_DDR23_PHY_CONTROL_REGS_PLL_STATUS) & 1)) break;
                    ok = firmware();
                }
            }
            chd_log("stopping");
            crystalhd_flea_stop_device(&g_hw);
        }
        if (g_io_errors) ok = 0;
        chd_log(ok ? "RESULT: PASS" : "RESULT: FAIL");
    }
    chd_close();
    ExitProcess(ok ? 0 : 1);
}
