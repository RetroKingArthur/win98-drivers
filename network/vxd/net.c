/* net.c - see net.h. Nothing here waits: what NDIS finishes later, the
 * program asks for again. The ..._done calls come from NDIS's callbacks, at
 * any time, also before the os_ call that started the work has returned. */
#include "net.h"

static struct adapter adapters[W98NET_ADAPTERS];
u32 net_protocol_status = NDIS_STATUS_FAILURE;

static void copy(void *d, const void *s, u32 n)
{
    u8 *a = d;
    const u8 *b = s;
    while (n--)
        *a++ = *b++;
}

static void zero(void *d, u32 n)
{
    u8 *a = d;
    while (n--)
        *a++ = 0;
}

static int same_name(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

struct adapter *net_adapter(u32 index)
{
    return index < W98NET_ADAPTERS ? &adapters[index] : 0;
}

/* ---------------------------------------------------------- adapters */

/* nothing of an earlier use is under way any more: no request NDIS still
 * owns and no frame on its way out */
static int is_free(const struct adapter *a)
{
    int i;
    if (a->state != W98NET_CLOSED && a->state != W98NET_FAILED)
        return 0;
    for (i = 0; i < W98NET_REQ_SLOTS; i++)
        if (a->rq[i].state == W98NET_REQ_PENDING || a->rq[i].state == W98NET_REQ_ORPHAN)
            return 0;
    for (i = 0; i < TX_SLOTS; i++)
        if (a->tx_busy[i])
            return 0;
    return 1;
}

u32 net_open(const char *name, u32 len, u32 *index)
{
    char key[NAME_MAX];
    struct adapter *a = 0;
    u32 i, f, st;

    for (i = 0; i < len && i < NAME_MAX - 1 && name[i]; i++)
        key[i] = name[i];
    if (i == 0 || i == NAME_MAX - 1)
        return NDIS_STATUS_FAILURE;
    key[i] = 0;

    f = os_irq_save();
    for (i = 0; i < W98NET_ADAPTERS; i++) {
        struct adapter *b = &adapters[i];
        if (b->state != W98NET_CLOSED && b->state != W98NET_FAILED && same_name(b->name, key)) {
            st = b->state == W98NET_OPEN ? NDIS_STATUS_SUCCESS
               : b->state == W98NET_OPENING ? NDIS_STATUS_PENDING : NDIS_STATUS_RESOURCES;  /* closing */
            os_irq_restore(f);
            *index = i;
            return st;
        }
    }
    for (i = 0; i < W98NET_ADAPTERS && !a; i++)
        if (is_free(&adapters[i])) {
            a = &adapters[i];
            a->index = i;
            a->state = W98NET_OPENING;
            a->open_status = NDIS_STATUS_PENDING;
        }
    os_irq_restore(f);
    if (!a)
        return NDIS_STATUS_RESOURCES;
    *index = a->index;
    copy(a->name, key, sizeof(key));
    zero(&a->count, sizeof(a->count));
    a->rx_head = a->rx_tail = 0;
    for (i = 0; i < W98NET_REQ_SLOTS; i++)
        a->rq[i].state = W98NET_REQ_IDLE;
    if (!os_prepare(a)) {
        net_open_done(a, NDIS_STATUS_RESOURCES);
        return NDIS_STATUS_RESOURCES;
    }
    st = os_open(a);
    if (st != NDIS_STATUS_PENDING)
        net_open_done(a, st);
    return st;
}

void net_open_done(struct adapter *a, u32 status)
{
    a->open_status = status;
    a->state = status == NDIS_STATUS_SUCCESS ? W98NET_OPEN : W98NET_FAILED;
}

void net_close(struct adapter *a)
{
    u32 f = os_irq_save(), was = a->state;
    if (was == W98NET_OPEN)
        a->state = W98NET_CLOSING;
    os_irq_restore(f);
    if (was == W98NET_OPEN && os_close(a) != NDIS_STATUS_PENDING)
        net_close_done(a);
}

void net_close_done(struct adapter *a)
{
    a->state = W98NET_CLOSED;
}

/* ---------------------------------------------------------- requests */

/* a slot's result for the program; a finished slot is free again */
void net_oid_result(struct adapter *a, u32 slot, u8 *out, u32 out_len, u32 *returned)
{
    W98NET_OID_OUT r;
    struct request *q;
    u32 n = 0, f;
    *returned = 0;
    if (slot >= W98NET_REQ_SLOTS || out_len < sizeof(r))
        return;
    q = &a->rq[slot];
    f = os_irq_save();
    r.slot = slot;
    r.state = q->state;
    r.status = q->status;
    r.written = q->done;
    r.needed = q->needed;
    os_irq_restore(f);
    copy(out, &r, sizeof(r));
    if (r.state == W98NET_REQ_DONE) {
        if (!q->set) {
            n = q->done < q->len ? q->done : q->len;
            if (n > out_len - sizeof(r))
                n = out_len - sizeof(r);
            copy(out + sizeof(r), q->buf, n);
        }
        q->state = W98NET_REQ_IDLE;
    }
    *returned = sizeof(r) + n;
}

u32 net_oid(const u8 *in, u32 in_len, u8 *out, u32 out_len, u32 *returned)
{
    W98NET_OID_IN h;
    struct adapter *a;
    struct request *q = 0;
    u32 i, f, st;
    *returned = 0;
    if (in_len < sizeof(h) || out_len < sizeof(W98NET_OID_OUT))
        return NDIS_STATUS_FAILURE;
    copy(&h, in, sizeof(h));
    a = net_adapter(h.adapter);
    if (!a || a->state != W98NET_OPEN)
        return NDIS_STATUS_FAILURE;
    if (h.length > W98NET_OID_MAX)
        h.length = W98NET_OID_MAX;
    if (h.set && in_len - sizeof(h) < h.length)
        return NDIS_STATUS_FAILURE;
    f = os_irq_save();
    for (i = 0; i < W98NET_REQ_SLOTS; i++)
        if (a->rq[i].state == W98NET_REQ_IDLE) {
            q = &a->rq[i];
            q->state = W98NET_REQ_PENDING;
            break;
        }
    os_irq_restore(f);
    if (!q) {
        a->count.req_busy++;
        return NDIS_STATUS_RESOURCES;
    }
    q->set = h.set ? 1 : 0;
    q->oid = h.oid;
    q->len = h.length;
    q->status = NDIS_STATUS_PENDING;
    q->done = q->needed = 0;
    if (h.set)
        copy(q->buf, in + sizeof(h), h.length);
    else
        zero(q->buf, h.length);
    a->count.req_total++;
    st = os_request(a, i);
    if (st == NDIS_STATUS_PENDING) {
        a->count.req_pended++;
    } else {
        q->status = st;
        q->state = W98NET_REQ_DONE;
    }
    net_oid_result(a, i, out, out_len, returned);
    return NDIS_STATUS_SUCCESS;
}

void net_request_done(struct adapter *a, u32 slot, u32 status)
{
    struct request *q = &a->rq[slot];
    a->count.req_completed++;
    if (q->state == W98NET_REQ_ORPHAN) {
        q->state = W98NET_REQ_IDLE;         /* nobody waits for it any more */
    } else {
        q->status = status;
        q->state = W98NET_REQ_DONE;
    }
}

void net_oid_abandon(struct adapter *a, u32 slot)
{
    u32 f;
    if (slot >= W98NET_REQ_SLOTS)
        return;
    f = os_irq_save();
    if (a->rq[slot].state == W98NET_REQ_PENDING) {
        a->rq[slot].state = W98NET_REQ_ORPHAN;
        a->count.req_abandoned++;
    } else if (a->rq[slot].state == W98NET_REQ_DONE)
        a->rq[slot].state = W98NET_REQ_IDLE;
    os_irq_restore(f);
}

/* ------------------------------------------------------------ frames */

u32 net_send(struct adapter *a, const u8 *frame, u32 len)
{
    u32 i, f, st;
    if (a->state != W98NET_OPEN || len < 14 || len > FRAME_MAX)
        return NDIS_STATUS_FAILURE;
    f = os_irq_save();
    for (i = 0; i < TX_SLOTS && a->tx_busy[i]; i++)
        ;
    if (i < TX_SLOTS)
        a->tx_busy[i] = 1;
    os_irq_restore(f);
    if (i == TX_SLOTS)
        return NDIS_STATUS_RESOURCES;
    copy(a->tx_mem + i * FRAME_MAX, frame, len);
    a->count.tx_frames++;
    st = os_send(a, i, len);
    if (st == NDIS_STATUS_PENDING)
        return NDIS_STATUS_SUCCESS;
    net_sent(a, i, st);
    return st;
}

void net_sent(struct adapter *a, u32 slot, u32 status)
{
    if (status != NDIS_STATUS_SUCCESS)
        a->count.tx_failed++;
    a->tx_busy[slot] = 0;
}

u32 net_receive(struct adapter *a, const u8 *hdr, u32 hdr_len, const u8 *data, u32 have, u32 len)
{
    u32 next;
    u8 *slot;
    if (a->state != W98NET_OPEN || hdr_len < 14 || hdr[12] != 0x88 || hdr[13] != 0x8E)
        return NDIS_STATUS_NOT_ACCEPTED;
    if (have < len || hdr_len > FRAME_MAX || len > FRAME_MAX - hdr_len) {
        a->count.rx_truncated++;
        return NDIS_STATUS_NOT_ACCEPTED;
    }
    next = (a->rx_head + 1) % RXQ_SLOTS;
    if (next == a->rx_tail) {
        a->count.rx_dropped++;
        return NDIS_STATUS_NOT_ACCEPTED;
    }
    slot = a->rx_mem + a->rx_head * FRAME_MAX;
    copy(slot, hdr, hdr_len);
    copy(slot + hdr_len, data, len);
    a->rx_len[a->rx_head] = hdr_len + len;
    a->rx_head = next;
    a->count.rx_eapol++;
    return NDIS_STATUS_SUCCESS;
}

u32 net_recv(struct adapter *a, u8 *out, u32 out_len)
{
    u32 f = os_irq_save(), n = 0;
    if (a->rx_tail != a->rx_head) {
        n = a->rx_len[a->rx_tail];
        if (n > out_len)
            n = out_len;
        copy(out, a->rx_mem + a->rx_tail * FRAME_MAX, n);
        a->rx_tail = (a->rx_tail + 1) % RXQ_SLOTS;
    }
    os_irq_restore(f);
    return n;
}

/* ------------------------------------------- the calls of w98net_api.h */

static u32 give(u8 *out, u32 out_len, const void *what, u32 size, u32 *returned)
{
    if (out_len < size)
        return ERROR_INSUFFICIENT_BUFFER;
    copy(out, what, size);
    *returned = size;
    return 0;
}

u32 net_ioctl(u32 code, const u8 *in, u32 in_len, u8 *out, u32 out_len, u32 *returned)
{
    struct adapter *a = 0;
    W98NET_SLOT s;
    u32 id;

    *returned = 0;
    switch (code) {                     /* these name an adapter first */
    case W98NET_IOCTL_CLOSE:
    case W98NET_IOCTL_ADAPTER:
    case W98NET_IOCTL_SEND:
    case W98NET_IOCTL_RECV:
        if (in_len < 4)
            return ERROR_INVALID_PARAMETER;
        copy(&id, in, 4);
        if (!(a = net_adapter(id)))
            return ERROR_INVALID_PARAMETER;
        break;
    case W98NET_IOCTL_OID_RESULT:       /* and a slot */
    case W98NET_IOCTL_OID_ABANDON:
        if (in_len < sizeof(s))
            return ERROR_INVALID_PARAMETER;
        copy(&s, in, sizeof(s));
        if (!(a = net_adapter((u32)s.adapter)) || s.slot >= W98NET_REQ_SLOTS)
            return ERROR_INVALID_PARAMETER;
        break;
    }

    switch (code) {
    case W98NET_IOCTL_INFO: {
        W98NET_INFO i;
        i.version = W98NET_VERSION;
        i.protocol_status = net_protocol_status;
        return give(out, out_len, &i, sizeof(i), returned);
    }
    case W98NET_IOCTL_OPEN: {
        W98NET_OPENED o;
        if (out_len < sizeof(o))        /* before anything is opened */
            return ERROR_INSUFFICIENT_BUFFER;
        id = 0xFFFFFFFF;
        o.status = net_open((const char *)in, in_len, &id);
        o.adapter = id;
        return give(out, out_len, &o, sizeof(o), returned);
    }
    case W98NET_IOCTL_CLOSE:
        net_close(a);
        return 0;
    case W98NET_IOCTL_ADAPTER: {
        W98NET_ADAPTER i;
        copy(&i, &a->count, sizeof(i));
        i.state = a->state;
        i.open_status = a->open_status;
        return give(out, out_len, &i, sizeof(i), returned);
    }
    case W98NET_IOCTL_OID:
        return net_oid(in, in_len, out, out_len, returned) == NDIS_STATUS_SUCCESS ? 0 : ERROR_GEN_FAILURE;
    case W98NET_IOCTL_OID_RESULT:
        if (out_len < sizeof(W98NET_OID_OUT))
            return ERROR_INSUFFICIENT_BUFFER;
        net_oid_result(a, (u32)s.slot, out, out_len, returned);
        return 0;
    case W98NET_IOCTL_OID_ABANDON:
        net_oid_abandon(a, (u32)s.slot);
        return 0;
    case W98NET_IOCTL_SEND:
        if (out_len < 4)                /* before anything is sent */
            return ERROR_INSUFFICIENT_BUFFER;
        id = net_send(a, in + 4, in_len - 4);
        return give(out, out_len, &id, 4, returned);
    case W98NET_IOCTL_RECV:
        *returned = net_recv(a, out, out_len);
        return 0;
    }
    return ERROR_INVALID_FUNCTION;
}
