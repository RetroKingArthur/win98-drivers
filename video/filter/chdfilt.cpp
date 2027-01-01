/* SPDX-License-Identifier: GPL-2.0-only
 * chdfilt.cpp - W98CHD.AX, a DirectShow filter: H.264 in, pictures out, decoded
 * by the BCM70015. With it Media Player and other DirectShow programs use the chip.
 * No C runtime and no DirectShow base classes. */
// {47221482-3833-4137-A007-7AEBF057A823}
#define CHD_CLSID "{47221482-3833-4137-A007-7AEBF057A823}"
static const struct { unsigned long a; unsigned short b, c; unsigned char d[8]; } g_clsid =
    { 0x47221482, 0x3833, 0x4137, { 0xA0, 0x07, 0x7A, 0xEB, 0xF0, 0x57, 0xA8, 0x23 } };
#include <windows.h>
#define NO_DSHOW_STRSAFE        /* older headers forbid wsprintfA without it */
#include <dshow.h>
#include <dvdmedia.h>
extern "C" {
#include "chdvid.h"
void chd_log(const char *fmt, ...);
}
#include "yuv.h"

#define CLSID_CHD (*(const GUID *)&g_clsid)
#define NAME      L"Crystal HD H.264 Decoder"
#define MAX_W     1920
#define MAX_H     1088

static HINSTANCE g_inst;
static LONG g_objects;
static LONG g_chip;                             /* one filter at a time has the chip */

void *operator new(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
void operator delete(void *p) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
void operator delete(void *p, size_t) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
extern "C" void __cxa_pure_virtual(void) { ExitProcess(99); }

/* ---- media types */

static void mt_free(AM_MEDIA_TYPE *m)
{
    if (m->pbFormat) CoTaskMemFree(m->pbFormat);
    if (m->pUnk) m->pUnk->Release();
    memset(m, 0, sizeof *m);
}

static HRESULT mt_copy(AM_MEDIA_TYPE *d, const AM_MEDIA_TYPE *s)
{
    *d = *s;
    d->pUnk = 0;
    if (s->cbFormat && s->pbFormat) {
        d->pbFormat = (BYTE *)CoTaskMemAlloc(s->cbFormat);
        if (!d->pbFormat) { memset(d, 0, sizeof *d); return E_OUTOFMEMORY; }
        memcpy(d->pbFormat, s->pbFormat, s->cbFormat);
    } else {
        d->pbFormat = 0; d->cbFormat = 0;
    }
    return S_OK;
}

struct Video { int w, h; REFERENCE_TIME frame; const BYTE *extra; DWORD extra_len; int nal_len; };

static BITMAPINFOHEADER *mt_bmi(const AM_MEDIA_TYPE *m)
{
    if (!m->pbFormat) return 0;
    if (m->formattype == FORMAT_VideoInfo && m->cbFormat >= sizeof(VIDEOINFOHEADER))
        return &((VIDEOINFOHEADER *)m->pbFormat)->bmiHeader;
    if ((m->formattype == FORMAT_VideoInfo2 || m->formattype == FORMAT_MPEG2_VIDEO) && m->cbFormat >= sizeof(VIDEOINFOHEADER2))
        return &((VIDEOINFOHEADER2 *)m->pbFormat)->bmiHeader;
    return 0;
}

static int read_input(const AM_MEDIA_TYPE *m, Video *v)
{
    static const char codes[] = "H264h264X264x264AVC1avc1DAVCdavcVSSH";
    const BITMAPINFOHEADER *b = mt_bmi(m);
    GUID g = MEDIASUBTYPE_YUY2;                 /* a FOURCC type differs only in the first field */
    int i, ok = 0;
    if (m->majortype != MEDIATYPE_Video || !b) return 0;
    for (i = 0; codes[i]; i += 4) {
        g.Data1 = *(const DWORD *)(codes + i);
        if (m->subtype == g) ok = 1;
    }
    v->w = b->biWidth; v->h = b->biHeight < 0 ? -b->biHeight : b->biHeight;
    if (!ok || v->w < 48 || v->h < 48 || v->w > MAX_W || v->h > MAX_H) return 0;
    v->frame = ((VIDEOINFOHEADER *)m->pbFormat)->AvgTimePerFrame;       /* same place in both */
    if (v->frame < 50000 || v->frame > 10000000) v->frame = 400000;
    v->extra = 0; v->extra_len = 0; v->nal_len = 0;
    if (m->formattype == FORMAT_MPEG2_VIDEO) {
        const MPEG2VIDEOINFO *p = (const MPEG2VIDEOINFO *)m->pbFormat;
        DWORD head = (DWORD)((const BYTE *)p->dwSequenceHeader - (const BYTE *)p);
        if (m->cbFormat >= head && p->cbSequenceHeader <= m->cbFormat - head) {
            v->extra = (const BYTE *)p->dwSequenceHeader; v->extra_len = p->cbSequenceHeader;
            if (p->dwFlags >= 1 && p->dwFlags <= 4) v->nal_len = p->dwFlags;
        }
    }
    return 1;
}

/* ---- the filter */

enum { OUT_YUY2, OUT_RGB32, OUT_RGB565, OUT_TYPES };

struct Filter;

struct Pin : IPin {
    Filter *f;
    IPin *peer;
    AM_MEDIA_TYPE mt;
    int out;
    STDMETHODIMP_(ULONG) AddRef();
    STDMETHODIMP_(ULONG) Release();
    STDMETHODIMP QueryInterface(REFIID, void **);
    STDMETHODIMP Connect(IPin *, const AM_MEDIA_TYPE *);
    STDMETHODIMP ReceiveConnection(IPin *, const AM_MEDIA_TYPE *);
    STDMETHODIMP Disconnect();
    STDMETHODIMP ConnectedTo(IPin **);
    STDMETHODIMP ConnectionMediaType(AM_MEDIA_TYPE *);
    STDMETHODIMP QueryPinInfo(PIN_INFO *);
    STDMETHODIMP QueryDirection(PIN_DIRECTION *);
    STDMETHODIMP QueryId(LPWSTR *);
    STDMETHODIMP QueryAccept(const AM_MEDIA_TYPE *);
    STDMETHODIMP EnumMediaTypes(IEnumMediaTypes **);
    STDMETHODIMP QueryInternalConnections(IPin **, ULONG *) { return E_NOTIMPL; }
    STDMETHODIMP EndOfStream();
    STDMETHODIMP BeginFlush();
    STDMETHODIMP EndFlush();
    STDMETHODIMP NewSegment(REFERENCE_TIME, REFERENCE_TIME, double);
};

struct Mem : IMemInputPin {
    Filter *f;
    IMemAllocator *alloc;
    STDMETHODIMP_(ULONG) AddRef();
    STDMETHODIMP_(ULONG) Release();
    STDMETHODIMP QueryInterface(REFIID, void **);
    STDMETHODIMP GetAllocator(IMemAllocator **);
    STDMETHODIMP NotifyAllocator(IMemAllocator *, WINBOOL);
    STDMETHODIMP GetAllocatorRequirements(ALLOCATOR_PROPERTIES *) { return E_NOTIMPL; }
    STDMETHODIMP Receive(IMediaSample *);
    STDMETHODIMP ReceiveMultiple(IMediaSample **, LONG, LONG *);
    STDMETHODIMP ReceiveCanBlock() { return S_OK; }
};

#define PENDING 64

struct Filter : IBaseFilter {
    LONG refs;
    CRITICAL_SECTION state_cs, data_cs;         /* data_cs: whoever talks to the chip */
    Pin in, out;
    Mem mem;
    FILTER_STATE state;
    REFERENCE_TIME start;
    IReferenceClock *clock;
    IFilterGraph *graph;
    WCHAR name[128];
    IUnknown *seek;                             /* passes position calls upstream */
    IMemInputPin *next;                         /* the renderer's input and the buffers for it */
    IMemAllocator *next_alloc;
    Video v;
    int kind;                                   /* OUT_* */
    volatile LONG flushing, stopping;
    int opened, stale, headers;                 /* stale: the decoder holds data from before a jump */
    HRESULT down;                               /* what the renderer said last */
    REFERENCE_TIME pend[PENDING], last;
    int pends;
    BYTE *data, *pic;                           /* H.264 being put together; the picture from the chip */
    DWORD data_max;
    DWORD shown, late;

    Filter();
    ~Filter();
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs) , (ULONG)refs; }
    STDMETHODIMP_(ULONG) Release();
    STDMETHODIMP QueryInterface(REFIID, void **);
    STDMETHODIMP GetClassID(CLSID *c) { *c = CLSID_CHD; return S_OK; }
    STDMETHODIMP Stop();
    STDMETHODIMP Pause();
    STDMETHODIMP Run(REFERENCE_TIME);
    STDMETHODIMP GetState(DWORD, FILTER_STATE *);
    STDMETHODIMP SetSyncSource(IReferenceClock *);
    STDMETHODIMP GetSyncSource(IReferenceClock **);
    STDMETHODIMP EnumPins(IEnumPins **);
    STDMETHODIMP FindPin(LPCWSTR, IPin **);
    STDMETHODIMP QueryFilterInfo(FILTER_INFO *);
    STDMETHODIMP JoinFilterGraph(IFilterGraph *, LPCWSTR);
    STDMETHODIMP QueryVendorInfo(LPWSTR *) { return E_NOTIMPL; }

    HRESULT out_type(int kind, AM_MEDIA_TYPE *m);
    int accepts_out(const AM_MEDIA_TYPE *m, int *kind);
    HRESULT connect_out(IPin *to, const AM_MEDIA_TYPE *m);
    int open_chip();
    int grow(DWORD n);
    DWORD add_nals(DWORD at, const BYTE *p, DWORD n, int len);
    HRESULT push(const BYTE *p, DWORD n);
    HRESULT pictures();
    HRESULT deliver(const VID_PIC *pic);
    HRESULT receive(IMediaSample *s);
    void finish();
};

struct EnumPinsImpl : IEnumPins {
    LONG refs; Filter *f; int at;
    EnumPinsImpl(Filter *x, int a) { refs = 1; f = x; at = a; f->AddRef(); }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs), (ULONG)refs; }
    STDMETHODIMP_(ULONG) Release() { if (!InterlockedDecrement(&refs)) { f->Release(); delete this; return 0; } return 1; }
    STDMETHODIMP QueryInterface(REFIID i, void **p)
    { if (i == IID_IUnknown || i == IID_IEnumPins) { *p = this; AddRef(); return S_OK; } *p = 0; return E_NOINTERFACE; }
    STDMETHODIMP Next(ULONG n, IPin **p, ULONG *got)
    {
        ULONG k = 0;
        while (k < n && at < 2) { p[k] = at ? &f->out : &f->in; p[k]->AddRef(); k++; at++; }
        if (got) *got = k;
        return k == n ? S_OK : S_FALSE;
    }
    STDMETHODIMP Skip(ULONG n) { at += n; return at <= 2 ? S_OK : S_FALSE; }
    STDMETHODIMP Reset() { at = 0; return S_OK; }
    STDMETHODIMP Clone(IEnumPins **p) { *p = new EnumPinsImpl(f, at); return S_OK; }
};

struct EnumTypes : IEnumMediaTypes {
    LONG refs; Pin *pin; int at;
    EnumTypes(Pin *x, int a) { refs = 1; pin = x; at = a; pin->AddRef(); }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs), (ULONG)refs; }
    STDMETHODIMP_(ULONG) Release() { if (!InterlockedDecrement(&refs)) { pin->Release(); delete this; return 0; } return 1; }
    STDMETHODIMP QueryInterface(REFIID i, void **p)
    { if (i == IID_IUnknown || i == IID_IEnumMediaTypes) { *p = this; AddRef(); return S_OK; } *p = 0; return E_NOINTERFACE; }
    STDMETHODIMP Next(ULONG n, AM_MEDIA_TYPE **p, ULONG *got)
    {
        ULONG k = 0;
        while (k < n && pin->out && pin->f->in.peer && at < OUT_TYPES) {
            p[k] = (AM_MEDIA_TYPE *)CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE));
            if (!p[k] || pin->f->out_type(at, p[k]) != S_OK) break;
            k++; at++;
        }
        if (got) *got = k;
        return k == n ? S_OK : S_FALSE;
    }
    STDMETHODIMP Skip(ULONG n) { at += n; return at <= OUT_TYPES ? S_OK : S_FALSE; }
    STDMETHODIMP Reset() { at = 0; return S_OK; }
    STDMETHODIMP Clone(IEnumMediaTypes **p) { *p = new EnumTypes(pin, at); return S_OK; }
};

Filter::Filter()
{
    refs = 1;
    InitializeCriticalSection(&state_cs);
    InitializeCriticalSection(&data_cs);
    in.f = out.f = mem.f = this;
    out.out = 1;
    state = State_Stopped;
    InterlockedIncrement(&g_objects);
}

Filter::~Filter()
{
    in.Disconnect(); out.Disconnect();
    if (seek) { refs = 1000; seek->Release(); }
    if (mem.alloc) mem.alloc->Release();
    if (clock) clock->Release();
    if (data) VirtualFree(data, 0, MEM_RELEASE);
    if (pic) VirtualFree(pic, 0, MEM_RELEASE);
    DeleteCriticalSection(&state_cs);
    DeleteCriticalSection(&data_cs);
    InterlockedDecrement(&g_objects);
}

ULONG Filter::Release()
{
    LONG n = InterlockedDecrement(&refs);       /* on Windows 95/98 only the sign and zero are certain */
    if (!n) { refs = 1000; delete this; return 0; }
    return (ULONG)refs;
}

HRESULT Filter::QueryInterface(REFIID i, void **p)
{
    if (i == IID_IUnknown || i == IID_IPersist || i == IID_IMediaFilter || i == IID_IBaseFilter) {
        *p = (IBaseFilter *)this; AddRef(); return S_OK;
    }
    *p = 0;
    return E_NOINTERFACE;
}

HRESULT Filter::EnumPins(IEnumPins **p) { *p = new EnumPinsImpl(this, 0); return *p ? S_OK : E_OUTOFMEMORY; }

HRESULT Filter::FindPin(LPCWSTR id, IPin **p)
{
    *p = id[0] == 'I' ? &in : id[0] == 'O' ? &out : 0;
    if (!*p) return VFW_E_NOT_FOUND;
    (*p)->AddRef();
    return S_OK;
}

HRESULT Filter::QueryFilterInfo(FILTER_INFO *i)
{
    memcpy(i->achName, name, sizeof i->achName);
    i->pGraph = graph;
    if (graph) graph->AddRef();
    return S_OK;
}

HRESULT Filter::JoinFilterGraph(IFilterGraph *g, LPCWSTR n)
{
    int k = 0;
    graph = g;                                  /* no reference: the graph owns the filter */
    if (n) for (; n[k] && k < 127; k++) name[k] = n[k];
    name[k] = 0;
    return S_OK;
}

HRESULT Filter::SetSyncSource(IReferenceClock *c)
{
    EnterCriticalSection(&state_cs);
    if (c) c->AddRef();
    if (clock) clock->Release();
    clock = c;
    LeaveCriticalSection(&state_cs);
    return S_OK;
}

HRESULT Filter::GetSyncSource(IReferenceClock **c) { *c = clock; if (clock) clock->AddRef(); return S_OK; }
HRESULT Filter::GetState(DWORD, FILTER_STATE *s) { *s = state; return S_OK; }

/* ---- connections */

HRESULT Filter::out_type(int k, AM_MEDIA_TYPE *m)
{
    int bits = k == OUT_RGB32 ? 32 : 16, extra = k == OUT_RGB565 ? 12 : 0;
    VIDEOINFOHEADER *h;
    memset(m, 0, sizeof *m);
    m->majortype = MEDIATYPE_Video;
    m->subtype = k == OUT_YUY2 ? MEDIASUBTYPE_YUY2 : k == OUT_RGB32 ? MEDIASUBTYPE_RGB32 : MEDIASUBTYPE_RGB565;
    m->formattype = FORMAT_VideoInfo;
    m->bFixedSizeSamples = TRUE;
    m->lSampleSize = ((v.w * bits / 8 + 3) & ~3) * v.h;
    m->cbFormat = sizeof(VIDEOINFOHEADER) + extra;
    h = (VIDEOINFOHEADER *)(m->pbFormat = (BYTE *)CoTaskMemAlloc(m->cbFormat));
    if (!h) return E_OUTOFMEMORY;
    memset(h, 0, m->cbFormat);
    h->AvgTimePerFrame = v.frame;
    h->bmiHeader.biSize = 40;
    h->bmiHeader.biWidth = v.w; h->bmiHeader.biHeight = v.h;
    h->bmiHeader.biPlanes = 1; h->bmiHeader.biBitCount = (WORD)bits;
    h->bmiHeader.biCompression = k == OUT_YUY2 ? MAKEFOURCC('Y', 'U', 'Y', '2') : k == OUT_RGB32 ? BI_RGB : BI_BITFIELDS;
    h->bmiHeader.biSizeImage = m->lSampleSize;
    if (extra) {
        DWORD *c = (DWORD *)(h + 1);
        c[0] = 0xF800; c[1] = 0x07E0; c[2] = 0x001F;
    }
    return S_OK;
}

int Filter::accepts_out(const AM_MEDIA_TYPE *m, int *k)
{
    const BITMAPINFOHEADER *b;
    if (m->majortype != MEDIATYPE_Video || m->formattype != FORMAT_VideoInfo || !(b = mt_bmi(m))) return 0;
    if (b->biWidth != v.w || b->biHeight != v.h) return 0;
    if (m->subtype == MEDIASUBTYPE_YUY2) *k = OUT_YUY2;
    else if (m->subtype == MEDIASUBTYPE_RGB32) *k = OUT_RGB32;
    else if (m->subtype == MEDIASUBTYPE_RGB565) *k = OUT_RGB565;
    else return 0;
    return 1;
}

HRESULT Filter::connect_out(IPin *to, const AM_MEDIA_TYPE *m)
{
    ALLOCATOR_PROPERTIES want, got;
    HRESULT r;
    if (!accepts_out(m, &kind)) return VFW_E_TYPE_NOT_ACCEPTED;
    r = mt_copy(&out.mt, m);
    if (r != S_OK) return r;
    out.peer = to; to->AddRef();
    r = to->ReceiveConnection(&out, m);
    if (SUCCEEDED(r)) r = to->QueryInterface(IID_IMemInputPin, (void **)&next);
    if (SUCCEEDED(r)) {
        r = next->GetAllocator(&next_alloc);
        if (FAILED(r)) r = CoCreateInstance(CLSID_MemoryAllocator, 0, CLSCTX_INPROC_SERVER, IID_IMemAllocator, (void **)&next_alloc);
    }
    if (SUCCEEDED(r)) {
        memset(&want, 0, sizeof want);
        want.cBuffers = 1; want.cbBuffer = m->lSampleSize; want.cbAlign = 1;
        if (want.cbBuffer < v.w * v.h * (kind == OUT_RGB32 ? 4 : 2)) want.cbBuffer = v.w * v.h * (kind == OUT_RGB32 ? 4 : 2);
        r = next_alloc->SetProperties(&want, &got);
        if (SUCCEEDED(r) && got.cbBuffer < want.cbBuffer) r = E_FAIL;
    }
    if (SUCCEEDED(r)) r = next->NotifyAllocator(next_alloc, FALSE);
    if (FAILED(r)) { to->Disconnect(); out.Disconnect(); }
    return SUCCEEDED(r) ? S_OK : r;
}

ULONG Pin::AddRef() { return f->AddRef(); }
ULONG Pin::Release() { return f->Release(); }

HRESULT Pin::QueryInterface(REFIID i, void **p)
{
    *p = 0;
    if (i == IID_IUnknown || i == IID_IPin) *p = (IPin *)this;
    else if (!out && i == IID_IMemInputPin) *p = (IMemInputPin *)&f->mem;
    else if (out && (i == IID_IMediaSeeking || i == IID_IMediaPosition)) {
        if (!f->seek) {
            ISeekingPassThru *s;
            if (FAILED(CoCreateInstance(CLSID_SeekingPassThru, (IPin *)this, CLSCTX_INPROC_SERVER, IID_IUnknown, (void **)&f->seek)))
                { f->seek = 0; return E_NOINTERFACE; }
            if (SUCCEEDED(f->seek->QueryInterface(IID_ISeekingPassThru, (void **)&s))) { s->Init(FALSE, &f->in); s->Release(); }
        }
        return f->seek->QueryInterface(i, p);
    }
    if (!*p) return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

HRESULT Pin::Connect(IPin *to, const AM_MEDIA_TYPE *m)
{
    HRESULT r = VFW_E_NO_ACCEPTABLE_TYPES;
    int k;
    if (!out) return E_UNEXPECTED;
    if (peer) return VFW_E_ALREADY_CONNECTED;
    if (!f->in.peer) return VFW_E_NOT_CONNECTED;
    for (k = 0; k < OUT_TYPES; k++) {
        AM_MEDIA_TYPE t;
        if (f->out_type(k, &t) != S_OK) return E_OUTOFMEMORY;
        if (!m || ((m->majortype == GUID_NULL || m->majortype == t.majortype) &&
                   (m->subtype == GUID_NULL || m->subtype == t.subtype)))
            r = f->connect_out(to, &t);
        mt_free(&t);
        if (r == S_OK) return S_OK;
    }
    return r;
}

HRESULT Pin::ReceiveConnection(IPin *from, const AM_MEDIA_TYPE *m)
{
    Video v;
    HRESULT r;
    if (out) return E_UNEXPECTED;
    if (peer) return VFW_E_ALREADY_CONNECTED;
    if (!read_input(m, &v)) return VFW_E_TYPE_NOT_ACCEPTED;
    r = mt_copy(&mt, m);
    if (r != S_OK) return r;
    read_input(&mt, &f->v);                     /* its pointers go into the copy */
    peer = from; from->AddRef();
    return S_OK;
}

HRESULT Pin::Disconnect()
{
    if (f->state != State_Stopped) return VFW_E_NOT_STOPPED;
    if (!peer) return S_FALSE;
    peer->Release(); peer = 0;
    mt_free(&mt);
    if (out) {
        if (f->next) f->next->Release();
        if (f->next_alloc) f->next_alloc->Release();
        f->next = 0; f->next_alloc = 0;
    }
    return S_OK;
}

HRESULT Pin::ConnectedTo(IPin **p) { *p = peer; if (!peer) return VFW_E_NOT_CONNECTED; peer->AddRef(); return S_OK; }

HRESULT Pin::ConnectionMediaType(AM_MEDIA_TYPE *m)
{
    if (!peer) { memset(m, 0, sizeof *m); return VFW_E_NOT_CONNECTED; }
    return mt_copy(m, &mt);
}

HRESULT Pin::QueryPinInfo(PIN_INFO *i)
{
    memset(i, 0, sizeof *i);
    i->pFilter = f; f->AddRef();
    i->dir = out ? PINDIR_OUTPUT : PINDIR_INPUT;
    i->achName[0] = out ? 'O' : 'I'; i->achName[1] = out ? 'u' : 'n'; i->achName[2] = out ? 't' : 0;
    return S_OK;
}

HRESULT Pin::QueryDirection(PIN_DIRECTION *d) { *d = out ? PINDIR_OUTPUT : PINDIR_INPUT; return S_OK; }

HRESULT Pin::QueryId(LPWSTR *id)
{
    WCHAR *w = *id = (WCHAR *)CoTaskMemAlloc(8);
    if (!w) return E_OUTOFMEMORY;
    w[0] = out ? 'O' : 'I'; w[1] = out ? 'u' : 'n'; w[2] = out ? 't' : 0; w[3] = 0;
    return S_OK;
}

HRESULT Pin::QueryAccept(const AM_MEDIA_TYPE *m)
{
    Video v;
    int k;
    if (out) return f->in.peer && f->accepts_out(m, &k) ? S_OK : S_FALSE;
    return read_input(m, &v) ? S_OK : S_FALSE;
}

HRESULT Pin::EnumMediaTypes(IEnumMediaTypes **p) { *p = new EnumTypes(this, 0); return *p ? S_OK : E_OUTOFMEMORY; }

/* ---- the stream */

HRESULT Pin::NewSegment(REFERENCE_TIME a, REFERENCE_TIME b, double r)
{
    return !out && f->out.peer ? f->out.peer->NewSegment(a, b, r) : S_OK;
}

HRESULT Pin::BeginFlush()
{
    if (out) return E_UNEXPECTED;
    InterlockedExchange(&f->flushing, 1);
    return f->out.peer ? f->out.peer->BeginFlush() : S_OK;
}

HRESULT Pin::EndFlush()
{
    if (out) return E_UNEXPECTED;
    EnterCriticalSection(&f->data_cs);
    f->pends = 0; f->stale = 1; f->last = 0;
    f->down = S_OK;
    if (f->out.peer) f->out.peer->EndFlush();
    InterlockedExchange(&f->flushing, 0);
    LeaveCriticalSection(&f->data_cs);
    return S_OK;
}

HRESULT Pin::EndOfStream()
{
    if (out) return E_UNEXPECTED;
    EnterCriticalSection(&f->data_cs);
    if (!f->flushing && !f->stopping) f->finish();
    if (!f->flushing && f->out.peer) f->out.peer->EndOfStream();
    LeaveCriticalSection(&f->data_cs);
    return S_OK;
}

ULONG Mem::AddRef() { return f->AddRef(); }
ULONG Mem::Release() { return f->Release(); }
HRESULT Mem::QueryInterface(REFIID i, void **p) { return f->in.QueryInterface(i, p); }

HRESULT Mem::GetAllocator(IMemAllocator **p)
{
    return CoCreateInstance(CLSID_MemoryAllocator, 0, CLSCTX_INPROC_SERVER, IID_IMemAllocator, (void **)p);
}

HRESULT Mem::NotifyAllocator(IMemAllocator *a, WINBOOL)
{
    a->AddRef();
    if (alloc) alloc->Release();
    alloc = a;
    return S_OK;
}

HRESULT Mem::ReceiveMultiple(IMediaSample **s, LONG n, LONG *done)
{
    HRESULT r = S_OK;
    for (*done = 0; *done < n && r == S_OK; ++*done) r = Receive(s[*done]);
    return r;
}

HRESULT Mem::Receive(IMediaSample *s)
{
    HRESULT r;
    EnterCriticalSection(&f->data_cs);
    r = f->receive(s);
    LeaveCriticalSection(&f->data_cs);
    return r;
}

int Filter::open_chip()
{
    static char folder[MAX_PATH], log[MAX_PATH + 16];
    char *q;
    if (InterlockedExchange(&g_chip, 1)) return 0;
    GetModuleFileNameA(g_inst, folder, sizeof folder);
    GetShortPathNameA(folder, folder, sizeof folder);
    for (q = folder; *q; q++) ;
    while (q > folder && *q != '\\') q--;
    *q = 0;
    wsprintfA(log, "%s\\CHDFILT.TXT", folder);
    if (!vid_open(folder, log)) { vid_close(); InterlockedExchange(&g_chip, 0); return 0; }
    chd_log("%dx%d, frame %lu us, NAL length %d, output %d", v.w, v.h, (DWORD)(v.frame / 10), v.nal_len, kind);
    return 1;
}

HRESULT Filter::Pause()
{
    HRESULT r = S_OK;
    EnterCriticalSection(&state_cs);
    if (state == State_Stopped && in.peer && out.peer) {
        if (!pic) pic = (BYTE *)VirtualAlloc(0, MAX_W * MAX_H * 2, MEM_COMMIT, PAGE_READWRITE);
        if (!pic) r = E_OUTOFMEMORY;
        else if (!opened && !open_chip()) r = HRESULT_FROM_WIN32(ERROR_BUSY);
        else {
            opened = 1; stopping = 0; flushing = 0; stale = 0; headers = 0; pends = 0; last = 0; shown = late = 0; down = S_OK;
            r = next_alloc->Commit();
            if (r == S_FALSE) r = S_OK;
        }
    }
    if (SUCCEEDED(r)) state = State_Paused;
    LeaveCriticalSection(&state_cs);
    return r;
}

HRESULT Filter::Run(REFERENCE_TIME t)
{
    HRESULT r = S_OK;
    if (state == State_Stopped) r = Pause();
    if (SUCCEEDED(r)) { start = t; state = State_Running; }
    return r;
}

HRESULT Filter::Stop()
{
    EnterCriticalSection(&state_cs);
    if (state != State_Stopped) {
        InterlockedExchange(&stopping, 1);
        if (next_alloc) next_alloc->Decommit();
        EnterCriticalSection(&data_cs);
        state = State_Stopped;
        if (opened) {
            chd_log("%lu pictures delivered, %lu skipped as late", shown, late);
            vid_close();
            opened = 0;
            InterlockedExchange(&g_chip, 0);
        }
        LeaveCriticalSection(&data_cs);
    }
    LeaveCriticalSection(&state_cs);
    return S_OK;
}

int Filter::grow(DWORD n)
{
    BYTE *p;
    if (n <= data_max) return 1;
    n = (n + 0x3FFFF) & ~0x3FFFFul;
    p = (BYTE *)VirtualAlloc(0, n, MEM_COMMIT, PAGE_READWRITE);
    if (!p) return 0;
    if (data) { memcpy(p, data, data_max); VirtualFree(data, 0, MEM_RELEASE); }
    data = p; data_max = n;
    return 1;
}

/* length-prefixed units (as in MP4) become units with start codes */
DWORD Filter::add_nals(DWORD at, const BYTE *p, DWORD n, int len)
{
    while (n > (DWORD)len) {
        DWORD k = 0;
        int i;
        for (i = 0; i < len; i++) k = k << 8 | p[i];
        p += len; n -= len;
        if (!k || k > n || !grow(at + k + 4)) break;
        data[at] = data[at + 1] = data[at + 2] = 0; data[at + 3] = 1;
        memcpy(data + at + 4, p, k);
        at += k + 4; p += k; n -= k;
    }
    return at;
}

HRESULT Filter::receive(IMediaSample *s)
{
    REFERENCE_TIME a, b;
    BYTE *p;
    DWORD n, at = 0;
    HRESULT r;
    int i;
    if (stopping || state == State_Stopped) return VFW_E_WRONG_STATE;
    if (flushing) return S_FALSE;
    if (down != S_OK) return down;
    if (stale) {
        if (!vid_restart()) { if (graph) { IMediaEventSink *e; if (SUCCEEDED(graph->QueryInterface(IID_IMediaEventSink, (void **)&e))) { e->Notify(EC_ERRORABORT, E_FAIL, 0); e->Release(); } } return E_FAIL; }
        stale = 0; headers = 0;
    }
    if (FAILED(s->GetPointer(&p))) return E_FAIL;
    n = s->GetActualDataLength();
    if (!n) return S_OK;
    if (!headers && v.nal_len && v.extra_len) at = add_nals(0, v.extra, v.extra_len, 2);
    headers = 1;
    if (v.nal_len && !(n > 4 && !p[0] && !p[1] && (p[2] == 1 || (!p[2] && p[3] == 1)))) at = add_nals(at, p, n, v.nal_len);
    else {
        if (!grow(at + n)) return E_OUTOFMEMORY;
        memcpy(data + at, p, n); at += n;
    }
    /* Pictures leave in display order; the times of the pictures still inside,
     * smallest first, belong to them, whether the file gives decoding or display times. */
    r = s->GetTime(&a, &b);
    if (FAILED(r)) a = last + v.frame;
    last = a;
    if (pends == PENDING) { memmove(pend, pend + 1, (PENDING - 1) * sizeof pend[0]); pends--; }
    for (i = pends++; i && pend[i - 1] > a; i--) pend[i] = pend[i - 1];
    pend[i] = a;
    return push(data, at);
}

/* gives the chip the data and passes on every picture that comes out meanwhile */
HRESULT Filter::push(const BYTE *p, DWORD n)
{
    DWORD t = GetTickCount();
    HRESULT r;
    while (n) {
        DWORD k = n > VID_CHUNK ? VID_CHUNK : n;
        if (!vid_poll()) return E_FAIL;
        r = pictures();
        if (r != S_OK) return r;
        if (vid_can_send(k + 16)) {
            if (!vid_send(p, k)) return E_FAIL;
            p += k; n -= k; t = GetTickCount();
            continue;
        }
        if (stopping || flushing) return S_FALSE;
        if (GetTickCount() - t > 5000) { chd_log("the chip took no data for 5 s"); return E_FAIL; }
        Sleep(1);
    }
    return vid_poll() ? pictures() : E_FAIL;
}

HRESULT Filter::pictures()
{
    VID_PIC x;
    while (vid_picture(pic, MAX_W * MAX_H * 2, &x)) {
        down = deliver(&x);
        if (down != S_OK) return down;
        vid_poll();                             /* the buffer goes back to the chip */
    }
    return S_OK;
}

void Filter::finish()
{
    DWORD t = GetTickCount();
    int sent = 0;
    if (!opened || stale || !headers || down != S_OK) return;
    while (!stopping && !flushing && vid_poll()) {
        if (pictures() != S_OK) break;
        if (!sent && vid_can_send(512)) { vid_send_end(); sent = 1; t = GetTickCount(); }
        if (sent && vid_ended()) break;
        if (GetTickCount() - t > 3000) { chd_log("the last pictures did not come"); break; }
        Sleep(1);
    }
    stale = 1;
    chd_log("end of stream: %lu pictures delivered, %lu skipped as late", shown, late);
}

HRESULT Filter::deliver(const VID_PIC *x)
{
    REFERENCE_TIME a, b, now;
    IMediaSample *s;
    AM_MEDIA_TYPE *m;
    BYTE *d;
    HRESULT r;
    int y, w = (int)x->width < v.w ? (int)x->width : v.w, h = (int)x->height < v.h ? (int)x->height : v.h, line;
    if (pends) { a = pend[0]; memmove(pend, pend + 1, --pends * sizeof pend[0]); }
    else a = last + v.frame;
    b = a + v.frame;
    if (b <= 0) return S_OK;                    /* before the point jumped to */
    if (state == State_Running && clock && SUCCEEDED(clock->GetTime(&now)) && now - start > b + 1000000 && late < shown + 10) {
        late++;                                 /* more than 0.1 s behind: no time to draw it */
        return S_OK;
    }
    r = next_alloc->GetBuffer(&s, 0, 0, 0);
    if (FAILED(r)) return stopping || flushing ? S_FALSE : r;
    if (s->GetMediaType(&m) == S_OK) {          /* the renderer changes the format */
        int k;
        if (accepts_out(m, &k)) { kind = k; mt_free(&out.mt); mt_copy(&out.mt, m); }
        mt_free(m); CoTaskMemFree(m);
    }
    s->GetPointer(&d);
    line = kind == OUT_RGB32 ? v.w * 4 : (v.w * 2 + 3) & ~3;
    for (y = 0; y < v.h; y++) {
        const BYTE *q = pic + (y < h ? y : h - 1) * x->width * 2;
        if (kind == OUT_YUY2) memcpy(d + y * line, q, w * 2);
        else if (kind == OUT_RGB32 && !(w & 3)) yuy2_rgb32((DWORD *)(d + (v.h - 1 - y) * line), q, w, x->height >= 720);
        else {
            static DWORD t[MAX_W + 8];
            int i;
            yuy2_rgb32(t, q, w, x->height >= 720);
            if (kind == OUT_RGB32) memcpy(d + (v.h - 1 - y) * line, t, w * 4);
            else {
                WORD *o = (WORD *)(d + (v.h - 1 - y) * line);
                for (i = 0; i < w; i++) o[i] = (WORD)((t[i] >> 8 & 0xF800) | (t[i] >> 5 & 0x7E0) | (t[i] >> 3 & 0x1F));
            }
        }
    }
    yuv_done();
    s->SetActualDataLength(line * v.h);
    s->SetTime(&a, &b);
    s->SetSyncPoint(TRUE);
    s->SetPreroll(FALSE);
    s->SetDiscontinuity(!shown);
    r = next->Receive(s);
    s->Release();
    shown++;
    return r;
}

/* ---- the DLL */

struct Factory : IClassFactory {
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }
    STDMETHODIMP QueryInterface(REFIID i, void **p)
    { if (i == IID_IUnknown || i == IID_IClassFactory) { *p = this; return S_OK; } *p = 0; return E_NOINTERFACE; }
    STDMETHODIMP CreateInstance(IUnknown *outer, REFIID i, void **p)
    {
        Filter *f;
        HRESULT r;
        *p = 0;
        if (outer) return CLASS_E_NOAGGREGATION;
        f = new Filter;
        if (!f) return E_OUTOFMEMORY;
        r = f->QueryInterface(i, p);
        f->Release();
        return r;
    }
    STDMETHODIMP LockServer(WINBOOL on) { if (on) InterlockedIncrement(&g_objects); else InterlockedDecrement(&g_objects); return S_OK; }
};

extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID c, REFIID i, void **p)
{
    static Factory *one;
    if (c != CLSID_CHD) { *p = 0; return CLASS_E_CLASSNOTAVAILABLE; }
    if (!one) one = new Factory;
    return one->QueryInterface(i, p);
}

extern "C" HRESULT __stdcall DllCanUnloadNow(void) { return g_objects ? S_FALSE : S_OK; }

static LONG set(const char *key, const char *name, const char *value)
{
    HKEY k;
    LONG r = RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k);
    if (r) return r;
    r = RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)value, lstrlenA(value) + 1);
    RegCloseKey(k);
    return r;
}

extern "C" HRESULT __stdcall DllUnregisterServer(void)
{
    IFilterMapper2 *m;
    CoInitialize(0);
    if (SUCCEEDED(CoCreateInstance(CLSID_FilterMapper2, 0, CLSCTX_INPROC_SERVER, IID_IFilterMapper2, (void **)&m))) {
        m->UnregisterFilter(0, 0, CLSID_CHD);
        m->Release();
    }
    CoUninitialize();
    RegDeleteKeyA(HKEY_CLASSES_ROOT, "CLSID\\" CHD_CLSID "\\InprocServer32");
    RegDeleteKeyA(HKEY_CLASSES_ROOT, "CLSID\\" CHD_CLSID);
    return S_OK;
}

extern "C" HRESULT __stdcall DllRegisterServer(void)
{
    static const char codes[] = "H264h264X264x264AVC1avc1";
    char path[MAX_PATH];
    GUID sub[6];
    REGPINTYPES in[6], out[1];
    REGFILTERPINS pins[2];
    REGFILTER2 rf;
    IFilterMapper2 *m;
    HRESULT r;
    int i;
    GetModuleFileNameA(g_inst, path, sizeof path);
    if (set("CLSID\\" CHD_CLSID, 0, "Crystal HD H.264 Decoder") ||
        set("CLSID\\" CHD_CLSID "\\InprocServer32", 0, path) ||
        set("CLSID\\" CHD_CLSID "\\InprocServer32", "ThreadingModel", "Both"))
        return E_FAIL;
    for (i = 0; i < 6; i++) {
        sub[i] = MEDIASUBTYPE_YUY2;
        sub[i].Data1 = *(const DWORD *)(codes + i * 4);
        in[i].clsMajorType = &MEDIATYPE_Video; in[i].clsMinorType = &sub[i];
    }
    out[0].clsMajorType = &MEDIATYPE_Video; out[0].clsMinorType = &GUID_NULL;
    memset(pins, 0, sizeof pins);
    pins[0].strName = (LPWSTR)L"In"; pins[0].nMediaTypes = 6; pins[0].lpMediaType = in;
    pins[1].strName = (LPWSTR)L"Out"; pins[1].bOutput = TRUE; pins[1].nMediaTypes = 1; pins[1].lpMediaType = out;
    memset(&rf, 0, sizeof rf);
    rf.dwVersion = 1; rf.dwMerit = MERIT_PREFERRED; rf.cPins = 2; rf.rgPins = pins;
    CoInitialize(0);
    r = CoCreateInstance(CLSID_FilterMapper2, 0, CLSCTX_INPROC_SERVER, IID_IFilterMapper2, (void **)&m);
    if (SUCCEEDED(r)) {
        r = m->RegisterFilter(CLSID_CHD, NAME, 0, 0, 0, &rf);
        m->Release();
    }
    CoUninitialize();
    return r;
}

extern "C" BOOL __stdcall DllMain(HINSTANCE i, DWORD why, void *)
{
    if (why == DLL_PROCESS_ATTACH) { g_inst = i; DisableThreadLibraryCalls(i); }
    return TRUE;
}
