/* test_net.c - host test of net.c: adapters, requests and frames, with a
 * simulated Windows half that answers at once, later, or before its call
 * has returned. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

enum { NOW, LATER, EARLY };             /* EARLY: finished before the call returns "pending" */
static int how, no_memory, irqs_off;
static u32 result;                      /* the status the card gives */
static int opens, closes;
static u32 sent_len;
static u8 sent_first;

u32 os_irq_save(void) { return (u32)irqs_off++; }
void os_irq_restore(u32 f) { irqs_off--; CHECK((u32)irqs_off == f); }

int os_prepare(struct adapter *a)
{
    int i;
    if (no_memory)
        return 0;
    if (!a->rx_mem) {
        for (i = 0; i < W98NET_REQ_SLOTS; i++)
            a->rq[i].buf = malloc(W98NET_OID_MAX);
        a->rx_mem = malloc(RXQ_SLOTS * FRAME_MAX);
        a->tx_mem = malloc(TX_SLOTS * FRAME_MAX);
    }
    return 1;
}

u32 os_open(struct adapter *a)
{
    opens++;
    if (how == EARLY)
        net_open_done(a, result);
    return how == NOW ? result : NDIS_STATUS_PENDING;
}

u32 os_close(struct adapter *a)
{
    closes++;
    if (how == EARLY)
        net_close_done(a);
    return how == NOW ? NDIS_STATUS_SUCCESS : NDIS_STATUS_PENDING;
}

static void answer(struct adapter *a, u32 slot)     /* a query gets its adapter's number and its OID */
{
    struct request *q = &a->rq[slot];
    if (!q->set && q->len >= 5) {
        q->buf[0] = (u8)a->index;
        memcpy(q->buf + 1, &q->oid, 4);
        q->done = 5;
    } else
        q->done = q->len;
}

u32 os_request(struct adapter *a, u32 slot)
{
    CHECK(!irqs_off);
    if (how == LATER)
        return NDIS_STATUS_PENDING;
    answer(a, slot);
    if (how == NOW)
        return result;
    net_request_done(a, slot, result);
    return NDIS_STATUS_PENDING;
}

u32 os_send(struct adapter *a, u32 slot, u32 len)
{
    sent_len = len;
    sent_first = a->tx_mem[slot * FRAME_MAX];
    if (how == EARLY)
        net_sent(a, slot, result);
    return how == NOW ? result : NDIS_STATUS_PENDING;
}

static struct { W98NET_OID_OUT r; u8 data[64]; } o;
static u32 got;

static u32 oid(u32 ad, u32 set, u32 num, u32 len, u32 in_data)
{
    struct { W98NET_OID_IN h; u8 data[64]; } q;
    memset(&q, 0x5A, sizeof(q));
    q.h.adapter = ad; q.h.set = set; q.h.oid = num; q.h.length = len;
    memset(&o, 0, sizeof(o));
    return net_oid((u8 *)&q, (u32)sizeof(q.h) + in_data, (u8 *)&o, sizeof(o), &got);
}

static u32 open_named(const char *n, u32 *i) { return net_open(n, (u32)strlen(n) + 1, i); }

static void test_adapters(void)
{
    u32 w, e, i, x[4];
    char longname[80];
    how = NOW; result = 0;
    CHECK(open_named("0002", &w) == 0 && net_adapter(w)->state == W98NET_OPEN);
    /* a second one is another adapter; the same name is the same one */
    how = LATER;
    CHECK(open_named("0005", &e) == NDIS_STATUS_PENDING && e != w);
    CHECK(open_named("0005", &i) == NDIS_STATUS_PENDING && i == e);
    net_open_done(net_adapter(e), 0);
    CHECK(net_adapter(e)->state == W98NET_OPEN && net_adapter(w)->state == W98NET_OPEN);
    CHECK(open_named("0002", &i) == 0 && i == w && opens == 2);
    /* names: none, and one that does not fit */
    CHECK(open_named("", &i) == NDIS_STATUS_FAILURE);
    CHECK(net_open("0009", 0, &i) == NDIS_STATUS_FAILURE);
    memset(longname, 'a', sizeof(longname));
    CHECK(net_open(longname, sizeof(longname), &i) == NDIS_STATUS_FAILURE);
    CHECK(net_open("00027777", 4, &i) == 0 && i == w);      /* not ended by a zero */
    /* an adapter that refuses leaves its place to the next */
    how = EARLY; result = 0xC0000001;
    CHECK(open_named("0007", &i) == NDIS_STATUS_PENDING && net_adapter(i)->state == W98NET_FAILED);
    CHECK(net_adapter(i)->open_status == 0xC0000001);
    /* every place taken */
    how = NOW; result = 0;
    CHECK(open_named("0010", &x[0]) == 0 && open_named("0011", &x[1]) == 0);
    CHECK(open_named("0012", &i) == NDIS_STATUS_RESOURCES);
    /* closing: not usable and not given out until NDIS is done with it */
    how = LATER;
    net_close(net_adapter(x[0]));
    CHECK(net_adapter(x[0])->state == W98NET_CLOSING && closes == 1);
    net_close(net_adapter(x[0]));
    CHECK(closes == 1);
    CHECK(open_named("0010", &i) == NDIS_STATUS_RESOURCES);
    CHECK(open_named("0012", &i) == NDIS_STATUS_RESOURCES);
    CHECK(oid(x[0], 0, 1, 5, 0) == NDIS_STATUS_FAILURE);
    net_close_done(net_adapter(x[0]));
    how = NOW; no_memory = 1;
    CHECK(open_named("0012", &i) == NDIS_STATUS_RESOURCES && net_adapter(i)->state == W98NET_FAILED);
    no_memory = 0;
    CHECK(open_named("0012", &i) == 0 && i == x[0]);
    how = EARLY;
    net_close(net_adapter(i));
    CHECK(net_adapter(i)->state == W98NET_CLOSED);
    how = NOW;
    net_close(net_adapter(x[1]));
    CHECK(net_adapter(x[1])->state == W98NET_CLOSED);
    CHECK(net_adapter(W98NET_ADAPTERS) == 0 && net_adapter(0xFFFFFFFF) == 0);
}

static void test_requests(void)
{
    u32 w, e, n, i, s0;
    struct adapter *a;
    how = NOW; result = 0;
    open_named("0002", &w);
    open_named("0005", &e);
    a = net_adapter(e);
    /* each adapter gets its own question, answered at once or early */
    for (how = NOW; how <= EARLY; how += EARLY - NOW) {
        CHECK(oid(w, 0, 0x10114, 16, 0) == 0 && o.r.state == W98NET_REQ_DONE && o.data[0] == w);
        CHECK(oid(e, 0, 0x10107, 16, 0) == 0 && o.data[0] == e && got == sizeof(o.r) + 5);
        memcpy(&n, o.data + 1, 4);
        CHECK(n == 0x10107 && o.r.written == 5);
    }
    CHECK(oid(e, 1, 0x1010E, 4, 4) == 0 && got == sizeof(o.r));     /* a set brings no data back */
    result = 0xC00000BB;
    CHECK(oid(e, 0, 0xD010102, 16, 0) == 0 && o.r.status == 0xC00000BB);    /* not supported */
    result = 0;
    /* refused: no such adapter, less data than it says, no room for the answer */
    CHECK(oid(9, 0, 1, 4, 0) == NDIS_STATUS_FAILURE);
    CHECK(oid(e, 1, 1, 60, 8) == NDIS_STATUS_FAILURE);
    CHECK(oid(e, 1, 1, 0xFFFFFFFF, 8) == NDIS_STATUS_FAILURE);
    CHECK(net_oid((u8 *)&o, 3, (u8 *)&o, sizeof(o), &got) == NDIS_STATUS_FAILURE);
    /* later: all slots of one adapter in use, the other adapter still answers */
    how = LATER;
    for (i = 0; i < W98NET_REQ_SLOTS; i++)
        CHECK(oid(e, 0, i, 16, 0) == 0 && o.r.state == W98NET_REQ_PENDING && o.r.slot == i);
    CHECK(oid(e, 0, 99, 16, 0) == NDIS_STATUS_RESOURCES && a->count.req_busy == 1);
    how = NOW;
    CHECK(oid(w, 0, 1, 16, 0) == 0 && o.r.state == W98NET_REQ_DONE);
    net_oid_result(a, 2, (u8 *)&o, sizeof(o), &got);
    CHECK(o.r.state == W98NET_REQ_PENDING && got == sizeof(o.r));
    answer(a, 2);
    net_request_done(a, 2, 0);
    net_oid_result(a, 2, (u8 *)&o, sizeof(o), &got);
    CHECK(o.r.state == W98NET_REQ_DONE && got == sizeof(o.r) + 5 && a->rq[2].state == W98NET_REQ_IDLE);
    /* given up: the slot stays NDIS's until NDIS is done */
    net_oid_abandon(a, 0);
    CHECK(a->rq[0].state == W98NET_REQ_ORPHAN);
    CHECK(oid(e, 0, 5, 16, 0) == 0 && o.r.slot == 2);
    net_request_done(a, 0, 0);
    CHECK(a->rq[0].state == W98NET_REQ_IDLE);
    s0 = a->count.req_abandoned;
    net_request_done(a, 1, 0);
    net_oid_abandon(a, 1);                  /* finished just before it was given up */
    CHECK(a->rq[1].state == W98NET_REQ_IDLE && a->count.req_abandoned == s0);
    net_oid_abandon(a, 77);
    net_oid_result(a, 77, (u8 *)&o, sizeof(o), &got);
    CHECK(got == 0);
    /* closed with a request NDIS has not finished: its place is not given out */
    net_close(a);
    CHECK(a->state == W98NET_CLOSED && a->rq[3].state == W98NET_REQ_PENDING);
    CHECK(open_named("0005", &i) == 0 && i != e);
    net_close(net_adapter(i));
    net_request_done(a, 3, 0);
    CHECK(open_named("0005", &i) == 0);
}

static void test_frames(void)
{
    u32 w, e, i;
    u8 f[FRAME_MAX + 8], back[FRAME_MAX];
    struct adapter *a, *b;
    how = NOW; result = 0;
    open_named("0002", &w);
    open_named("0005", &e);
    a = net_adapter(w);
    b = net_adapter(e);
    memset(f, 0x11, sizeof(f));
    CHECK(net_receive(a, f, 14, f + 14, 100, 100) == NDIS_STATUS_NOT_ACCEPTED);     /* not EAPOL */
    f[12] = 0x88; f[13] = 0x8E;
    for (i = 0; i < RXQ_SLOTS - 1; i++) {
        f[0] = (u8)i;
        CHECK(net_receive(a, f, 14, f + 14, 100, 100 - i) == 0);
    }
    CHECK(net_receive(a, f, 14, f + 14, 100, 100) == NDIS_STATUS_NOT_ACCEPTED && a->count.rx_dropped == 1);
    CHECK(net_recv(b, back, sizeof(back)) == 0);        /* not the other adapter's */
    for (i = 0; i < RXQ_SLOTS - 1; i++)
        CHECK(net_recv(a, back, sizeof(back)) == 114 - i && back[0] == i);
    CHECK(net_recv(a, back, sizeof(back)) == 0);
    CHECK(net_receive(a, f, 14, f + 14, 50, 100) == NDIS_STATUS_NOT_ACCEPTED);      /* only part of it is there */
    CHECK(net_receive(a, f, 14, f + 14, FRAME_MAX - 13, FRAME_MAX - 13) == NDIS_STATUS_NOT_ACCEPTED);
    CHECK(net_receive(a, f, 14, f + 14, FRAME_MAX - 14, FRAME_MAX - 14) == 0);
    CHECK(net_receive(a, f, 14, f + 14, 0xFFFFFFFF, 0xFFFFFFFF) == NDIS_STATUS_NOT_ACCEPTED);
    CHECK(net_receive(a, f, 13, f, 1, 1) == NDIS_STATUS_NOT_ACCEPTED);
    CHECK(net_recv(a, back, 20) == 20 && a->count.rx_truncated == 3);

    f[0] = 0x77;
    CHECK(net_send(a, f, 60) == 0 && sent_len == 60 && sent_first == 0x77 && !a->tx_busy[0]);
    CHECK(net_send(a, f, 13) == NDIS_STATUS_FAILURE && net_send(a, f, FRAME_MAX + 1) == NDIS_STATUS_FAILURE);
    how = EARLY;
    CHECK(net_send(a, f, 60) == 0 && !a->tx_busy[0]);
    how = LATER;
    for (i = 0; i < TX_SLOTS; i++)
        CHECK(net_send(a, f, 60) == 0 && a->tx_busy[i]);
    CHECK(net_send(a, f, 60) == NDIS_STATUS_RESOURCES);
    net_sent(a, 1, NDIS_STATUS_FAILURE);
    CHECK(a->count.tx_failed == 1 && net_send(a, f, 60) == 0);
}

/* the same through the calls a program makes */
static void test_calls(void)
{
    union { W98NET_INFO i; W98NET_OPENED o; W98NET_ADAPTER a; W98NET_OID_OUT r; u8 b[2000]; u32 w; } x;
    struct { W98NET_OID_IN h; u32 v; } q;
    W98NET_SLOT s;
    u8 f[104];
    u32 ad, n, bad = W98NET_ADAPTERS, before = (u32)opens;
    how = NOW; result = 0;
#define CALL(code, in, in_len, out_len) net_ioctl(W98NET_IOCTL_##code, (const u8 *)(in), in_len, x.b, out_len, &n)
    net_protocol_status = 0;
    CHECK(CALL(INFO, 0, 0, sizeof(x)) == 0 && n == sizeof(x.i) && x.i.version == W98NET_VERSION && x.i.protocol_status == 0);
    CHECK(CALL(INFO, 0, 0, 3) == ERROR_INSUFFICIENT_BUFFER && n == 0);
    CHECK(CALL(OPEN, "0042", 5, 3) == ERROR_INSUFFICIENT_BUFFER && opens == (int)before);
    CHECK(CALL(OPEN, 0, 0, sizeof(x)) == 0 && x.o.status == NDIS_STATUS_FAILURE);
    CHECK(CALL(OPEN, "0042", 5, sizeof(x)) == 0 && n == sizeof(x.o) && x.o.status == 0);
    ad = (u32)x.o.adapter;
    CHECK(CALL(ADAPTER, &ad, 4, sizeof(x)) == 0 && n == sizeof(x.a) && x.a.state == W98NET_OPEN);
    CHECK(CALL(ADAPTER, &bad, 4, sizeof(x)) == ERROR_INVALID_PARAMETER);
    CHECK(CALL(ADAPTER, &ad, 3, sizeof(x)) == ERROR_INVALID_PARAMETER);
    memset(&q, 0, sizeof(q));
    q.h.adapter = ad; q.h.oid = 0x10114; q.h.length = 8;
    how = LATER;
    CHECK(CALL(OID, &q, sizeof(q.h), sizeof(x)) == 0 && x.r.state == W98NET_REQ_PENDING);
    s.adapter = ad; s.slot = x.r.slot;
    answer(net_adapter(ad), (u32)s.slot);
    net_request_done(net_adapter(ad), (u32)s.slot, 0);
    CHECK(CALL(OID_RESULT, &s, sizeof(s), 3) == ERROR_INSUFFICIENT_BUFFER);     /* not lost */
    CHECK(CALL(OID_RESULT, &s, sizeof(s), sizeof(x)) == 0 && x.r.state == W98NET_REQ_DONE && n == sizeof(x.r) + 5);
    CHECK(CALL(OID, &q, sizeof(q.h), sizeof(x)) == 0);
    CHECK(CALL(OID_ABANDON, &s, sizeof(s), 0) == 0 && net_adapter(ad)->rq[s.slot].state == W98NET_REQ_ORPHAN);
    net_request_done(net_adapter(ad), (u32)s.slot, 0);
    CHECK(CALL(OID_ABANDON, &s, 4, 0) == ERROR_INVALID_PARAMETER);
    s.slot = W98NET_REQ_SLOTS;
    CHECK(CALL(OID_RESULT, &s, sizeof(s), sizeof(x)) == ERROR_INVALID_PARAMETER);
    how = NOW;
    memset(f, 0x33, sizeof(f));
    memcpy(f, &ad, 4);
    sent_len = 0;
    CHECK(CALL(SEND, f, sizeof(f), 0) == ERROR_INSUFFICIENT_BUFFER && sent_len == 0);
    CHECK(CALL(SEND, f, sizeof(f), 4) == 0 && x.w == 0 && sent_len == 100 && sent_first == 0x33);
    CHECK(CALL(SEND, f, 4, 4) == 0 && x.w == NDIS_STATUS_FAILURE);
    CHECK(CALL(RECV, &ad, 4, sizeof(x)) == 0 && n == 0);
    CHECK(CALL(CLOSE, &ad, 4, 0) == 0 && net_adapter(ad)->state == W98NET_CLOSED);
    CHECK(net_ioctl(0x999, 0, 0, x.b, sizeof(x), &n) == ERROR_INVALID_FUNCTION);
    opens = closes = 0;
}

int main(void)
{
    test_calls();
    test_adapters();
    test_requests();
    test_frames();
    CHECK(irqs_off == 0);
    if (fails)
        return printf("%d of %d checks FAILED\n", fails, checks), 1;
    printf("W98NET tests: ok (%d checks)\n", checks);
    return 0;
}
