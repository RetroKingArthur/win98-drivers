/* SPDX-License-Identifier: GPL-2.0-only
 * w98file.cpp - W98FILE.AX, a DirectShow source filter for MP4, MOV and MKV files.
 * The picture goes out as H.264 for W98CHD.AX, the sound as PCM. One thread reads
 * the file, one thread per pin passes the data on. */
// {5D0C9B1E-6C0B-4F0C-9A43-2B7E1D98F11E}
#define FILE_CLSID "{5D0C9B1E-6C0B-4F0C-9A43-2B7E1D98F11E}"
static const struct { unsigned long a; unsigned short b, c; unsigned char d[8]; } g_clsid =
    { 0x5D0C9B1E, 0x6C0B, 0x4F0C, { 0x9A, 0x43, 0x2B, 0x7E, 0x1D, 0x98, 0xF1, 0x1E } };
#include <windows.h>
#include <dshow.h>
#include <dvdmedia.h>
#include <stdarg.h>
extern "C" {
#include "media.h"
}
#define CLSID_FILE (*(const GUID *)&g_clsid)
#define QUEUE     1024                          /* packets a pin can hold */
#define QUEUE_LOW 60                            /* enough waiting for every pin: stop reading */
#define BYTES_MAX (24 << 20)
#define NO_TIME   ((REFERENCE_TIME)0x7FFFFFFFFFFFFFFFLL)

static HINSTANCE g_inst;
static LONG g_objects;

void *operator new(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
void operator delete(void *p) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
void operator delete(void *p, size_t) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
extern "C" void __cxa_pure_virtual(void) { ExitProcess(99); }

static void note(const char *fmt, ...)          /* W98FILE.TXT beside the filter: the last file only */
{
    static char path[MAX_PATH + 16];
    char b[700];
    DWORD n;
    va_list a;
    HANDLE h;
    int k;
    if (!path[0] || !fmt) {
        GetModuleFileNameA(g_inst, path, MAX_PATH);
        for (k = lstrlenA(path); k && path[k - 1] != '\\'; k--) ;
        lstrcpyA(path + k, "W98FILE.TXT");
        if (!fmt) { DeleteFileA(path); return; }
    }
    va_start(a, fmt); k = wvsprintfA(b, fmt, a); va_end(a);
    b[k++] = 13; b[k++] = 10;
    h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, 0, OPEN_ALWAYS, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    SetFilePointer(h, 0, 0, FILE_END);
    WriteFile(h, b, k, &n, 0);
    CloseHandle(h);
}

static void mt_free(AM_MEDIA_TYPE *m)
{
    if (m->pbFormat) CoTaskMemFree(m->pbFormat);
    memset(m, 0, sizeof *m);
}

static HRESULT mt_copy(AM_MEDIA_TYPE *d, const AM_MEDIA_TYPE *s)
{
    *d = *s; d->pUnk = 0;
    d->pbFormat = (BYTE *)CoTaskMemAlloc(s->cbFormat);
    if (!d->pbFormat) { memset(d, 0, sizeof *d); return E_OUTOFMEMORY; }
    memcpy(d->pbFormat, s->pbFormat, s->cbFormat);
    return S_OK;
}

/* ---- the file */

static int file_read(void *h, uint8_t *b, int n)
{
    DWORD k = 0;
    if (!ReadFile((HANDLE)h, b, n, &k, 0)) return -5;           /* EIO */
    return k ? (int)k : -(int)('E' | 'O' << 8 | 'F' << 16 | ' ' << 24);
}

static int64_t file_seek(void *h, int64_t to, int how)
{
    LARGE_INTEGER p;
    if (how & 0x10000) {                                        /* AVSEEK_SIZE */
        DWORD hi = 0, lo = GetFileSize((HANDLE)h, &hi);
        return lo == 0xFFFFFFFF && GetLastError() ? -1 : (int64_t)hi << 32 | lo;
    }
    p.QuadPart = to;
    SetLastError(0);
    p.LowPart = SetFilePointer((HANDLE)h, p.LowPart, &p.HighPart, how & 3);
    return p.LowPart == 0xFFFFFFFF && GetLastError() ? -1 : p.QuadPart;
}

/* ---- the filter */

struct Source;

struct Pin : IPin, IMediaSeeking {
    Source *f;
    int kind;                                   /* MEDIA_VIDEO or MEDIA_AUDIO */
    IPin *peer;
    IMemInputPin *next;
    IMemAllocator *alloc;
    AM_MEDIA_TYPE mt;
    MEDIA_PACKET q[QUEUE];
    int head, count;
    HANDLE thread, ready;
    int seeked;                                 /* has asked for the position in f->start */
    DWORD sent;

    int there();
    HRESULT type(AM_MEDIA_TYPE *);
    HRESULT join(IPin *, const AM_MEDIA_TYPE *);
    HRESULT give(const BYTE *, int, REFERENCE_TIME, REFERENCE_TIME, int key, int first);
    HRESULT give_sound(const MEDIA_PACKET *, REFERENCE_TIME *, int *first);
    void run();

    STDMETHODIMP_(ULONG) AddRef();
    STDMETHODIMP_(ULONG) Release();
    STDMETHODIMP QueryInterface(REFIID, void **);
    STDMETHODIMP Connect(IPin *, const AM_MEDIA_TYPE *);
    STDMETHODIMP ReceiveConnection(IPin *, const AM_MEDIA_TYPE *) { return E_UNEXPECTED; }
    STDMETHODIMP Disconnect();
    STDMETHODIMP ConnectedTo(IPin **p) { *p = peer; if (!peer) return VFW_E_NOT_CONNECTED; peer->AddRef(); return S_OK; }
    STDMETHODIMP ConnectionMediaType(AM_MEDIA_TYPE *m)
    { if (!peer) { memset(m, 0, sizeof *m); return VFW_E_NOT_CONNECTED; } return mt_copy(m, &mt); }
    STDMETHODIMP QueryPinInfo(PIN_INFO *);
    STDMETHODIMP QueryDirection(PIN_DIRECTION *d) { *d = PINDIR_OUTPUT; return S_OK; }
    STDMETHODIMP QueryId(LPWSTR *);
    STDMETHODIMP QueryAccept(const AM_MEDIA_TYPE *);
    STDMETHODIMP EnumMediaTypes(IEnumMediaTypes **);
    STDMETHODIMP QueryInternalConnections(IPin **, ULONG *) { return E_NOTIMPL; }
    STDMETHODIMP EndOfStream() { return E_UNEXPECTED; }
    STDMETHODIMP BeginFlush() { return E_UNEXPECTED; }
    STDMETHODIMP EndFlush() { return E_UNEXPECTED; }
    STDMETHODIMP NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) { return E_UNEXPECTED; }

    enum { CAPS = AM_SEEKING_CanSeekAbsolute | AM_SEEKING_CanSeekForwards | AM_SEEKING_CanSeekBackwards |
                  AM_SEEKING_CanGetDuration | AM_SEEKING_CanGetStopPos };
    STDMETHODIMP GetCapabilities(DWORD *c) { *c = CAPS; return S_OK; }
    STDMETHODIMP CheckCapabilities(DWORD *c) { DWORD w = *c; *c &= CAPS; return *c == w ? S_OK : *c ? S_FALSE : E_FAIL; }
    STDMETHODIMP IsFormatSupported(const GUID *g) { return *g == TIME_FORMAT_MEDIA_TIME ? S_OK : S_FALSE; }
    STDMETHODIMP QueryPreferredFormat(GUID *g) { *g = TIME_FORMAT_MEDIA_TIME; return S_OK; }
    STDMETHODIMP GetTimeFormat(GUID *g) { *g = TIME_FORMAT_MEDIA_TIME; return S_OK; }
    STDMETHODIMP IsUsingTimeFormat(const GUID *g) { return *g == TIME_FORMAT_MEDIA_TIME ? S_OK : S_FALSE; }
    STDMETHODIMP SetTimeFormat(const GUID *g) { return *g == TIME_FORMAT_MEDIA_TIME ? S_OK : E_INVALIDARG; }
    STDMETHODIMP GetDuration(LONGLONG *);
    STDMETHODIMP GetStopPosition(LONGLONG *);
    STDMETHODIMP GetCurrentPosition(LONGLONG *) { return E_NOTIMPL; }   /* the renderers know it */
    STDMETHODIMP ConvertTimeFormat(LONGLONG *o, const GUID *a, LONGLONG in, const GUID *b)
    { if ((a && *a != TIME_FORMAT_MEDIA_TIME) || (b && *b != TIME_FORMAT_MEDIA_TIME)) return E_NOTIMPL; *o = in; return S_OK; }
    STDMETHODIMP SetPositions(LONGLONG *, DWORD, LONGLONG *, DWORD);
    STDMETHODIMP GetPositions(LONGLONG *, LONGLONG *);
    STDMETHODIMP GetAvailable(LONGLONG *a, LONGLONG *b) { if (a) *a = 0; return b ? GetDuration(b) : S_OK; }
    STDMETHODIMP SetRate(double r) { return r == 1.0 ? S_OK : E_NOTIMPL; }
    STDMETHODIMP GetRate(double *r) { *r = 1.0; return S_OK; }
    STDMETHODIMP GetPreroll(LONGLONG *p) { *p = 0; return S_OK; }
};

struct Source : IBaseFilter, IFileSourceFilter {
    LONG refs;
    CRITICAL_SECTION cs, qcs;                   /* cs: state and position; qcs: the queues */
    Pin pin[2];
    FILTER_STATE state;
    IReferenceClock *clock;
    IFilterGraph *graph;
    WCHAR name[128], file[MAX_PATH];
    HANDLE h, reader, room;
    MEDIA *m;
    MEDIA_INFO info;
    REFERENCE_TIME start, stop;
    DWORD seek_tick;
    volatile LONG quit, ended;
    DWORD bytes;
    int16_t *pcm;

    Source();
    ~Source();
    void unload();
    void read_file();
    void begin();
    void halt();

    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs), (ULONG)refs; }
    STDMETHODIMP_(ULONG) Release() { if (!InterlockedDecrement(&refs)) { refs = 1000; delete this; return 0; } return (ULONG)refs; }
    STDMETHODIMP QueryInterface(REFIID, void **);
    STDMETHODIMP GetClassID(CLSID *c) { *c = CLSID_FILE; return S_OK; }
    STDMETHODIMP Stop();
    STDMETHODIMP Pause();
    STDMETHODIMP Run(REFERENCE_TIME) { HRESULT r = Pause(); if (SUCCEEDED(r)) state = State_Running; return r; }
    STDMETHODIMP GetState(DWORD, FILTER_STATE *s) { *s = state; return S_OK; }
    STDMETHODIMP SetSyncSource(IReferenceClock *c) { if (c) c->AddRef(); if (clock) clock->Release(); clock = c; return S_OK; }
    STDMETHODIMP GetSyncSource(IReferenceClock **c) { *c = clock; if (clock) clock->AddRef(); return S_OK; }
    STDMETHODIMP EnumPins(IEnumPins **);
    STDMETHODIMP FindPin(LPCWSTR, IPin **);
    STDMETHODIMP QueryFilterInfo(FILTER_INFO *);
    STDMETHODIMP JoinFilterGraph(IFilterGraph *, LPCWSTR);
    STDMETHODIMP QueryVendorInfo(LPWSTR *) { return E_NOTIMPL; }
    STDMETHODIMP Load(LPCOLESTR, const AM_MEDIA_TYPE *);
    STDMETHODIMP GetCurFile(LPOLESTR *, AM_MEDIA_TYPE *);
};

struct PinList : IEnumPins {
    LONG refs; Source *f; int at;
    PinList(Source *x, int a) { refs = 1; f = x; at = a; f->AddRef(); }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs), (ULONG)refs; }
    STDMETHODIMP_(ULONG) Release() { if (!InterlockedDecrement(&refs)) { f->Release(); delete this; return 0; } return 1; }
    STDMETHODIMP QueryInterface(REFIID i, void **p)
    { if (i == IID_IUnknown || i == IID_IEnumPins) { *p = this; AddRef(); return S_OK; } *p = 0; return E_NOINTERFACE; }
    STDMETHODIMP Next(ULONG n, IPin **p, ULONG *got)
    {
        ULONG k = 0;
        for (; k < n && at < 2; at++) if (f->pin[at].there()) { p[k] = &f->pin[at]; p[k++]->AddRef(); }
        if (got) *got = k;
        return k == n ? S_OK : S_FALSE;
    }
    STDMETHODIMP Skip(ULONG n) { while (n && at < 2) if (f->pin[at++].there()) n--; return n ? S_FALSE : S_OK; }
    STDMETHODIMP Reset() { at = 0; return S_OK; }
    STDMETHODIMP Clone(IEnumPins **p) { *p = new PinList(f, at); return S_OK; }
};

struct TypeList : IEnumMediaTypes {
    LONG refs; Pin *pin; int at;
    TypeList(Pin *x, int a) { refs = 1; pin = x; at = a; pin->AddRef(); }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs), (ULONG)refs; }
    STDMETHODIMP_(ULONG) Release() { if (!InterlockedDecrement(&refs)) { pin->Release(); delete this; return 0; } return 1; }
    STDMETHODIMP QueryInterface(REFIID i, void **p)
    { if (i == IID_IUnknown || i == IID_IEnumMediaTypes) { *p = this; AddRef(); return S_OK; } *p = 0; return E_NOINTERFACE; }
    STDMETHODIMP Next(ULONG n, AM_MEDIA_TYPE **p, ULONG *got)
    {
        ULONG k = 0;
        if (n && !at && pin->there() && (p[0] = (AM_MEDIA_TYPE *)CoTaskMemAlloc(sizeof **p))) {
            if (pin->type(p[0]) == S_OK) { k = 1; at = 1; } else CoTaskMemFree(p[0]);
        }
        if (got) *got = k;
        return k == n ? S_OK : S_FALSE;
    }
    STDMETHODIMP Skip(ULONG n) { at += n; return at <= 1 ? S_OK : S_FALSE; }
    STDMETHODIMP Reset() { at = 0; return S_OK; }
    STDMETHODIMP Clone(IEnumMediaTypes **p) { *p = new TypeList(pin, at); return S_OK; }
};

/* ---- threads */

static DWORD WINAPI reader_main(void *p) { ((Source *)p)->read_file(); return 0; }
static DWORD WINAPI pin_main(void *p) { CoInitialize(0); ((Pin *)p)->run(); CoUninitialize(); return 0; }

/* Reads until every connected pin has enough waiting. A pin with nothing waiting
 * always gets more, or sound and picture could end up waiting for each other. */
void Source::read_file()
{
    while (!quit) {
        MEDIA_PACKET p;
        Pin *to;
        int i, full = 0, hungry = 0, enough = 1;
        EnterCriticalSection(&qcs);
        for (i = 0; i < 2; i++) {
            if (!pin[i].peer) continue;
            if (pin[i].count == QUEUE) full = 1;
            if (!pin[i].count) hungry = 1;
            if (pin[i].count < QUEUE_LOW) enough = 0;
        }
        LeaveCriticalSection(&qcs);
        if (full || (!hungry && (enough || bytes > BYTES_MAX))) { WaitForSingleObject(room, 50); continue; }
        if (mf_read(m, &p) == MEDIA_END) break;
        to = &pin[p.kind == MEDIA_VIDEO ? 0 : 1];
        if (!to->peer) { mf_free(&p); continue; }
        EnterCriticalSection(&qcs);
        to->q[(to->head + to->count++) % QUEUE] = p;
        bytes += p.size;
        LeaveCriticalSection(&qcs);
        SetEvent(to->ready);
    }
    ended = 1;
    SetEvent(pin[0].ready); SetEvent(pin[1].ready);
}

HRESULT Pin::give(const BYTE *p, int n, REFERENCE_TIME a, REFERENCE_TIME b, int key, int first)
{
    IMediaSample *s;
    BYTE *d;
    HRESULT r = alloc->GetBuffer(&s, 0, 0, 0);
    if (FAILED(r)) return r;
    if (s->GetSize() < n || FAILED(s->GetPointer(&d))) {
        note("a packet of %d bytes does not fit in %ld", n, s->GetSize());
        s->Release();
        return S_OK;
    }
    memcpy(d, p, n);
    s->SetActualDataLength(n);
    if (a == NO_TIME) s->SetTime(0, 0); else s->SetTime(&a, &b);
    s->SetSyncPoint(key); s->SetPreroll(a != NO_TIME && b <= 0); s->SetDiscontinuity(first);
    r = next->Receive(s);
    s->Release();
    sent++;
    return r;
}

HRESULT Pin::give_sound(const MEDIA_PACKET *p, REFERENCE_TIME *at, int *first)
{
    const MEDIA_INFO *i = &f->info;
    int n = mf_decode(f->m, p, f->pcm), size = i->channels * 2, skip = 0, max;
    const BYTE *d = (const BYTE *)f->pcm;
    REFERENCE_TIME t = p->time != MEDIA_NOTIME ? p->time - f->start : *at;
    ALLOCATOR_PROPERTIES a;
    HRESULT r = S_OK;
    if (!n) return S_OK;
    if (t < 0) skip = (int)(-t * i->rate / 10000000);           /* before the point jumped to */
    if (skip >= n) { *at = t + (REFERENCE_TIME)n * 10000000 / i->rate; return S_OK; }
    d += skip * size; n -= skip; t += (REFERENCE_TIME)skip * 10000000 / i->rate;
    if (t < 0) t = 0;
    if (FAILED(alloc->GetProperties(&a))) return E_FAIL;
    max = a.cbBuffer / size;
    while (n && r == S_OK) {
        int k = n < max ? n : max;
        REFERENCE_TIME e = t + (REFERENCE_TIME)k * 10000000 / i->rate;
        r = give(d, k * size, t, e, 1, *first);
        *first = 0; d += k * size; n -= k; t = e;
    }
    *at = t;
    return r;
}

void Pin::run()
{
    REFERENCE_TIME at = 0;
    HRESULT r = S_OK;
    int first = 1;
    peer->NewSegment(f->start, f->stop, 1.0);
    if (kind == MEDIA_AUDIO) mf_audio_reset(f->m);
    while (!f->quit) {
        MEDIA_PACKET p;
        int got = 0, last;
        EnterCriticalSection(&f->qcs);
        last = f->ended;
        if (count) { p = q[head]; head = (head + 1) % QUEUE; count--; f->bytes -= p.size; got = 1; }
        LeaveCriticalSection(&f->qcs);
        if (!got) {
            if (last) { peer->EndOfStream(); break; }
            WaitForSingleObject(ready, 50);
            continue;
        }
        SetEvent(f->room);
        if (r == S_OK) {                        /* after a refusal the rest is only thrown away */
            if (kind == MEDIA_AUDIO) r = give_sound(&p, &at, &first);
            else {
                REFERENCE_TIME t = p.time == MEDIA_NOTIME ? NO_TIME : p.time - f->start;
                r = give(p.data, p.size, t, t == NO_TIME ? t : t + f->info.frame, p.key, first);
                first = 0;
            }
            if (r != S_OK && !f->quit) note("%s: the next filter answered %lx after %lu samples", kind == MEDIA_VIDEO ? "picture" : "sound", r, sent);
        }
        mf_free(&p);
    }
}

void Source::begin()
{
    DWORD id;
    int i;
    quit = 0; ended = 0; bytes = 0;
    if (!mf_seek(m, start)) note("could not move to %ld ms", (long)(start / 10000));
    for (i = 0; i < 2; i++) {
        pin[i].head = pin[i].count = 0; pin[i].sent = 0;
        ResetEvent(pin[i].ready);
        if (pin[i].peer) { pin[i].alloc->Commit(); pin[i].thread = CreateThread(0, 0, pin_main, &pin[i], 0, &id); }
    }
    reader = CreateThread(0, 0, reader_main, this, 0, &id);
}

/* The caller makes sure that no pin's thread is stuck in the next filter. */
void Source::halt()
{
    int i;
    InterlockedExchange(&quit, 1);
    SetEvent(room); SetEvent(pin[0].ready); SetEvent(pin[1].ready);
    if (reader) { WaitForSingleObject(reader, INFINITE); CloseHandle(reader); reader = 0; }
    for (i = 0; i < 2; i++) {
        Pin *p = &pin[i];
        if (p->thread) { WaitForSingleObject(p->thread, INFINITE); CloseHandle(p->thread); p->thread = 0; }
        while (p->count) { mf_free(&p->q[p->head]); p->head = (p->head + 1) % QUEUE; p->count--; }
    }
    bytes = 0;
}

HRESULT Source::Pause()
{
    EnterCriticalSection(&cs);
    if (state == State_Stopped && m) begin();
    state = State_Paused;
    LeaveCriticalSection(&cs);
    return S_OK;
}

HRESULT Source::Stop()
{
    int i;
    EnterCriticalSection(&cs);
    if (state != State_Stopped) {
        InterlockedExchange(&quit, 1);
        for (i = 0; i < 2; i++) if (pin[i].alloc) pin[i].alloc->Decommit();
        halt();
        note("stopped: %lu pictures, %lu pieces of sound passed on", pin[0].sent, pin[1].sent);
        state = State_Stopped;
    }
    LeaveCriticalSection(&cs);
    return S_OK;
}

/* Every renderer passes a jump up to its own pin, so one jump arrives once for the
 * picture and once for the sound; the second is not carried out again. */
HRESULT Pin::SetPositions(LONGLONG *cur, DWORD cf, LONGLONG *end, DWORD ef)
{
    LONGLONG to = f->start;
    int i;
    EnterCriticalSection(&f->cs);
    switch (ef & AM_SEEKING_PositioningBitsMask) {
    case AM_SEEKING_AbsolutePositioning: f->stop = *end; break;
    case AM_SEEKING_RelativePositioning: f->stop += *end; break;
    case AM_SEEKING_IncrementalPositioning: f->stop = (cur && cf & AM_SEEKING_PositioningBitsMask ? *cur : f->start) + *end; break;
    }
    switch (cf & AM_SEEKING_PositioningBitsMask) {
    case AM_SEEKING_AbsolutePositioning: to = *cur; break;
    case AM_SEEKING_RelativePositioning: to += *cur; break;
    default: LeaveCriticalSection(&f->cs); return S_OK;
    }
    if (f->info.duration && to > f->info.duration) to = f->info.duration;
    if (to < 0) to = 0;
    if (f->state == State_Stopped) f->start = to;
    else if (to == f->start && !seeked && GetTickCount() - f->seek_tick < 3000) seeked = 1;
    else {
        InterlockedExchange(&f->quit, 1);
        for (i = 0; i < 2; i++) if (f->pin[i].peer) f->pin[i].peer->BeginFlush();
        f->halt();
        f->start = to;
        for (i = 0; i < 2; i++) { if (f->pin[i].peer) f->pin[i].peer->EndFlush(); f->pin[i].seeked = 0; }
        seeked = 1; f->seek_tick = GetTickCount();
        f->begin();
    }
    if (cur && cf & AM_SEEKING_ReturnTime) *cur = to;
    if (end && ef & AM_SEEKING_ReturnTime) *end = f->stop;
    LeaveCriticalSection(&f->cs);
    return S_OK;
}

HRESULT Pin::GetPositions(LONGLONG *a, LONGLONG *b) { if (a) *a = f->start; if (b) *b = f->stop; return S_OK; }
HRESULT Pin::GetDuration(LONGLONG *d) { *d = f->info.duration; return S_OK; }
HRESULT Pin::GetStopPosition(LONGLONG *d) { *d = f->stop; return S_OK; }

/* ---- pins */

ULONG Pin::AddRef() { return f->AddRef(); }
ULONG Pin::Release() { return f->Release(); }
int Pin::there() { return f->m && (kind == MEDIA_VIDEO ? f->info.has_video : f->info.has_audio); }

HRESULT Pin::QueryInterface(REFIID i, void **p)
{
    if (i == IID_IUnknown || i == IID_IPin) *p = (IPin *)this;
    else if (i == IID_IMediaSeeking) *p = (IMediaSeeking *)this;
    else { *p = 0; return E_NOINTERFACE; }
    AddRef();
    return S_OK;
}

HRESULT Pin::type(AM_MEDIA_TYPE *m)
{
    const MEDIA_INFO *i = &f->info;
    memset(m, 0, sizeof *m);
    if (kind == MEDIA_AUDIO) {
        WAVEFORMATEX *w = (WAVEFORMATEX *)CoTaskMemAlloc(sizeof *w);
        if (!w) return E_OUTOFMEMORY;
        memset(w, 0, sizeof *w);
        w->wFormatTag = WAVE_FORMAT_PCM; w->nChannels = (WORD)i->channels; w->nSamplesPerSec = i->rate;
        w->wBitsPerSample = 16; w->nBlockAlign = (WORD)(i->channels * 2); w->nAvgBytesPerSec = i->rate * w->nBlockAlign;
        m->majortype = MEDIATYPE_Audio; m->subtype = MEDIASUBTYPE_PCM; m->formattype = FORMAT_WaveFormatEx;
        m->bFixedSizeSamples = TRUE; m->lSampleSize = w->nBlockAlign;
        m->pbFormat = (BYTE *)w; m->cbFormat = sizeof *w;
        return S_OK;
    }
    DWORD head = (DWORD)(size_t)&((MPEG2VIDEOINFO *)0)->dwSequenceHeader;
    DWORD size = i->nal_len ? head + i->extra_len : sizeof(VIDEOINFOHEADER);
    if (size < sizeof(VIDEOINFOHEADER)) size = sizeof(VIDEOINFOHEADER);
    BYTE *b = m->pbFormat = (BYTE *)CoTaskMemAlloc(size);
    BITMAPINFOHEADER *h;
    if (!b) return E_OUTOFMEMORY;
    memset(b, 0, size);
    m->cbFormat = size;
    m->majortype = MEDIATYPE_Video;
    m->subtype = MEDIASUBTYPE_YUY2;             /* a FOURCC type differs only in the first field */
    m->subtype.Data1 = i->nal_len ? MAKEFOURCC('a', 'v', 'c', '1') : MAKEFOURCC('H', '2', '6', '4');
    if (i->nal_len) {
        MPEG2VIDEOINFO *v = (MPEG2VIDEOINFO *)b;
        m->formattype = FORMAT_MPEG2_VIDEO;
        v->hdr.dwPictAspectRatioX = i->w; v->hdr.dwPictAspectRatioY = i->h;
        v->dwFlags = i->nal_len; v->cbSequenceHeader = i->extra_len;
        memcpy(b + head, i->extra, i->extra_len);
        h = &v->hdr.bmiHeader;
    } else {
        m->formattype = FORMAT_VideoInfo;
        h = &((VIDEOINFOHEADER *)b)->bmiHeader;
    }
    ((VIDEOINFOHEADER *)b)->AvgTimePerFrame = i->frame;         /* same place in both */
    h->biSize = 40; h->biWidth = i->w; h->biHeight = i->h; h->biPlanes = 1; h->biBitCount = 24;
    h->biCompression = m->subtype.Data1;
    return S_OK;
}

HRESULT Pin::join(IPin *to, const AM_MEDIA_TYPE *t)
{
    ALLOCATOR_PROPERTIES want, got;
    HRESULT r = mt_copy(&mt, t);
    if (r != S_OK) return r;
    peer = to; to->AddRef();
    r = to->ReceiveConnection(this, t);
    if (SUCCEEDED(r)) r = to->QueryInterface(IID_IMemInputPin, (void **)&next);
    if (SUCCEEDED(r)) {
        r = next->GetAllocator(&alloc);
        if (FAILED(r)) r = CoCreateInstance(CLSID_MemoryAllocator, 0, CLSCTX_INPROC_SERVER, IID_IMemAllocator, (void **)&alloc);
    }
    if (SUCCEEDED(r)) {
        memset(&want, 0, sizeof want);
        want.cbAlign = 1;
        if (kind == MEDIA_VIDEO) {                 /* no H.264 picture is larger than the plain picture */
            want.cBuffers = 4; want.cbBuffer = f->info.w * f->info.h * 3 / 2;
            if (want.cbBuffer < 0x80000) want.cbBuffer = 0x80000;
        } else { want.cBuffers = 16; want.cbBuffer = 0x4000; }
        r = alloc->SetProperties(&want, &got);
        if (SUCCEEDED(r) && got.cbBuffer < (kind == MEDIA_VIDEO ? want.cbBuffer : 64)) r = E_FAIL;
    }
    if (SUCCEEDED(r)) r = next->NotifyAllocator(alloc, FALSE);
    if (FAILED(r)) { to->Disconnect(); Disconnect(); return r; }
    return S_OK;
}

HRESULT Pin::Connect(IPin *to, const AM_MEDIA_TYPE *m)
{
    AM_MEDIA_TYPE t;
    HRESULT r;
    if (peer) return VFW_E_ALREADY_CONNECTED;
    if (f->state != State_Stopped) return VFW_E_NOT_STOPPED;
    if (!there()) return E_UNEXPECTED;
    r = type(&t);
    if (r != S_OK) return r;
    if (m && ((m->majortype != GUID_NULL && m->majortype != t.majortype) || (m->subtype != GUID_NULL && m->subtype != t.subtype)))
        r = VFW_E_NO_ACCEPTABLE_TYPES;
    else r = join(to, &t);
    mt_free(&t);
    return r;
}

HRESULT Pin::Disconnect()
{
    if (f->state != State_Stopped) return VFW_E_NOT_STOPPED;
    if (!peer) return S_FALSE;
    peer->Release(); peer = 0;
    if (next) next->Release();
    if (alloc) alloc->Release();
    next = 0; alloc = 0;
    mt_free(&mt);
    return S_OK;
}

HRESULT Pin::QueryId(LPWSTR *id)
{
    const WCHAR *n = kind == MEDIA_VIDEO ? L"Video" : L"Audio";
    *id = (WCHAR *)CoTaskMemAlloc(12);
    if (!*id) return E_OUTOFMEMORY;
    memcpy(*id, n, 12);
    return S_OK;
}

HRESULT Pin::QueryPinInfo(PIN_INFO *i)
{
    memset(i, 0, sizeof *i);
    i->pFilter = f; f->AddRef();
    i->dir = PINDIR_OUTPUT;
    memcpy(i->achName, kind == MEDIA_VIDEO ? L"Video" : L"Audio", 12);
    return S_OK;
}

HRESULT Pin::QueryAccept(const AM_MEDIA_TYPE *m)
{
    AM_MEDIA_TYPE t;
    HRESULT r;
    if (!there() || type(&t) != S_OK) return S_FALSE;
    r = m->majortype == t.majortype && m->subtype == t.subtype && m->cbFormat == t.cbFormat &&
        !memcmp(m->pbFormat, t.pbFormat, t.cbFormat) ? S_OK : S_FALSE;
    mt_free(&t);
    return r;
}

HRESULT Pin::EnumMediaTypes(IEnumMediaTypes **p) { *p = new TypeList(this, 0); return *p ? S_OK : E_OUTOFMEMORY; }

/* ---- filter */

Source::Source()
{
    int i;
    refs = 1;
    InitializeCriticalSection(&cs);
    InitializeCriticalSection(&qcs);
    room = CreateEventA(0, FALSE, FALSE, 0);
    for (i = 0; i < 2; i++) { pin[i].f = this; pin[i].kind = i ? MEDIA_AUDIO : MEDIA_VIDEO; pin[i].ready = CreateEventA(0, FALSE, FALSE, 0); }
    state = State_Stopped; h = INVALID_HANDLE_VALUE;
    InterlockedIncrement(&g_objects);
}

Source::~Source()
{
    int i;
    Stop();
    for (i = 0; i < 2; i++) { pin[i].Disconnect(); CloseHandle(pin[i].ready); }
    unload();
    CloseHandle(room);
    if (clock) clock->Release();
    DeleteCriticalSection(&cs);
    DeleteCriticalSection(&qcs);
    InterlockedDecrement(&g_objects);
}

void Source::unload()
{
    if (m) mf_close(m);
    m = 0;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    h = INVALID_HANDLE_VALUE;
    if (pcm) VirtualFree(pcm, 0, MEM_RELEASE);
    pcm = 0;
}

HRESULT Source::QueryInterface(REFIID i, void **p)
{
    if (i == IID_IUnknown || i == IID_IPersist || i == IID_IMediaFilter || i == IID_IBaseFilter) *p = (IBaseFilter *)this;
    else if (i == IID_IFileSourceFilter) *p = (IFileSourceFilter *)this;
    else { *p = 0; return E_NOINTERFACE; }
    AddRef();
    return S_OK;
}

HRESULT Source::Load(LPCOLESTR n, const AM_MEDIA_TYPE *)
{
    char a[MAX_PATH];
    int k;
    if (m) return E_UNEXPECTED;
    if (!n || !WideCharToMultiByte(CP_ACP, 0, n, -1, a, sizeof a, 0, 0)) return E_INVALIDARG;
    note(0);
    note("file: %s", a);
    h = CreateFileA(a, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, 0);
    if (h == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    pcm = (int16_t *)VirtualAlloc(0, MEDIA_PCM_MAX * 2, MEM_COMMIT, PAGE_READWRITE);
    if (pcm) m = mf_open(h, file_read, file_seek, &info);
    note("picture: %s%s, sound: %s%s", info.video_name ? info.video_name : "none", info.video_name && !info.has_video ? " (cannot be played)" : "",
         info.audio_name ? info.audio_name : "none", info.audio_name && !info.has_audio ? " (cannot be played)" : "");
    if (!m) { unload(); return VFW_E_UNSUPPORTED_STREAM; }
    note("%dx%d, frame %ld us, %d Hz, %d channels, %ld ms", info.w, info.h, (long)(info.frame / 10), info.rate, info.channels, (long)(info.duration / 10000));
    stop = info.duration;
    for (k = 0; n[k] && k < MAX_PATH - 1; k++) file[k] = n[k];
    file[k] = 0;
    return S_OK;
}

HRESULT Source::GetCurFile(LPOLESTR *n, AM_MEDIA_TYPE *t)
{
    if (t) memset(t, 0, sizeof *t);
    *n = 0;
    if (!m) return S_OK;
    *n = (WCHAR *)CoTaskMemAlloc(sizeof file);
    if (!*n) return E_OUTOFMEMORY;
    memcpy(*n, file, sizeof file);
    return S_OK;
}

HRESULT Source::EnumPins(IEnumPins **p) { *p = new PinList(this, 0); return *p ? S_OK : E_OUTOFMEMORY; }

HRESULT Source::FindPin(LPCWSTR id, IPin **p)
{
    int i = id[0] == 'V' ? 0 : id[0] == 'A' ? 1 : -1;
    if (i < 0 || !pin[i].there()) { *p = 0; return VFW_E_NOT_FOUND; }
    *p = &pin[i]; (*p)->AddRef();
    return S_OK;
}

HRESULT Source::QueryFilterInfo(FILTER_INFO *i)
{
    memcpy(i->achName, name, sizeof i->achName);
    i->pGraph = graph;
    if (graph) graph->AddRef();
    return S_OK;
}

HRESULT Source::JoinFilterGraph(IFilterGraph *g, LPCWSTR n)
{
    int k = 0;
    graph = g;                                  /* no reference: the graph owns the filter */
    if (n) for (; n[k] && k < 127; k++) name[k] = n[k];
    name[k] = 0;
    return S_OK;
}

/* ---- the DLL */

struct Factory : IClassFactory {
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }
    STDMETHODIMP QueryInterface(REFIID i, void **p)
    { if (i == IID_IUnknown || i == IID_IClassFactory) { *p = this; return S_OK; } *p = 0; return E_NOINTERFACE; }
    STDMETHODIMP CreateInstance(IUnknown *outer, REFIID i, void **p)
    {
        Source *f;
        HRESULT r;
        *p = 0;
        if (outer) return CLASS_E_NOAGGREGATION;
        f = new Source;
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
    if (c != CLSID_FILE) { *p = 0; return CLASS_E_CLASSNOTAVAILABLE; }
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

static const char *const g_ext[] = { ".mp4", ".m4v", ".mov", ".mkv", 0 };

/* 0: no other filter is named for this kind of file, 1: ours is, 2: another one is */
static int owner(const char *ext)
{
    char key[64], v[80];
    DWORD n = sizeof v - 1, t;
    HKEY k;
    int r = 0;
    wsprintfA(key, "Media Type\\Extensions\\%s", ext);
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k)) return 0;
    memset(v, 0, sizeof v);
    if (!RegQueryValueExA(k, "Source Filter", 0, &t, (BYTE *)v, &n) && v[0]) r = lstrcmpiA(v, FILE_CLSID) ? 2 : 1;
    RegCloseKey(k);
    return r;
}

extern "C" HRESULT __stdcall DllRegisterServer(void)
{
    char path[MAX_PATH], key[64];
    int i;
    GetModuleFileNameA(g_inst, path, sizeof path);
    if (set("CLSID\\" FILE_CLSID, 0, "MP4 and MKV file source") ||
        set("CLSID\\" FILE_CLSID "\\InprocServer32", 0, path) ||
        set("CLSID\\" FILE_CLSID "\\InprocServer32", "ThreadingModel", "Both"))
        return E_FAIL;
    for (i = 0; g_ext[i]; i++) {
        if (owner(g_ext[i]) == 2) continue;
        wsprintfA(key, "Media Type\\Extensions\\%s", g_ext[i]);
        if (set(key, "Source Filter", FILE_CLSID)) return E_FAIL;
    }
    return S_OK;
}

extern "C" HRESULT __stdcall DllUnregisterServer(void)
{
    char key[64];
    int i;
    for (i = 0; g_ext[i]; i++) {
        if (owner(g_ext[i]) != 1) continue;
        wsprintfA(key, "Media Type\\Extensions\\%s", g_ext[i]);
        RegDeleteKeyA(HKEY_CLASSES_ROOT, key);
    }
    RegDeleteKeyA(HKEY_CLASSES_ROOT, "CLSID\\" FILE_CLSID "\\InprocServer32");
    RegDeleteKeyA(HKEY_CLASSES_ROOT, "CLSID\\" FILE_CLSID);
    return S_OK;
}

extern "C" BOOL __stdcall DllMain(HINSTANCE i, DWORD why, void *)
{
    if (why == DLL_PROCESS_ATTACH) g_inst = i;
    return TRUE;
}
