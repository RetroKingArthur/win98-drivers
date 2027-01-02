/* SPDX-License-Identifier: GPL-2.0-only
 * media.c - see media.h. No Windows calls, so it can be tested anywhere. */
#include <string.h>
#include <math.h>
#include "libavformat/avformat.h"
#include "libavcodec/avcodec.h"
#include "libavutil/channel_layout.h"
#include "media.h"

#define IO_SIZE 65536
static const AVRational UNITS = { 1, 10000000 };

struct MEDIA {
    AVFormatContext *f;
    AVIOContext *io;
    AVCodecContext *a;
    AVFrame *frame;
    int vi, ai, channels;
    int64_t start;                              /* the file's first time, in 100 ns */
    uint8_t extra[4096];
};

/* avcC -> the parameter sets with 16-bit lengths; returns their total size */
static int read_avcc(const uint8_t *p, int n, uint8_t *out, int max, int *nal_len)
{
    int at = 5, k = 0, pass;
    if (n < 7 || p[0] != 1) return 0;
    *nal_len = (p[4] & 3) + 1;
    for (pass = 0; pass < 2; pass++) {
        int count;
        if (at >= n) return 0;
        count = p[at++] & (pass ? 255 : 31);
        while (count--) {
            int len;
            if (at + 2 > n) return 0;
            len = (p[at] << 8 | p[at + 1]) + 2;
            if (at + len > n || k + len > max) return 0;
            memcpy(out + k, p + at, len);
            k += len; at += len;
        }
    }
    return k;
}

static void open_audio(MEDIA *m, MEDIA_INFO *info)
{
    const AVCodec *c;
    AVStream *s;
    int i;
    for (i = 0; i < (int)m->f->nb_streams; i++) {
        s = m->f->streams[i];
        if (s->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
        if (!info->audio_name) info->audio_name = avcodec_get_name(s->codecpar->codec_id);
        c = avcodec_find_decoder(s->codecpar->codec_id);
        if (!c || !(m->a = avcodec_alloc_context3(c))) continue;
        if (avcodec_parameters_to_context(m->a, s->codecpar) >= 0 && avcodec_open2(m->a, c, 0) >= 0 &&
            m->a->sample_rate >= 4000 && m->a->sample_rate <= 192000 && m->a->channels > 0) {
            m->ai = i;
            m->channels = m->a->channels == 1 ? 1 : 2;
            info->audio_name = c->name;
            info->has_audio = 1; info->rate = m->a->sample_rate; info->channels = m->channels;
            return;
        }
        avcodec_free_context(&m->a);
    }
}

MEDIA *mf_open(void *file, int (*rd)(void *, uint8_t *, int), int64_t (*sk)(void *, int64_t, int), MEDIA_INFO *info)
{
    MEDIA *m = av_mallocz(sizeof *m);
    uint8_t *b = av_malloc(IO_SIZE);
    AVStream *v;
    AVRational r;
    int i;
    memset(info, 0, sizeof *info);
    if (!m || !b) goto bad;
    m->vi = m->ai = -1;
    m->io = avio_alloc_context(b, IO_SIZE, 0, file, rd, 0, sk);
    if (!m->io) goto bad;
    b = 0;                                      /* belongs to m->io now */
    m->f = avformat_alloc_context();
    if (!m->f) goto bad;
    m->f->pb = m->io;
    if (avformat_open_input(&m->f, "", 0, 0) < 0) goto bad;     /* frees m->f if it fails */
    m->f->probesize = 2000000;
    if (avformat_find_stream_info(m->f, 0) < 0) goto bad;
    for (i = 0; i < (int)m->f->nb_streams && m->vi < 0; i++) {
        AVCodecParameters *c = m->f->streams[i]->codecpar;
        if (c->codec_type != AVMEDIA_TYPE_VIDEO || m->f->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC) continue;
        if (!info->video_name) info->video_name = avcodec_get_name(c->codec_id);
        if (c->codec_id == AV_CODEC_ID_H264) m->vi = i;
    }
    if (m->vi >= 0) {
        v = m->f->streams[m->vi];
        info->has_video = 1;
        info->w = v->codecpar->width; info->h = v->codecpar->height;
        r = v->avg_frame_rate.num ? v->avg_frame_rate : v->r_frame_rate;
        info->frame = r.num ? av_rescale(10000000, r.den, r.num) : 400000;
        info->extra_len = read_avcc(v->codecpar->extradata, v->codecpar->extradata_size, m->extra, sizeof m->extra, &info->nal_len);
        info->extra = m->extra;
    }
    open_audio(m, info);
    if (m->vi < 0 && m->ai < 0) goto bad;
    for (i = 0; i < (int)m->f->nb_streams; i++)
        if (i != m->vi && i != m->ai) m->f->streams[i]->discard = AVDISCARD_ALL;
    m->start = m->f->start_time == AV_NOPTS_VALUE ? 0 : m->f->start_time * 10;
    info->duration = m->f->duration == AV_NOPTS_VALUE ? 0 : m->f->duration * 10;
    m->frame = av_frame_alloc();
    if (m->frame) return m;
bad:
    av_free(b);
    if (m) mf_close(m);
    return 0;
}

void mf_close(MEDIA *m)
{
    av_frame_free(&m->frame);
    avcodec_free_context(&m->a);
    avformat_close_input(&m->f);
    if (m->io) { av_freep(&m->io->buffer); avio_context_free(&m->io); }
    av_free(m);
}

int mf_read(MEDIA *m, MEDIA_PACKET *p)
{
    AVPacket *k = av_packet_alloc();
    memset(p, 0, sizeof *p);
    if (!k) return MEDIA_END;
    while (av_read_frame(m->f, k) >= 0) {
        if (k->stream_index == m->vi || k->stream_index == m->ai) {
            int64_t t = k->pts != AV_NOPTS_VALUE ? k->pts : k->dts;
            p->kind = k->stream_index == m->vi ? MEDIA_VIDEO : MEDIA_AUDIO;
            p->time = t == AV_NOPTS_VALUE ? MEDIA_NOTIME
                : av_rescale_q(t, m->f->streams[k->stream_index]->time_base, UNITS) - m->start;
            p->key = !!(k->flags & AV_PKT_FLAG_KEY);
            p->data = k->data; p->size = k->size; p->keep = k;
            return p->kind;
        }
        av_packet_unref(k);
    }
    av_packet_free(&k);
    return p->kind = MEDIA_END;
}

void mf_free(MEDIA_PACKET *p)
{
    AVPacket *k = p->keep;
    av_packet_free(&k);
    p->keep = 0;
}

int mf_seek(MEDIA *m, int64_t time)
{
    int s = m->vi >= 0 ? m->vi : m->ai;
    int64_t t = av_rescale_q(time + m->start, UNITS, m->f->streams[s]->time_base);
    return av_seek_frame(m->f, s, t, AVSEEK_FLAG_BACKWARD) >= 0;
}

void mf_audio_reset(MEDIA *m) { if (m->a) avcodec_flush_buffers(m->a); }

static float sample(const AVFrame *f, int ch, int i)
{
    int planar = av_sample_fmt_is_planar(f->format), at = planar ? i : i * f->channels + ch;
    const uint8_t *p = f->extended_data[planar ? ch : 0];
    switch (av_get_packed_sample_fmt(f->format)) {
    case AV_SAMPLE_FMT_FLT: return ((const float *)p)[at];
    case AV_SAMPLE_FMT_S16: return ((const int16_t *)p)[at] / 32768.0f;
    case AV_SAMPLE_FMT_S32: return ((const int32_t *)p)[at] / 2147483648.0f;
    case AV_SAMPLE_FMT_U8: return (p[at] - 128) / 128.0f;
    default: return 0;
    }
}

/* each channel's share of left and right; the total is kept at 1 so that loud parts do not clip */
static void mix(const AVFrame *f, float l[], float r[])
{
    uint64_t lay = f->channel_layout ? f->channel_layout : av_get_default_channel_layout(f->channels);
    float sl = 0, sr = 0;
    int i;
    for (i = 0; i < f->channels; i++) {
        uint64_t c = av_channel_layout_extract_channel(lay, i);
        l[i] = r[i] = 0;
        if (c & (AV_CH_FRONT_LEFT | AV_CH_FRONT_LEFT_OF_CENTER)) l[i] = 1;
        else if (c & (AV_CH_FRONT_RIGHT | AV_CH_FRONT_RIGHT_OF_CENTER)) r[i] = 1;
        else if (c & (AV_CH_BACK_LEFT | AV_CH_SIDE_LEFT)) l[i] = 0.7071f;
        else if (c & (AV_CH_BACK_RIGHT | AV_CH_SIDE_RIGHT)) r[i] = 0.7071f;
        else if (c & (AV_CH_FRONT_CENTER | AV_CH_BACK_CENTER)) l[i] = r[i] = 0.7071f;
        sl += l[i]; sr += r[i];
    }
    if (sr > sl) sl = sr;
    if (sl > 1) for (i = 0; i < f->channels; i++) { l[i] /= sl; r[i] /= sl; }
}

static int16_t clip16(float x)
{
    x *= 32768.0f;
    return x >= 32767.0f ? 32767 : x <= -32768.0f ? -32768 : (int16_t)lrintf(x);
}

int mf_decode(MEDIA *m, const MEDIA_PACKET *p, int16_t *out)
{
    AVFrame *f = m->frame;
    int n = 0, i, c;
    if (avcodec_send_packet(m->a, p->keep) < 0) return 0;       /* a damaged packet: go on with the next */
    while (avcodec_receive_frame(m->a, f) >= 0) {
        if (f->channels < 1 || f->channels > 16 || f->sample_rate != m->a->sample_rate ||
            (n + f->nb_samples) * m->channels > MEDIA_PCM_MAX) continue;
        if (f->channels <= 2 || m->channels == 1) {
            for (i = 0; i < f->nb_samples; i++)
                for (c = 0; c < m->channels; c++)
                    *out++ = clip16(sample(f, c < f->channels ? c : 0, i));
        } else {
            float l[16], r[16];
            mix(f, l, r);
            for (i = 0; i < f->nb_samples; i++) {
                float a = 0, b = 0;
                for (c = 0; c < f->channels; c++) { float x = sample(f, c, i); a += x * l[c]; b += x * r[c]; }
                *out++ = clip16(a); *out++ = clip16(b);
            }
        }
        n += f->nb_samples;
    }
    return n;
}
