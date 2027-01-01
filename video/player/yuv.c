/* SPDX-License-Identifier: GPL-2.0-only
 * yuv.c - colour conversion with MMX, four points at a time */
#pragma GCC target("mmx")
#include <mmintrin.h>
#include "yuv.h"

void yuy2_rgb32(unsigned long *d, const unsigned char *s, int w, int hd)
{
    /* factors x 8192; the values are shifted left by 3, pmulhw divides by 65536 */
    const __m64 low = _mm_set1_pi16(0xFF), evens = _mm_set1_pi32(0xFFFF);
    const __m64 k16 = _mm_set1_pi16(16), k128 = _mm_set1_pi16(128), half = _mm_set1_pi16(4), zero = _mm_setzero_si64();
    const __m64 cy = _mm_set1_pi16(9539);
    const __m64 crv = _mm_set1_pi16(hd ? 14686 : 13074), cgu = _mm_set1_pi16(hd ? 1747 : 3211);
    const __m64 cgv = _mm_set1_pi16(hd ? 4366 : 6660), cbu = _mm_set1_pi16(hd ? 17305 : 16531);
    for (; w > 0; w -= 4, s += 8, d += 4) {
        __m64 p = *(const __m64 *)s, y, c, u, v, r, g, b, t;
        y = _mm_sub_pi16(_mm_and_si64(p, low), k16);
        y = _mm_mulhi_pi16(_mm_add_pi16(_mm_slli_pi16(y, 3), half), cy);
        c = _mm_slli_pi16(_mm_sub_pi16(_mm_srli_pi16(p, 8), k128), 3);
        u = _mm_and_si64(c, evens); u = _mm_or_si64(u, _mm_slli_pi32(u, 16));
        v = _mm_andnot_si64(evens, c); v = _mm_or_si64(v, _mm_srli_pi32(v, 16));
        r = _mm_add_pi16(y, _mm_mulhi_pi16(v, crv));
        g = _mm_sub_pi16(_mm_sub_pi16(y, _mm_mulhi_pi16(u, cgu)), _mm_mulhi_pi16(v, cgv));
        b = _mm_add_pi16(y, _mm_mulhi_pi16(u, cbu));
        r = _mm_packs_pu16(r, r); g = _mm_packs_pu16(g, g); b = _mm_packs_pu16(b, b);
        t = _mm_unpacklo_pi8(b, g); r = _mm_unpacklo_pi8(r, zero);
        ((__m64 *)d)[0] = _mm_unpacklo_pi16(t, r);
        ((__m64 *)d)[1] = _mm_unpackhi_pi16(t, r);
    }
}

void yuv_done(void) { _mm_empty(); }
