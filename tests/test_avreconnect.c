/* test_avreconnect.c -- when the driver calls lost headphones back, and when it does not.
 * The module itself, with BTstack played by the few functions below. */
#include <stdio.h>
#include "../src/bt_a2dp.c"

static int bad, calls, busy;
static unsigned long now;
static uint32_t due;
static btstack_timer_source_t *timer;
static const unsigned char P[6] = { 1, 2, 3, 4, 5, 6 }, Q[6] = { 9, 9, 9, 9, 9, 9 };
static void ok(int c, const char *what) { if (!c) { printf("  FAIL %s\n", what); bad++; } }

unsigned long hal_time_ms(void) { return now; }
unsigned long BT_AvMicros(void) { return 0; }
int  BT_ScanOrPairing(void) { return busy; }
void BT_DeferRequest(void) {}
void BT_HfInit(void) {}
void BT_RcInit(void) {}
void BT_RcStart(const unsigned char *a) { (void)a; }
void BT_RcStop(void) {}
void BT_HfStart(const unsigned char *a) { (void)a; }
void BT_HfStop(void) {}
void BT_LinkCmdEnqueue(unsigned char c, unsigned long h) { (void)c; (void)h; }
HCI_STATE hci_get_state(void) { return HCI_STATE_WORKING; }
uint16_t little_endian_read_16(const uint8_t *b, int at) { return (uint16_t)(b[at] | (b[at + 1] << 8)); }
void reverse_bytes(const uint8_t *s, uint8_t *d, int n) { int i; for (i = 0; i < n; i++) d[i] = s[n - 1 - i]; }
uint16_t l2cap_max_mtu(void) { return 1000; }
void btstack_run_loop_set_timer(btstack_timer_source_t *t, uint32_t ms) { (void)t; due = ms; }
void btstack_run_loop_set_timer_handler(btstack_timer_source_t *t, void (*f)(btstack_timer_source_t *)) { t->process = f; }
void btstack_run_loop_add_timer(btstack_timer_source_t *t) { timer = t; }
int  btstack_run_loop_remove_timer(btstack_timer_source_t *t) { (void)t; timer = NULL; return 1; }
uint8_t a2dp_source_establish_stream(bd_addr_t a, uint16_t *cid) { (void)a; calls++; *cid = 7; return 0; }
uint8_t a2dp_source_disconnect(uint16_t c) { (void)c; return 0; }
uint8_t a2dp_source_start_stream(uint16_t c, uint8_t s) { (void)c; (void)s; return 0; }
uint8_t a2dp_source_pause_stream(uint16_t c, uint8_t s) { (void)c; (void)s; return 0; }
void a2dp_source_stream_endpoint_request_can_send_now(uint16_t c, uint8_t s) { (void)c; (void)s; }
int  a2dp_max_media_payload_size(uint16_t c, uint8_t s) { (void)c; (void)s; return 660; }
uint8_t a2dp_source_stream_send_media_payload_rtp(uint16_t c, uint8_t s, uint8_t m, uint32_t t, uint8_t *p, uint16_t n)
{ (void)c; (void)s; (void)m; (void)t; (void)p; (void)n; return 0; }
void a2dp_source_init(void) {}
void a2dp_source_register_packet_handler(btstack_packet_handler_t h) { (void)h; }
avdtp_stream_endpoint_t *a2dp_source_create_stream_endpoint(avdtp_media_type_t t, avdtp_media_codec_type_t c,
    const uint8_t *a, uint16_t n, uint8_t *b, uint16_t m)
{ (void)t; (void)c; (void)a; (void)n; (void)b; (void)m; return NULL; }
void avdtp_set_preferred_sampling_frequency(avdtp_stream_endpoint_t *e, uint32_t f) { (void)e; (void)f; }
void avdtp_set_preferred_channel_mode(avdtp_stream_endpoint_t *e, uint8_t m) { (void)e; (void)m; }
uint8_t avdtp_local_seid(const avdtp_stream_endpoint_t *e) { (void)e; return 1; }

static void fire(void)
{
    btstack_timer_source_t *t = timer;
    timer = NULL;
    if (t != NULL) t->process(t);
}

static void event(int code, int status, const unsigned char *a)
{
    uint8_t p[32];
    int i;
    memset(p, 0, sizeof p);
    p[0] = HCI_EVENT_A2DP_META; p[1] = 30; p[2] = (uint8_t)code; p[3] = 7;
    if (code == A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED) {
        for (i = 0; i < 6; i++) p[5 + i] = a[5 - i];
        p[11] = 0x2A; p[13] = (uint8_t)status;
    } else if (code == A2DP_SUBEVENT_STREAM_ESTABLISHED) {
        for (i = 0; i < 6; i++) p[5 + i] = a[5 - i];
        p[13] = (uint8_t)status;
    }
    Handler(HCI_EVENT_PACKET, 0, p, sizeof p);
}
static void opened(const unsigned char *a)
{
    event(A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED, 0, a);
    event(A2DP_SUBEVENT_STREAM_ESTABLISHED, 0, a);
}
static void failed(void)
{
    event(A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED, 4, P);
    event(A2DP_SUBEVENT_STREAM_ESTABLISHED, 4, P);
}
static void lost(int reason, int downFirst)
{
    if (downFirst) BT_AvLinkDown(0x2A, (unsigned char)reason);
    event(A2DP_SUBEVENT_STREAM_RELEASED, 0, P);
    event(A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED, 0, P);
    if (!downFirst) BT_AvLinkDown(0x2A, (unsigned char)reason);
}
static void start(void)
{
    BT_AvForget(gSh.hi, gSh.lo);
    timer = NULL; gTimerOn = 0; gBack = 0; gOpen = 0; gSh.state = kAvIdle;
    calls = busy = 0;
    opened(P);
    ok(gOpen && gSh.state == kAvOpen, "opened");
}

int main(void)
{
    static const int waits[] = { 1, 2, 4, 8, 16, 32, 64 };
    unsigned long hi = 0x010203, lo = 0x040506;
    int i, order;

    for (order = 0; order < 2; order++) {
        start(); lost(8, order);
        for (i = 0; i < 7; i++) {
            ok(timer != NULL && due == (uint32_t)waits[i] * 1000, "the wait");
            ok(gSh.state == kAvIdle, "idle between calls");
            fire();
            ok(calls == i + 1, "a call after each wait");
            failed();
        }
        ok(timer == NULL && gBack == 0 && gSh.state == kAvIdle, "gives up after seven");
    }

    start(); lost(8, 1); fire(); failed(); fire(); opened(P);
    ok(gOpen && gBack == 0 && timer == NULL, "back again");
    lost(8, 1);
    ok(due == 1000, "lost again: from the first wait");

    start(); lost(0x13, 1); ok(timer == NULL, "switched off: not called");
    start(); lost(0x16, 0); ok(timer == NULL, "closed by us: not called");
    start(); BT_AvLinkDown(0x2B, 8); ok(timer == NULL, "another device's link");

    start(); lost(8, 1); fire(); failed(); BT_AvForget(hi, lo);
    ok(timer == NULL && gBack == 0, "Disconnect while waiting ends it");
    start(); lost(8, 1); fire(); BT_AvForget(hi, lo); failed();
    ok(timer == NULL && gSh.state == kAvIdle, "Disconnect during a call ends it");

    start(); lost(8, 1); fire(); failed(); BT_AvLinkUp(P);
    ok(timer != NULL && due == kAfterLinkMs && gBack != 0, "it calls us meanwhile");
    fire(); opened(P); ok(gOpen && gBack == 0, "and opens");

    start(); lost(8, 1); fire(); failed(); BT_AvLinkUp(Q);
    ok(gBack == 0 && memcmp(gAddr, Q, 6) == 0, "another device takes over");
    fire(); failed(); ok(timer == NULL, "and gets its one try");

    start(); lost(8, 1); busy = 1; fire();
    ok(calls == 0 && due == 2000 && timer != NULL, "a scan skips a turn");

    start(); lost(8, 1); fire(); failed(); (void)BT_AvStop();
    ok(timer != NULL && gBack != 0, "closing Sound Test does not end it");
    ok(BT_AvTest(hi, lo) == 0 && gBack == 0 && gSh.state == kAvConnecting && timer == NULL, "Play calls at once");

    printf(bad ? "%d checks FAILED\n" : "all reconnection tests passed\n", bad);
    return bad != 0;
}
