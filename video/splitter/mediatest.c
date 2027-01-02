/* SPDX-License-Identifier: GPL-2.0-only
 * mediatest file out.264 out.pcm [seek ms] - writes what media.c gives, for tests/run.py and for comparing with ffmpeg */
#include <stdio.h>
#include <stdlib.h>
#include "media.h"
static int rd(void *f, uint8_t *b, int n) { int k = (int)fread(b, 1, n, f); return k ? k : -('E' | 'O' << 8 | 'F' << 16 | ' ' << 24); }
static int64_t sk(void *f, int64_t o, int w)
{
    if (w == 0x10000) { int64_t a = ftello(f), n; fseeko(f, 0, SEEK_END); n = ftello(f); fseeko(f, a, SEEK_SET); return n; }
    return fseeko(f, o, w) ? -1 : ftello(f);
}
static int16_t pcm[MEDIA_PCM_MAX];
static void nals(FILE *o, const uint8_t *p, int n, int len)
{
    if (!len) fwrite(p, 1, n, o);           /* has start codes already */
    while (len && n > len) {
        unsigned k = 0;
        int i;
        for (i = 0; i < len; i++) k = k << 8 | p[i];
        if (k > (unsigned)(n - len)) return;        /* a damaged file */
        fwrite("\0\0\0\1", 1, 4, o); fwrite(p + len, 1, k, o);
        p += len + k; n -= len + k;
    }
}
int main(int c, char **a)
{
    FILE *f = fopen(a[1], "rb"), *v = fopen(a[2], "wb"), *s = fopen(a[3], "wb");
    MEDIA_INFO i; MEDIA_PACKET p; MEDIA *m = mf_open(f, rd, sk, &i);
    int nv = 0, na = 0, samples = 0, k; int64_t v0 = 0, vmax = 0, a0 = 0;
    if (!m) { printf("cannot open (video %s, sound %s)\n", i.video_name ? i.video_name : "-", i.audio_name ? i.audio_name : "-"); return 1; }
    printf("%dx%d nal %d extra %d frame %.2f ms, %s %d Hz %d ch, %.2f s: ", i.w, i.h, i.nal_len, i.extra_len, i.frame / 1e4,
        i.audio_name ? i.audio_name : "no sound", i.rate, i.channels, i.duration / 1e7);
    if (c > 4 && !mf_seek(m, atoi(a[4]) * 10000LL)) printf("SEEK FAILED ");
    nals(v, i.extra, i.extra_len, 2);
    while ((k = mf_read(m, &p))) {
        if (k == MEDIA_VIDEO) { if (!nv++) v0 = p.time; if (p.time > vmax) vmax = p.time; nals(v, p.data, p.size, i.nal_len); }
        else { int n = mf_decode(m, &p, pcm); if (!na++) a0 = p.time; samples += n; fwrite(pcm, 2 * i.channels, n, s); }
        mf_free(&p);
    }
    printf("%d pictures %.3f..%.3f s, %d sound packets from %.3f s, %d samples\n", nv, v0 / 1e7, vmax / 1e7, na, a0 / 1e7, samples);
    mf_close(m);
    return 0;
}
