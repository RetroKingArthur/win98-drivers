/* test_reasm.c - host test: HCI packet reassembly */
#include <stdio.h>
#include <string.h>
#include "w98bt_api.h"
#include "bt_reasm.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static unsigned char got[16][1200];
static unsigned got_len[16], ngot;

static void emit(void *ctx, unsigned char type, const unsigned char *p, unsigned n)
{
    (void)ctx;
    (void)type;
    if (ngot < 16) {
        memcpy(got[ngot], p, n);
        got_len[ngot++] = n;
    }
}

/* feed a stream in chunks of a given size */
static void feed_chunked(struct bt_reasm *r, const unsigned char *s, unsigned n, unsigned chunk)
{
    unsigned i;
    for (i = 0; i < n; i += chunk)
        bt_reasm_feed(r, s + i, n - i < chunk ? n - i : chunk, emit, 0);
}

static void test_reasm(void)
{
    struct bt_reasm r;
    unsigned char s[600];
    unsigned n = 0, chunk, i;

    /* event 1: Command Complete for Reset (6 bytes); event 2: 64 bytes total
     * (an exact multiple of a 16/64-byte endpoint); event 3: no parameters */
    unsigned char e1[] = { 0x0E, 0x04, 0x01, 0x03, 0x0C, 0x00 };
    memcpy(s + n, e1, sizeof(e1));
    n += sizeof(e1);
    s[n] = 0x2F;
    s[n + 1] = 62;
    for (i = 0; i < 62; i++)
        s[n + 2 + i] = (unsigned char)i;
    n += 64;
    s[n++] = 0x10;
    s[n++] = 0x00;

    for (chunk = 1; chunk <= 70; chunk++) {
        ngot = 0;
        bt_reasm_init(&r, W98BT_PKT_EVENT);
        feed_chunked(&r, s, n, chunk);
        CHECK(ngot == 3);
        CHECK(got_len[0] == 6 && memcmp(got[0], e1, 6) == 0);
        CHECK(got_len[1] == 64 && got[1][0] == 0x2F && got[1][63] == 61);
        CHECK(got_len[2] == 2 && got[2][0] == 0x10);
        CHECK(r.len == 0 && r.bad == 0);
    }

    /* ACL: handle 0x002A, 300 bytes, then a 4-byte one, fed in 64-byte USB packets */
    n = 0;
    s[n++] = 0x2A;
    s[n++] = 0x20;
    s[n++] = 300 & 0xFF;
    s[n++] = 300 >> 8;
    for (i = 0; i < 300; i++)
        s[n++] = (unsigned char)(i * 7);
    s[n++] = 0x2A;
    s[n++] = 0x10;
    s[n++] = 4;
    s[n++] = 0;
    s[n++] = 0xA1;
    s[n++] = 0x02;
    s[n++] = 0x05;
    s[n++] = 0xFB;
    ngot = 0;
    bt_reasm_init(&r, W98BT_PKT_ACL);
    feed_chunked(&r, s, n, 64);
    CHECK(ngot == 2);
    CHECK(got_len[0] == 304 && got[0][303] == (unsigned char)(299 * 7));
    CHECK(got_len[1] == 8 && got[1][4] == 0xA1 && got[1][7] == 0xFB);

    /* impossible ACL length: dropped, next transfer starts fresh */
    ngot = 0;
    bt_reasm_init(&r, W98BT_PKT_ACL);
    {
        unsigned char bad[] = { 0x2A, 0x20, 0xFF, 0xFF, 1, 2, 3 };
        unsigned char good[] = { 0x2A, 0x20, 0x01, 0x00, 0x55 };
        bt_reasm_feed(&r, bad, sizeof(bad), emit, 0);
        bt_reasm_feed(&r, good, sizeof(good), emit, 0);
    }
    CHECK(r.bad == 1);
    CHECK(ngot == 1 && got_len[0] == 5 && got[0][4] == 0x55);
}

int main(void)
{
    test_reasm();
    if (fails)
        return 1;
    puts("packet reassembly tests: ok");
    return 0;
}
