/* net.h - W98NET.VXD in two halves.
 *
 *   net.c      which adapters are open, their requests, and the frames that
 *              wait; plain C, tested on the build machine (tests/test_net.c)
 *   --------------------------------------------------------------- net.h
 *   w98net.c   Windows 98: NDIS, its structures, and the VxD itself
 *
 * net.c is included by w98net.c (tools/mkvxd.py links one object). */
#ifndef NET_H
#define NET_H
#include "w98net_api.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;       /* 4 bytes on the build machine too */

#define NDIS_STATUS_SUCCESS       0x00000000u
#define NDIS_STATUS_PENDING       0x00000103u
#define NDIS_STATUS_NOT_ACCEPTED  0x00010003u
#define NDIS_STATUS_FAILURE       0xC0000001u
#define NDIS_STATUS_RESOURCES     0xC000009Au

#define RXQ_SLOTS   16
#define TX_SLOTS    4
#define FRAME_MAX   1600
#define NAME_MAX    64

struct request {
    u8 *buf;                    /* W98NET_OID_MAX bytes */
    u32 state, status, len;     /* len: of the program's data or buffer */
    u32 set, oid;
    u32 done, needed;           /* filled by the Windows half before net_request_done */
};

struct adapter {
    u32 index, state, open_status;
    char name[NAME_MAX];        /* the Class\Net key it was opened by */
    struct request rq[W98NET_REQ_SLOTS];
    u8 *rx_mem;                 /* RXQ_SLOTS * FRAME_MAX */
    u32 rx_len[RXQ_SLOTS], rx_head, rx_tail;
    u8 *tx_mem;                 /* TX_SLOTS * FRAME_MAX */
    u32 tx_busy[TX_SLOTS];
    W98NET_ADAPTER count;       /* its counters */
};

/* ---- what the Windows half does for net.c */
u32 os_irq_save(void);
void os_irq_restore(u32 f);
/* the adapter's memory and packets, the first time its slot is used; 0 = none left */
int os_prepare(struct adapter *a);
/* these return an NDIS status. NDIS_STATUS_PENDING: net_open_done,
 * net_close_done, net_request_done or net_sent is called later, or has been */
u32 os_open(struct adapter *a);
u32 os_close(struct adapter *a);
u32 os_request(struct adapter *a, u32 slot);
u32 os_send(struct adapter *a, u32 slot, u32 len);

/* ---- what net.c does for the Windows half */
extern u32 net_protocol_status;                 /* NdisRegisterProtocol's result */
/* one call of w98net_api.h. Returns 0 or a Win32 error code */
#define ERROR_INVALID_FUNCTION      1
#define ERROR_GEN_FAILURE           31
#define ERROR_INVALID_PARAMETER     87
#define ERROR_INSUFFICIENT_BUFFER   122
u32 net_ioctl(u32 code, const u8 *in, u32 in_len, u8 *out, u32 out_len, u32 *returned);
struct adapter *net_adapter(u32 index);         /* 0 if there is none */
u32 net_open(const char *name, u32 len, u32 *index);
void net_open_done(struct adapter *a, u32 status);
void net_close(struct adapter *a);
void net_close_done(struct adapter *a);
/* out: W98NET_OID_OUT and data */
u32 net_oid(const u8 *in, u32 in_len, u8 *out, u32 out_len, u32 *returned);
void net_oid_result(struct adapter *a, u32 slot, u8 *out, u32 out_len, u32 *returned);
void net_oid_abandon(struct adapter *a, u32 slot);
void net_request_done(struct adapter *a, u32 slot, u32 status);
u32 net_send(struct adapter *a, const u8 *frame, u32 len);
void net_sent(struct adapter *a, u32 slot, u32 status);
/* a frame from the card: keeps EAPOL (0x888E), refuses the rest */
u32 net_receive(struct adapter *a, const u8 *hdr, u32 hdr_len, const u8 *data, u32 have, u32 len);
u32 net_recv(struct adapter *a, u8 *out, u32 out_len);

#endif
