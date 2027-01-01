/* SPDX-License-Identifier: GPL-2.0-only
 * What the files taken from the Linux driver need of it, on Win32. */
#ifndef CHD_SHIM_H
#define CHD_SHIM_H
#include <stdint.h>
#include <stdbool.h>
#define BC_BIT(_x) (1 << (_x))
#include "FleaDefs.h"
#include "DriverFwShare.h"

/* bit-field helpers, from include/link/bcm_70012_regs.h of the Linux driver */
#define BRCM_ALIGN(c, r, f)   c##_##r##_##f##_ALIGN
#define BRCM_BITS(c, r, f)    c##_##r##_##f##_BITS
#define BRCM_MASK(c, r, f)    c##_##r##_##f##_MASK
#define BRCM_MASK(c, r, f)    c##_##r##_##f##_MASK
#define BRCM_SHIFT(c, r, f)   c##_##r##_##f##_SHIFT
#define BRCM_SHIFT(c, r, f)   c##_##r##_##f##_SHIFT
#define BRCM_SHIFT(c, r, f)   c##_##r##_##f##_SHIFT



#define GET_FIELD(m, c, r, f) \
	((((m) & BRCM_MASK(c, r, f)) >> BRCM_SHIFT(c, r, f)) << BRCM_ALIGN(c, r, f))

#define SET_FIELD(m, c, r, f, d) \
	((m) = (((m) & ~BRCM_MASK(c, r, f)) | ((((d) >> BRCM_ALIGN(c, r, f)) << \
	 BRCM_SHIFT(c, r, f)) & BRCM_MASK(c, r, f))) \
	)



typedef enum { BC_STS_SUCCESS = 0, BC_STS_INV_ARG = 1, BC_STS_BUSY = 2,
               BC_STS_ERROR = 0x10, BC_STS_TIMEOUT = 0x11, BC_STS_FW_CMD_ERR = 0x12 } BC_STATUS;
struct crystalhd_adp { int unused; };
struct crystalhd_hw {
    struct crystalhd_adp *adp;
    uint32_t (*pfnReadDevRegister)(struct crystalhd_adp *, uint32_t);
    void (*pfnWriteDevRegister)(struct crystalhd_adp *, uint32_t, uint32_t);
    BC_STATUS (*pfnDevDRAMRead)(struct crystalhd_hw *, uint32_t, uint32_t, uint32_t *);
    BC_STATUS (*pfnDevDRAMWrite)(struct crystalhd_hw *, uint32_t, uint32_t, uint32_t *);
    uint32_t fwcmdPostAddr, fwcmdPostMbox, fwcmdRespMbox;
    uint32_t FleaRxPicDelAddr, FleaFLLUpdateAddr, TemperatureRegVal;
};
#define MAX_VALID_POLL_CNT 1000
void chd_log(const char *fmt, ...);
__declspec(dllimport) void __stdcall Sleep(unsigned long ms);
#define printk chd_log
#define dev_dbg(d, ...) chd_log(__VA_ARGS__)
#define dev_err(d, ...) chd_log(__VA_ARGS__)
#define dev_info(d, ...) chd_log(__VA_ARGS__)
#define msleep_interruptible(n) Sleep(n)
#define cpu_to_be32(x) __builtin_bswap32(x)

bool crystalhd_flea_start_device(struct crystalhd_hw *hw);
bool crystalhd_flea_stop_device(struct crystalhd_hw *hw);
BC_STATUS crystalhd_flea_download_fw(struct crystalhd_hw *hw, uint8_t *pBuffer, uint32_t buffSz);
#endif
