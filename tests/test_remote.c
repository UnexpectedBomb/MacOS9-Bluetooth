/* test_remote.c -- the buttons on headphones: what is answered and what it does. */
#include <stdio.h>
#include "../src/bt_remote.c"

static int bad, keys, player, asked, calls, declined, accepted;
static uint8_t got[8][64]; static int gotLen[8], nGot, refuse;
static btstack_timer_source_t *timer;
static BTAudioShare sh;
static const unsigned char P[6] = { 1, 2, 3, 4, 5, 6 };
static void ok(int c, const char *what) { if (!c) { printf("  FAIL %s\n", what); bad++; } }

void BT_AvLog(unsigned long c, unsigned long v) { (void)c; (void)v; }
void *BT_AvShareGet(void) { return &sh; }
void BT_MediaKeyPressed(unsigned char b) { keys |= b; }
void BT_PlayerAsk(unsigned long w) { player |= (int)w; }
gap_security_level_t gap_get_security_level(void) { return LEVEL_2; }
void btstack_run_loop_set_timer(btstack_timer_source_t *t, uint32_t ms) { (void)t; (void)ms; }
void btstack_run_loop_set_timer_handler(btstack_timer_source_t *t, void (*f)(btstack_timer_source_t *)) { t->process = f; }
void btstack_run_loop_add_timer(btstack_timer_source_t *t) { timer = t; }
int  btstack_run_loop_remove_timer(btstack_timer_source_t *t) { (void)t; timer = NULL; return 1; }
uint16_t little_endian_read_16(const uint8_t *b, int at) { return (uint16_t)(b[at] | (b[at + 1] << 8)); }
void reverse_bytes(const uint8_t *s, uint8_t *d, int n) { int i; for (i = 0; i < n; i++) d[i] = s[n - 1 - i]; }
uint8_t l2cap_register_service(btstack_packet_handler_t h, uint16_t psm, uint16_t mtu, gap_security_level_t l)
{ (void)h; (void)mtu; (void)l; ok(psm == 0x17, "PSM"); return 0; }
uint8_t l2cap_create_channel(btstack_packet_handler_t h, bd_addr_t a, uint16_t psm, uint16_t mtu, uint16_t *cid)
{ (void)h; (void)mtu; ok(psm == 0x17 && memcmp(a, P, 6) == 0, "whom we call"); calls++; *cid = 0x41; return 0; }
void l2cap_accept_connection(uint16_t c) { (void)c; accepted++; }
void l2cap_decline_connection(uint16_t c) { (void)c; declined++; }
uint8_t l2cap_request_can_send_now_event(uint16_t c) { (void)c; asked = 1; return 0; }
uint8_t l2cap_send(uint16_t c, const uint8_t *d, uint16_t n)
{ (void)c; if (refuse) { refuse--; return 1; } memcpy(got[nGot], d, n); gotLen[nGot++] = n; return 0; }

static void event(int type, int cid, int status)
{
    uint8_t p[40];
    memset(p, 0, sizeof p);
    p[0] = (uint8_t)type;
    if (type == L2CAP_EVENT_CHANNEL_OPENED) { p[2] = (uint8_t)status; p[13] = (uint8_t)cid; }
    else if (type == L2CAP_EVENT_INCOMING_CONNECTION) p[12] = (uint8_t)cid;
    else p[2] = (uint8_t)cid;
    RcHandler(HCI_EVENT_PACKET, 0, p, sizeof p);
}
static void drain(void) { while (asked) { asked = 0; event(L2CAP_EVENT_CAN_SEND_NOW, 0x41, 0); } }
static void talk(const uint8_t *q, int n, const uint8_t *want, int m, const char *what)
{
    nGot = 0;
    RcHandler(L2CAP_DATA_PACKET, gRcCid, (uint8_t *)q, (uint16_t)n);
    drain();
    ok(m == 0 ? nGot == 0 : nGot == 1 && gotLen[0] == m && memcmp(got[0], want, (size_t)m) == 0, what);
}
#define TALK(what, q, a) talk(q, sizeof q, a, sizeof a, what)

int main(void)
{
    static const uint8_t play[]  = { 0x10, 0x11, 0x0E, 0x00, 0x48, 0x7C, 0x44, 0 },
                         playA[] = { 0x12, 0x11, 0x0E, 0x09, 0x48, 0x7C, 0x44, 0 },
                         let[]   = { 0x20, 0x11, 0x0E, 0x00, 0x48, 0x7C, 0xC4, 0 },
                         letA[]  = { 0x22, 0x11, 0x0E, 0x09, 0x48, 0x7C, 0xC4, 0 },
                         unit[]  = { 0x00, 0x11, 0x0E, 0x01, 0xFF, 0x30, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
                         unitA[] = { 0x02, 0x11, 0x0E, 0x0C, 0xFF, 0x30, 0x07, 0x48, 0x00, 0x19, 0x58 },
                         caps[]  = { 0x30, 0x11, 0x0E, 0x01, 0x48, 0x00, 0x00, 0x19, 0x58, 0x10, 0, 0, 1, 3 },
                         capsA[] = { 0x32, 0x11, 0x0E, 0x08, 0x48, 0x00, 0x00, 0x19, 0x58, 0x10, 0, 0, 1, 3 },
                         pid[]   = { 0x50, 0x12, 0x34, 0x00 }, pidA[] = { 0x53, 0x12, 0x34 },
                         resp[]  = { 0x12, 0x11, 0x0E, 0x09, 0x48, 0x7C, 0x44, 0 },
                         frag[]  = { 0x14, 3, 0x11, 0x0E, 0, 0 };
    static const struct { uint8_t op; int key, ask; } kOps[] = {
        { 0x41, BT_CONSUMER_VOL_UP, 0 }, { 0x42, BT_CONSUMER_VOL_DN, 0 }, { 0x43, BT_CONSUMER_MUTE, 0 },
        { 0x44, 0, kPlayerPlayPause }, { 0x46, 0, kPlayerPlayPause }, { 0x45, 0, kPlayerStop },
        { 0x4B, 0, kPlayerNext }, { 0x4C, 0, kPlayerPrevious }, { 0x20, 0, 0 }
    };
    uint8_t big[300];
    unsigned i;

    BT_RcInit();
    sh.state = kAvOpen;
    BT_RcStart(P); timer->process(timer); ok(calls == 1, "calls");
    event(L2CAP_EVENT_CHANNEL_OPENED, 0x41, 0); ok(gRcOpen, "open");
    TALK("play", play, playA); ok(player == kPlayerPlayPause, "asks iTunes");
    player = 0; TALK("let go", let, letA); ok(player == 0, "once a press");
    TALK("unit info", unit, unitA);
    TALK("newer than 1.0", caps, capsA);
    TALK("wrong profile", pid, pidA);
    talk(resp, sizeof resp, NULL, 0, "an answer is not answered");
    talk(frag, sizeof frag, NULL, 0, "a fragment");
    for (i = 0; i < 6; i++) talk(play, (int)i, NULL, 0, i < 3 ? "short" : "short too");
    memset(big, 0, sizeof big); memcpy(big, caps, sizeof caps);
    nGot = 0; RcHandler(L2CAP_DATA_PACKET, gRcCid, big, sizeof big); drain(); ok(nGot == 1 && gotLen[0] == kMaxAnswer, "a long one");
    for (i = 0; i < sizeof kOps / sizeof kOps[0]; i++) {
        uint8_t q[8]; memcpy(q, play, 8); q[6] = kOps[i].op; keys = player = nGot = 0;
        RcHandler(L2CAP_DATA_PACKET, gRcCid, q, 8); drain();
        ok(keys == kOps[i].key && player == kOps[i].ask, "what a button does");
    }
    nGot = 0; refuse = 2;
    RcHandler(L2CAP_DATA_PACKET, gRcCid, (uint8_t *)play, 8); RcHandler(L2CAP_DATA_PACKET, gRcCid, (uint8_t *)let, 8);
    drain(); ok(nGot == 2 && got[0][6] == 0x44 && got[1][6] == 0xC4, "in order, though the radio is busy");
    event(L2CAP_EVENT_INCOMING_CONNECTION, 0x55, 0); ok(declined == 1 && accepted == 0, "one at a time");
    event(L2CAP_EVENT_CHANNEL_CLOSED, 0x41, 0); ok(gRcCid == 0 && !gRcOpen, "closed");
    BT_RcStart(P); event(L2CAP_EVENT_INCOMING_CONNECTION, 0x55, 0); ok(accepted == 1 && timer == NULL, "it calls us first");
    event(L2CAP_EVENT_CHANNEL_OPENED, 0x55, 0); TALK("and works", play, playA);
    event(L2CAP_EVENT_CHANNEL_CLOSED, 0x55, 0);
    BT_RcStart(P); sh.state = kAvIdle; timer->process(timer); ok(calls == 1, "gone: not called");
    printf(bad ? "%d checks FAILED\n" : "all remote tests passed\n", bad);
    return bad != 0;
}
