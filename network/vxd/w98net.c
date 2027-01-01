/*
 * w98net.c - W98NET.VXD, a dynamically loaded NDIS 3.1 protocol VxD for
 * Windows 98: lets a program ask network drivers, Wi-Fi and Ethernet alike,
 * what NDIS would ask them (OID query and set), send raw frames and receive
 * EAPOL (0x888E) frames. It knows no chip: everything about a card comes
 * from the card's own driver.
 *
 * The program loads it with CreateFile("\\\\.\\<path>\\W98NET.VXD") - no
 * installation. Nothing here waits: what NDIS completes later, the program
 * polls for.
 *
 * This file is the Windows half (net.h): NDIS and the VxD. NDIS is called
 * through VxD services of device 0x0028 (NDIS.VXD); their numbers were
 * recovered from WinPcap 3.1's npf.vxd (see README.md). Callbacks and
 * services use stdcall.
 *
 * Build: clang -target i686-pc-windows-msvc, linked to LE by tools/mkvxd.py.
 */
#include "net.h"

/* ------------------------------------------------------- NDIS services */
/* VxDJmp NDIS service: int 20h + dword (0x0028 << 16 | 0x8000 | service) */
#define NDIS_STUB(sym, svc) \
    __asm__(".text\n.globl " sym "\n" sym ":\n\tint $0x20\n\t.long 0x00288000+" svc "\n")

NDIS_STUB("_NdisAllocateMemory@16", "0x0a");
NDIS_STUB("_NdisAllocatePacketPool@16", "0x16");
NDIS_STUB("_NdisAllocatePacket@12", "0x18");
NDIS_STUB("_NdisAllocateBufferPool@12", "0x1c");
NDIS_STUB("_NdisAllocateBuffer@20", "0x1e");
NDIS_STUB("_NdisFreeBuffer@4", "0x20");
NDIS_STUB("_NdisChainBufferAtFront@8", "0x23");
NDIS_STUB("_NdisUnchainBufferAtFront@8", "0x25");
NDIS_STUB("_NdisRegisterProtocol@16", "0x29");
NDIS_STUB("_NdisOpenAdapter@44", "0x2b");
NDIS_STUB("_NdisCloseAdapter@8", "0x2c");
NDIS_STUB("_NdisSend@12", "0x2d");
NDIS_STUB("_NdisRequest@12", "0x30");

void __stdcall NdisAllocateMemory(void **va, u32 len, u32 flags, u32 highest);
void __stdcall NdisAllocatePacketPool(u32 *st, void **pool, u32 count, u32 reserved);
void __stdcall NdisAllocatePacket(u32 *st, void **pkt, void *pool);
void __stdcall NdisAllocateBufferPool(u32 *st, void **pool, u32 count);
void __stdcall NdisAllocateBuffer(u32 *st, void **buf, void *pool, void *va, u32 len);
void __stdcall NdisFreeBuffer(void *buf);
void __stdcall NdisChainBufferAtFront(void *pkt, void *buf);
void __stdcall NdisUnchainBufferAtFront(void *pkt, void **buf);
void __stdcall NdisRegisterProtocol(u32 *st, void **handle, void *chars, u32 len);
void __stdcall NdisOpenAdapter(u32 *st, u32 *open_err, void **binding, u32 *medium_index,
                               u32 *media, u32 media_count, void *proto, void *ctx,
                               void *name, u32 options, void *addressing);
void __stdcall NdisCloseAdapter(u32 *st, void *binding);
void __stdcall NdisSend(u32 *st, void *binding, void *pkt);
void __stdcall NdisRequest(u32 *st, void *binding, void *req);

/* ----------------------------------------------------------- runtime */

/* the compiler may call these */
void *memcpy(void *d, const void *s, unsigned int n)
{
    u8 *dd = (u8 *)d;
    const u8 *ss = (const u8 *)s;
    while (n--) *dd++ = *ss++;
    return d;
}

void *memset(void *d, int c, unsigned int n)
{
    u8 *dd = (u8 *)d;
    while (n--) *dd++ = (u8)c;
    return d;
}

u32 os_irq_save(void)
{
    u32 f;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(f) : : "memory");
    return f;
}

void os_irq_restore(u32 f)
{
    __asm__ volatile("pushl %0; popfl" : : "r"(f) : "memory", "cc");
}

static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static u32 get32(const u8 *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

/* --------------------------------------------------------------- trace */
/* Appends lines to C:\W98NET.LOG through IFSMgr_Ring0_FileIO. Only called
 * from thread context (dynamic init, and opening and closing an adapter),
 * never from NDIS callbacks, and not for requests: programs ask for the
 * cable every two seconds. */

static int r0_fileio(u32 *eax, u32 ebx, u32 ecx, u32 edx, const void *esi)
{
    u32 a = *eax, b = ebx, c = ecx, d = edx, s = (u32)esi;
    u8 cf;
    __asm__ volatile("int $0x20\n\t.long 0x00400032\n\tsetc %[cf]"
                     : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s), [cf] "=m"(cf)
                     : : "edi", "memory", "cc");
    *eax = a;
    return cf;
}

static int trace_on = 1;

static void trace(const char *msg, u32 val)
{
    static char line[96];
    static const char hx[] = "0123456789abcdef";
    u32 n = 0, eax, h, size, i;
    if (!trace_on)
        return;
    while (*msg && n < 70) line[n++] = *msg++;
    line[n++] = ' ';
    for (i = 0; i < 8; i++) line[n++] = hx[(val >> (28 - 4 * i)) & 15];
    line[n++] = '\r';
    line[n++] = '\n';
    eax = 0xD500;                                   /* R0_OPENCREATFILE */
    if (r0_fileio(&eax, 0x6042, 0, 0x11, "C:\\W98NET.LOG") || !eax) {
        trace_on = 0;                               /* give up quietly */
        return;
    }
    h = eax;
    size = 0xD800;                                  /* R0_GETFILESIZE */
    if (r0_fileio(&size, h, 0, 0, 0))
        size = 0;
    eax = 0xD601;                                   /* R0_WRITEFILE */
    r0_fileio(&eax, h, n, size, line);
    eax = 0xD700;                                   /* R0_CLOSEFILE */
    r0_fileio(&eax, h, 0, 0, 0);
}

/* -------------------------------------------------------------- state */

static void *proto_handle;

/* what NDIS needs for each adapter of net.c */
static struct nd {
    void *binding;
    u32 open_err, medium_index;
    u32 media[1];
    struct { u16 len, max; char *buf; } name;
    void *packet_pool, *buffer_pool;
    void *tx_pkt[TX_SLOTS];
    u8 req[W98NET_REQ_SLOTS][64];       /* NDIS_REQUEST (Win9x layout, 40 bytes used) */
    int ready;
} nds[W98NET_ADAPTERS];

/* NDIS_REQUEST field offsets (Win9x) */
#define RQ_TYPE     16
#define RQ_OID      20
#define RQ_BUF      24
#define RQ_LEN      28
#define RQ_DONE     32
#define RQ_NEEDED   36

/* ------------------------------------------ what net.c asks for (net.h) */

static int prepare(struct adapter *a, struct nd *n)
{
    u32 i, st;
    for (i = 0; i < W98NET_REQ_SLOTS; i++) {
        if (!a->rq[i].buf)
            NdisAllocateMemory((void **)&a->rq[i].buf, W98NET_OID_MAX, 0, 0xFFFFFFFF);
        if (!a->rq[i].buf)
            return 0;
    }
    if (!a->rx_mem)
        NdisAllocateMemory((void **)&a->rx_mem, RXQ_SLOTS * FRAME_MAX, 0, 0xFFFFFFFF);
    if (!a->tx_mem)
        NdisAllocateMemory((void **)&a->tx_mem, TX_SLOTS * FRAME_MAX, 0, 0xFFFFFFFF);
    if (!a->rx_mem || !a->tx_mem)
        return 0;
    if (!n->packet_pool) {
        NdisAllocatePacketPool(&st, &n->packet_pool, TX_SLOTS, 16);
        if (st != NDIS_STATUS_SUCCESS) { n->packet_pool = 0; return 0; }
    }
    if (!n->buffer_pool) {
        NdisAllocateBufferPool(&st, &n->buffer_pool, TX_SLOTS);
        if (st != NDIS_STATUS_SUCCESS) { n->buffer_pool = 0; return 0; }
    }
    for (i = 0; i < TX_SLOTS; i++)
        if (!n->tx_pkt[i]) {
            NdisAllocatePacket(&st, &n->tx_pkt[i], n->packet_pool);
            if (st != NDIS_STATUS_SUCCESS) { n->tx_pkt[i] = 0; return 0; }
        }
    return 1;
}

int os_prepare(struct adapter *a)
{
    struct nd *n = &nds[a->index];
    if (!n->ready) {
        n->ready = prepare(a, n);       /* what it got is kept for the next try */
        trace("open: memory for an adapter", (u32)n->ready);
    }
    return n->ready;
}

u32 os_open(struct adapter *a)
{
    struct nd *n = &nds[a->index];
    u32 st = NDIS_STATUS_FAILURE, i;
    if (!proto_handle)
        return st;
    for (i = 0; a->name[i]; i++)
        ;
    n->name.len = (u16)i;
    n->name.max = NAME_MAX;
    n->name.buf = a->name;
    n->media[0] = 0;                    /* NdisMedium802_3 */
    trace("open: NdisOpenAdapter", a->index);
    NdisOpenAdapter(&st, &n->open_err, &n->binding, &n->medium_index, n->media, 1, proto_handle,
                    (void *)a, &n->name, 0, 0);
    trace("open:   -> status", st);
    return st;
}

u32 os_close(struct adapter *a)
{
    u32 st = NDIS_STATUS_FAILURE;
    trace("close: NdisCloseAdapter", a->index);
    NdisCloseAdapter(&st, nds[a->index].binding);
    return st;
}

u32 os_request(struct adapter *a, u32 slot)
{
    struct request *q = &a->rq[slot];
    u8 *r = nds[a->index].req[slot];
    u32 st = NDIS_STATUS_FAILURE;
    memset(r, 0, sizeof(nds[0].req[0]));
    put32(r + RQ_TYPE, q->set);
    put32(r + RQ_OID, q->oid);
    put32(r + RQ_BUF, (u32)q->buf);
    put32(r + RQ_LEN, q->len);
    NdisRequest(&st, nds[a->index].binding, r);
    if (st != NDIS_STATUS_PENDING) {
        q->done = get32(r + RQ_DONE);
        q->needed = get32(r + RQ_NEEDED);
    }
    return st;
}

u32 os_send(struct adapter *a, u32 slot, u32 len)
{
    struct nd *n = &nds[a->index];
    void *buf = 0;
    u32 st = NDIS_STATUS_FAILURE;
    NdisAllocateBuffer(&st, &buf, n->buffer_pool, a->tx_mem + slot * FRAME_MAX, len);
    if (st != NDIS_STATUS_SUCCESS)
        return st;
    NdisChainBufferAtFront(n->tx_pkt[slot], buf);
    st = NDIS_STATUS_FAILURE;
    NdisSend(&st, n->binding, n->tx_pkt[slot]);
    if (st != NDIS_STATUS_PENDING) {
        NdisUnchainBufferAtFront(n->tx_pkt[slot], &buf);
        if (buf)
            NdisFreeBuffer(buf);
    }
    return st;
}

/* ---------------------------------------------------------- callbacks */
/* ctx is the struct adapter NdisOpenAdapter was given */

static void __stdcall cb_open_complete(void *ctx, u32 status, u32 err)
{
    (void)err;
    net_open_done(ctx, status);
}

static void __stdcall cb_close_complete(void *ctx, u32 status)
{
    (void)status;
    net_close_done(ctx);
}

static void __stdcall cb_send_complete(void *ctx, void *pkt, u32 status)
{
    struct adapter *a = ctx;
    void *buf = 0;
    u32 i;
    for (i = 0; i < TX_SLOTS; i++)
        if (nds[a->index].tx_pkt[i] == pkt && a->tx_busy[i]) {
            NdisUnchainBufferAtFront(pkt, &buf);
            if (buf)
                NdisFreeBuffer(buf);
            net_sent(a, i, status);
            return;
        }
}

static void __stdcall cb_transfer_complete(void *ctx, void *pkt, u32 status, u32 bytes)
{
    (void)ctx; (void)pkt; (void)status; (void)bytes;
}

static void __stdcall cb_reset_complete(void *ctx, u32 status)
{
    (void)ctx; (void)status;
}

static void __stdcall cb_request_complete(void *ctx, void *req, u32 status)
{
    struct adapter *a = ctx;
    u32 i;
    for (i = 0; i < W98NET_REQ_SLOTS; i++) {
        u8 *r = nds[a->index].req[i];
        if ((void *)r == req) {
            a->rq[i].done = get32(r + RQ_DONE);
            a->rq[i].needed = get32(r + RQ_NEEDED);
            net_request_done(a, i, status);
            return;
        }
    }
}

static u32 __stdcall cb_receive(void *ctx, void *mac_ctx, void *hdr, u32 hdr_size,
                                void *la, u32 la_size, u32 pkt_size)
{
    (void)mac_ctx;
    return net_receive(ctx, hdr, hdr_size, la, la_size, pkt_size);
}

static void __stdcall cb_receive_complete(void *ctx) { (void)ctx; }

static void __stdcall cb_status(void *ctx, u32 status, void *buf, u32 size)
{
    (void)buf; (void)size;
    ((struct adapter *)ctx)->count.last_indication = status;
}

static void __stdcall cb_status_complete(void *ctx) { (void)ctx; }

static void __stdcall cb_bind(u32 *status, void *bind_ctx, void *name, void *s1, void *s2)
{
    (void)bind_ctx; (void)name; (void)s1; (void)s2;
    *status = NDIS_STATUS_FAILURE;      /* we only open adapters on request */
}

/* the card goes away (removed, or its driver restarted) */
static void __stdcall cb_unbind(u32 *status, void *ctx, void *unbind_ctx)
{
    (void)unbind_ctx;
    net_close(ctx);
    *status = NDIS_STATUS_SUCCESS;
}

static void __stdcall cb_unload(void) { }

/* ------------------------------------------------------------- init */

static const char proto_name[] = "W98NET";

/* Win9x NDIS_PROTOCOL_CHARACTERISTICS (NDIS 3.10, byte packed, 0x42 bytes) */
static u8 chars[0x42];

static void set_handler(int off, void *fn) { put32(chars + off, (u32)fn); }

/* returns 1 on success (control dispatch: cmp eax,1 -> CF clear) */
u32 __stdcall vxd_init(void)
{
    static int done;
    u32 st = NDIS_STATUS_FAILURE;
    trace("init: enter, done flag", (u32)done);
    if (done)
        return 1;
    done = 1;

    memset(chars, 0, sizeof(chars));
    chars[0] = 3;
    chars[1] = 0x0A;
    set_handler(0x06, (void *)cb_open_complete);
    set_handler(0x0A, (void *)cb_close_complete);
    set_handler(0x0E, (void *)cb_send_complete);
    set_handler(0x12, (void *)cb_transfer_complete);
    set_handler(0x16, (void *)cb_reset_complete);
    set_handler(0x1A, (void *)cb_request_complete);
    set_handler(0x1E, (void *)cb_receive);
    set_handler(0x22, (void *)cb_receive_complete);
    set_handler(0x26, (void *)cb_status);
    set_handler(0x2A, (void *)cb_status_complete);
    set_handler(0x2E, (void *)cb_bind);
    set_handler(0x32, (void *)cb_unbind);
    set_handler(0x36, (void *)cb_unload);
    chars[0x3A] = sizeof(proto_name) - 1;                   /* NDIS_STRING (ANSI) */
    chars[0x3C] = sizeof(proto_name);
    put32(chars + 0x3E, (u32)proto_name);

    trace("init: NdisRegisterProtocol", sizeof(chars));
    NdisRegisterProtocol(&st, &proto_handle, chars, sizeof(chars));
    trace("init:   -> status", st);
    net_protocol_status = st;
    return st == NDIS_STATUS_SUCCESS ? 1 : 0;
}

/* ------------------------------------------------------------ IOCTLs */

/* DIOCPARAMETERS (vwin32.h) */
typedef struct {
    u32 Internal1, VMHandle, Internal2, dwIoControlCode;
    u8 *lpvInBuffer;
    u32 cbInBuffer;
    u8 *lpvOutBuffer;
    u32 cbOutBuffer;
    u32 *lpcbBytesReturned;
    void *lpoOverlapped;
    u32 hDevice, tagProcess;
} DIOCPARAMS;

/* returns 0 on success (Win32 error code otherwise) */
u32 __stdcall vxd_ioctl(u32 code, u32 ddb, u32 hdevice, DIOCPARAMS *p)
{
    u32 returned = 0, err;
    (void)ddb; (void)hdevice;
    if (code == 0 || code == 0xFFFFFFFF)    /* DIOC_GETVERSION / open, DIOC_CLOSEHANDLE */
        return 0;
    err = net_ioctl(code, p->lpvInBuffer, p->cbInBuffer, p->lpvOutBuffer, p->cbOutBuffer, &returned);
    if (!err && p->lpcbBytesReturned)
        *p->lpcbBytesReturned = returned;
    return err;
}

#include "net.c"

/* ------------------------------------------------- control proc + DDB */

__asm__(
    ".text\n"
    ".globl _W98NET_Control\n"
    "_W98NET_Control:\n"
    "\tcmpl $0x23, %eax\n"          /* W32_DEVICEIOCONTROL */
    "\tjne 1f\n"
    "\tpushl %esi\n"
    "\tpushl %edx\n"
    "\tpushl %ebx\n"
    "\tpushl %ecx\n"
    "\tcall _vxd_ioctl@16\n"
    "\tcmpl $1, %eax\n"
    "\tret\n"
    "1:\tcmpl $0x1b, %eax\n"        /* Sys_Dynamic_Device_Init */
    "\tjne 2f\n"
    "\tcall _vxd_init@0\n"
    "\tcmpl $1, %eax\n"             /* 1 -> CF clear (success) */
    "\tret\n"
    "2:\tcmpl $0x1c, %eax\n"        /* Sys_Dynamic_Device_Exit: refuse (protocol stays registered) */
    "\tjne 3f\n"
    "\tstc\n"
    "\tret\n"
    "3:\tclc\n"
    "\tret\n"

    ".data\n"
    ".p2align 2\n"
    ".globl _W98NET_DDB\n"
    "_W98NET_DDB:\n"
    "\t.long 0\n"                   /* DDB_Next */
    "\t.short 0x0400\n"             /* DDB_SDK_Version */
    "\t.short 0\n"                  /* DDB_Req_Device_Number (undefined) */
    "\t.byte 1, 0\n"                /* version 1.0 */
    "\t.short 0\n"                  /* DDB_Flags */
    "\t.ascii \"W98NET  \"\n"       /* DDB_Name (8) */
    "\t.long 0x80000000\n"          /* DDB_Init_Order: Undefined_Init_Order */
    "\t.long _W98NET_Control\n"    /* DDB_Control_Proc */
    "\t.long 0, 0, 0, 0, 0, 0, 0, 0\n"
    "\t.ascii \"verP\"\n"           /* DDB_Prev 'Prev' */
    "\t.long 0x50\n"                /* DDB_Size */
    "\t.ascii \"1vsR2vsR3vsR\"\n"   /* Rsv1..Rsv3 */
);
