/* SPDX-License-Identifier: GPL-2.0-only
 * media.h - opens MP4, MOV and MKV files with FFmpeg: H.264 comes out as it is
 * in the file, sound comes out decoded to 16-bit stereo or mono. */
#ifndef MEDIA_H
#define MEDIA_H
#include <stdint.h>

#define MEDIA_NOTIME INT64_MIN
#define MEDIA_PCM_MAX 65536                /* samples of all channels one packet may decode to */

typedef struct MEDIA MEDIA;
typedef struct {
    int has_video, has_audio;
    int w, h, nal_len;                  /* nal_len 0: start codes, else bytes of the length field */
    int64_t frame, duration;            /* all times are in 100 ns */
    const uint8_t *extra;               /* parameter sets, each behind a 16-bit length (nal_len != 0) */
    int extra_len;
    int rate, channels;                 /* of the sound that comes out */
    const char *video_name, *audio_name;
} MEDIA_INFO;

typedef struct { int kind, key, size; int64_t time; const uint8_t *data; void *keep; } MEDIA_PACKET;
enum { MEDIA_END, MEDIA_VIDEO, MEDIA_AUDIO };

MEDIA *mf_open(void *file, int (*read)(void *, uint8_t *, int), int64_t (*seek)(void *, int64_t, int), MEDIA_INFO *info);
void mf_close(MEDIA *m);
int mf_read(MEDIA *m, MEDIA_PACKET *p);         /* MEDIA_*; the packet must go to mf_free */
void mf_free(MEDIA_PACKET *p);
int mf_seek(MEDIA *m, int64_t time);            /* to the key picture at or before that time */
/* Sound. Only one thread may call these two. Returns samples per channel, 0 for none. */
int mf_decode(MEDIA *m, const MEDIA_PACKET *p, int16_t *out);
void mf_audio_reset(MEDIA *m);
#endif
