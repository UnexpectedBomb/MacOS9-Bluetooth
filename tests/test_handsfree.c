/* test_handsfree.c -- the battery level of headphones: the AT conversation and when it starts.
 * The module itself, with BTstack played by the few functions below. */
#include <stdio.h>
#include "../src/bt_handsfree.c"

static int bad, pct, queries, asked, sdpBusy, channels;
static uint32_t due;
static btstack_timer_source_t *timer;
static char sent[2048];
static int sentLen, frame = 127;
static BTAudioShare sh;
static const unsigned char P[6] = { 1, 2, 3, 4, 5, 6 };
static void ok(int c, const char *what) { if (!c) { printf("  FAIL %s\n", what); bad++; } }

unsigned long hal_time_ms(void) { return 1; }
void BT_AvLog(unsigned long c, unsigned long v) { (void)c; (void)v; }
void *BT_AvShareGet(void) { return &sh; }
void BT_BatteryNote(unsigned long hi, unsigned long lo, const unsigned char *b, unsigned short n, unsigned long t)
{ (void)t; ok(hi == 0x010203 && lo == 0x040506 && n == 1, "whose level"); pct = b[0]; }
void btstack_run_loop_set_timer(btstack_timer_source_t *t, uint32_t ms) { (void)t; due = ms; }
void btstack_run_loop_set_timer_handler(btstack_timer_source_t *t, void (*f)(btstack_timer_source_t *)) { t->process = f; }
void btstack_run_loop_add_timer(btstack_timer_source_t *t) { timer = t; }
int  btstack_run_loop_remove_timer(btstack_timer_source_t *t) { (void)t; timer = NULL; return 1; }
uint16_t little_endian_read_16(const uint8_t *b, int at) { return (uint16_t)(b[at] | (b[at + 1] << 8)); }
void reverse_bytes(const uint8_t *s, uint8_t *d, int n) { int i; for (i = 0; i < n; i++) d[i] = s[n - 1 - i]; }
void rfcomm_init(void) {}
uint8_t rfcomm_create_channel(btstack_packet_handler_t h, bd_addr_t a, uint8_t s, uint16_t *cid)
{ (void)h; (void)a; ok(s == 3, "the channel SDP told"); channels++; *cid = 9; return 0; }
uint8_t rfcomm_request_can_send_now_event(uint16_t c) { ok(c == 9, "cid"); asked = 1; return 0; }
uint16_t rfcomm_get_max_frame_size(uint16_t c) { (void)c; return (uint16_t)frame; }
uint8_t rfcomm_send(uint16_t c, uint8_t *b, uint16_t n)
{ (void)c; ok(n <= frame, "frame size"); memcpy(sent + sentLen, b, n); sentLen += n; sent[sentLen] = 0; return 0; }
uint8_t sdp_client_query_rfcomm_channel_and_name_for_service_class_uuid(btstack_packet_handler_t h, bd_addr_t a, uint16_t u)
{ (void)h; (void)a; ok(u == 0x111E, "Hands-Free"); if (sdpBusy) return SDP_QUERY_BUSY; queries++; return 0; }

static void fire(void) { btstack_timer_source_t *t = timer; timer = NULL; if (t) t->process(t); }
static void event(int type, int a, int b)
{
    uint8_t p[32];
    memset(p, 0, sizeof p);
    p[0] = (uint8_t)type; p[1] = 20; p[2] = (uint8_t)a;
    if (type == RFCOMM_EVENT_CHANNEL_OPENED) p[12] = (uint8_t)b;
    HfHandler(HCI_EVENT_PACKET, 0, p, sizeof p);
}
/* Sends `s` in pieces of `cut` bytes and compares the whole answer. */
static void talk(const char *s, int cut, const char *want)
{
    int n = (int)strlen(s), at = 0, k;
    sentLen = 0; sent[0] = 0;
    for (; at < n; at += k) {
        k = n - at < cut ? n - at : cut;
        HfHandler(RFCOMM_DATA_PACKET, 9, (uint8_t *)s + at, (uint16_t)k);
    }
    while (asked) { asked = 0; event(RFCOMM_EVENT_CAN_SEND_NOW, 9, 0); }
    if (strcmp(sent, want) != 0) { printf("  FAIL %s -> [%s]\n", s, sent); bad++; }
}
#define OK "\r\nOK\r\n"

int main(void)
{
    int i;
    sh.state = kAvOpen;
    BT_HfInit();
    BT_HfStart(P);
    ok(timer != NULL && due == kBeginMs, "waits for the sound");
    sdpBusy = 1; fire(); ok(queries == 0 && timer != NULL && due == kAgainMs, "SDP in use: later");
    sdpBusy = 0; fire(); ok(queries == 1, "asks");
    event(SDP_EVENT_QUERY_RFCOMM_SERVICE, 3, 0);
    event(SDP_EVENT_QUERY_COMPLETE, 0, 0);
    ok(channels == 1, "opens the channel");
    event(RFCOMM_EVENT_CHANNEL_OPENED, 0, 9);
    ok(gCid == 9, "open");

    for (i = 1; i < 40; i += 6) {
        talk("AT+BRSF=35\r", i, "\r\n+BRSF: 0\r\n" OK);
        talk("AT+CIND?\r", i, "\r\n+CIND: 1,0,0,0,5,0,5\r\n" OK);
        talk("AT+CMER=3,0,0,1\r", i, OK);
        talk("AT+XAPL=000D-0001-0101,2\r", i, "\r\n+XAPL=iPhone,2\r\n" OK);
        pct = -1; talk("AT+IPHONEACCEV=1,1,8\r", i, OK);
        ok(pct == 90, "the P9A's own message: 90%");
    }
    frame = 23;
    talk("AT+CIND=?\r", 99, "\r\n+CIND: (\"service\",(0,1)),(\"call\",(0,1)),(\"callsetup\",(0-3)),"
         "(\"callheld\",(0-2)),(\"signal\",(0-5)),(\"roam\",(0,1)),(\"battchg\",(0-5))\r\n" OK);
    frame = 127;
    pct = -1; talk("AT+IPHONEACCEV=2,2,1,1,0\r", 99, OK); ok(pct == 10, "after another key");
    pct = -1; talk("AT+IPHONEACCEV=1,2,1\r", 99, OK); ok(pct == -1, "dock state only");
    pct = -1; talk("AT+IPHONEACCEV=99999999999,1\r", 99, OK); ok(pct == -1, "a wrong count");
    pct = -1; talk("AT+IPHONEACCEV=1,1,12\r", 99, OK); ok(pct == -1, "no such level");
    talk("AT+BRSF=319\r", 99, "\r\n+BRSF: 1024\r\n" OK);
    talk("AT+BIND=1,2\r", 99, OK);
    talk("AT+BIND=?\r", 99, "\r\n+BIND: (2)\r\n" OK);
    talk("AT+BIND?\r", 99, "\r\n+BIND: 2,1\r\n" OK);
    pct = -1; talk("AT+BIEV=2,85\r", 99, OK); ok(pct == 85, "HFP 1.7");
    pct = -1; talk("AT+BIEV=1,1\r", 99, OK); ok(pct == -1, "another indicator");
    pct = -1; talk("AT+BIEV=2,300\r", 99, OK); ok(pct == -1, "not a percentage");
    talk("AT+BLDN\r", 99, "\r\nERROR\r\n");
    talk("ATD123;\r", 99, "\r\nERROR\r\n");
    talk("at+vgs=9\r\n", 99, OK);
    talk("AT+CMEE=1\rAT+NREC=0\r", 99, OK OK);
    talk("AT+0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789\r", 7,
         "\r\nERROR\r\n");
    talk("AT+CLCC\r", 99, OK);

    BT_HfStart(P); ok(timer == NULL, "already talking");
    event(RFCOMM_EVENT_CHANNEL_CLOSED, 9, 0); ok(gCid == 0, "closed");
    BT_HfStart(P); BT_HfStop(); ok(timer == NULL, "stopped");
    BT_HfStart(P); sh.state = kAvIdle; i = queries; fire(); ok(queries == i && timer == NULL, "gone: not called");
    sh.state = kAvOpen; sdpBusy = 1; BT_HfStart(P);
    for (i = 0; timer != NULL && i < 50; i++) fire();
    ok(i == kMaxTries, "gives up");
    sdpBusy = 0; BT_HfStart(P); fire(); event(SDP_EVENT_QUERY_COMPLETE, 0, 0);
    ok(gCid == 0 && channels == 1 && timer == NULL, "no Hands-Free: nothing more");

    printf(bad ? "%d checks FAILED\n" : "all hands-free tests passed\n", bad);
    return bad != 0;
}
