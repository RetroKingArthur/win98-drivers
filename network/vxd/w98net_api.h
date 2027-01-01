/* w98net_api.h - DeviceIoControl interface of W98NET.VXD, the way from a
 * program to the network drivers (Wi-Fi and Ethernet) of Windows 98.
 *
 * The VxD knows no chip and no kind of card. A program opens an adapter by
 * its Class\Net key name ("0002") and gets a number for it; every other
 * call names the adapter by that number. What the driver can do, the
 * program finds out by asking it (an OID it does not know fails).
 *
 * The same file is in win98-drivers (network/vxd/) and in win98-apps
 * (network/drivers/). */
#ifndef W98NET_API_H
#define W98NET_API_H

/* a later version keeps these calls and may add others */
#define W98NET_VERSION          1

#define W98NET_IOCTL_INFO        0x201  /* out: W98NET_INFO */
#define W98NET_IOCTL_OPEN        0x202  /* in: key name, out: W98NET_OPENED. An adapter that is
                                           open already is given again, with its number */
#define W98NET_IOCTL_CLOSE       0x203  /* in: DWORD adapter */
#define W98NET_IOCTL_ADAPTER     0x204  /* in: DWORD adapter, out: W98NET_ADAPTER */
#define W98NET_IOCTL_OID         0x205  /* in: W98NET_OID_IN + data, out: W98NET_OID_OUT + data */
#define W98NET_IOCTL_OID_RESULT  0x206  /* in: W98NET_SLOT, out: W98NET_OID_OUT + data */
#define W98NET_IOCTL_OID_ABANDON 0x207  /* in: W98NET_SLOT - result no longer wanted */
#define W98NET_IOCTL_SEND        0x208  /* in: DWORD adapter + Ethernet frame, out: DWORD status */
#define W98NET_IOCTL_RECV        0x209  /* in: DWORD adapter, out: next queued EAPOL frame (0 bytes = none) */

#define W98NET_ADAPTERS      4          /* open at the same time */
#define W98NET_REQ_SLOTS     4          /* requests under way, for each adapter */
#define W98NET_OID_MAX       (32 * 1024)

/* adapter state */
#define W98NET_CLOSED    0
#define W98NET_OPENING   1
#define W98NET_OPEN      2
#define W98NET_FAILED    3
#define W98NET_CLOSING   4

/* OID request state */
#define W98NET_REQ_IDLE     0
#define W98NET_REQ_PENDING  1
#define W98NET_REQ_DONE     2
#define W98NET_REQ_ORPHAN   3           /* abandoned by the program, still owned by NDIS */

typedef struct {
    unsigned long version;
    unsigned long protocol_status;      /* NdisRegisterProtocol's result */
} W98NET_INFO;

typedef struct {
    unsigned long adapter;              /* its number; valid if status is not an error */
    unsigned long status;               /* NDIS status: 0, or 103h (not open yet: ask W98NET_IOCTL_ADAPTER) */
} W98NET_OPENED;

typedef struct {
    unsigned long state;                /* W98NET_CLOSED ... */
    unsigned long open_status;          /* NDIS status of the last open */
    unsigned long rx_eapol;
    unsigned long rx_dropped;           /* queue full */
    unsigned long rx_truncated;         /* lookahead shorter than the frame */
    unsigned long tx_frames;
    unsigned long tx_failed;
    unsigned long last_indication;      /* last NDIS status indication */
    unsigned long req_total;            /* requests handed to NDIS */
    unsigned long req_pended;           /* ... that it did not finish at once */
    unsigned long req_completed;        /* ... and finished later */
    unsigned long req_abandoned;        /* requests the program gave up on */
    unsigned long req_busy;             /* refused: all slots in use */
} W98NET_ADAPTER;

typedef struct {
    unsigned long adapter;
    unsigned long set;                  /* 0 = query, 1 = set */
    unsigned long oid;
    unsigned long length;               /* data length (set) or buffer size (query) */
} W98NET_OID_IN;

typedef struct {
    unsigned long adapter, slot;
} W98NET_SLOT;

typedef struct {
    unsigned long slot;                 /* for OID_RESULT / OID_ABANDON */
    unsigned long state;                /* W98NET_REQ_* */
    unsigned long status;               /* NDIS status when done */
    unsigned long written;              /* bytes written (query) or read (set) */
    unsigned long needed;
} W98NET_OID_OUT;

#endif
