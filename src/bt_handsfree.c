/*
 * bt_handsfree.c -- the battery level of headphones, which they tell over the Hands-Free
 * profile: a serial channel (RFCOMM) on which they send AT commands and wait for answers.
 * We are the "phone" of that conversation, one that never has a call. No sound goes this way.
 *
 * Two ways to tell the level, both understood here:
 *   Apple's:   AT+XAPL=...  and then  AT+IPHONEACCEV=1,1,8     key 1, level 0-9: 90%
 *   HFP 1.7's: AT+BIND=...  and then  AT+BIEV=2,85             indicator 2, percent
 *
 * Everything here runs at secondary interrupt level.
 */
#include <string.h>
#include "btstack_config.h"
#include "btstack_run_loop.h"
#include "btstack_event.h"
#include "bluetooth_sdp.h"
#include "gap.h"
#include "classic/rfcomm.h"
#include "classic/sdp_client.h"
#include "classic/sdp_client_rfcomm.h"
#include "bt_pump.h"
#include "bt_a2dp.h"
#include "bt_avshare.h"
#include "bt_keyfile.h"
#include "bt_handsfree.h"

#define kBeginMs    3000UL          /* let the sound start first */
#define kAgainMs    5000UL
#define kMaxTries   6
#define kLine       96
#define kOut        320

static btstack_timer_source_t gTimer;
static int           gTimerOn, gTries;
static bd_addr_t     gAddr;
static uint16_t      gCid;                      /* 0 = no channel */
static uint8_t       gServer;                   /* the device's RFCOMM channel */
static char          gLine[kLine], gOut[kOut];
static int           gLineLen, gOutLen, gLong;  /* gLong: the line did not fit */

/* ---- the conversation ---- */

static void Say(const char *s)
{
    int n = (int)strlen(s);
    if (gOutLen + n > kOut) return;
    memcpy(gOut + gOutLen, s, (size_t)n);
    gOutLen += n;
}

static void Answer(const char *s) { Say("\r\n"); Say(s); Say("\r\n"); }

/* Reads a number and what separates it from the next; -1 when there is none. */
static long Number(const char **p)
{
    long v = 0;
    const char *s = *p;
    while (*s == ' ') s++;
    if (*s < '0' || *s > '9') return -1;
    while (*s >= '0' && *s <= '9') { if (v < 100000L) v = v * 10 + (*s - '0'); s++; }
    while (*s == ' ' || *s == ',') s++;
    *p = s;
    return v;
}

static void Battery(long pct)
{
    unsigned char b;
    if (pct < 0 || pct > 100) return;
    b = (unsigned char)pct;
    BT_AvLog(kAvLogBattery, (unsigned long)pct);
    BT_BatteryNote(((unsigned long)gAddr[0] << 16) | ((unsigned long)gAddr[1] << 8) | gAddr[2],
                   ((unsigned long)gAddr[3] << 16) | ((unsigned long)gAddr[4] << 8) | gAddr[5],
                   &b, 1, (unsigned long)hal_time_ms());
}

/* If the command is `name`, what follows it; else NULL. */
static const char *Is(const char *name)
{
    size_t n = strlen(name);
    return strncmp(gLine, name, n) == 0 ? gLine + n : NULL;
}

static void Command(void)
{
    /* Settings that change nothing for us, or lists that are empty. */
    static const char *const kFine[] = {
        "AT+CMER=", "AT+BIND=", "AT+BIA=", "AT+BAC=", "AT+CMEE=", "AT+CLIP=", "AT+CCWA=",
        "AT+NREC=", "AT+VGS=", "AT+VGM=", "AT+CLCC", "AT+CNUM", "AT+COPS=", "AT+CSCS="
    };
    const char *p;
    unsigned    i;
    unsigned long four = 0;

    for (i = 3; i < 7; i++) four = (four << 8) | (unsigned char)(gLineLen > (int)i ? gLine[i] : ' ');
    BT_AvLog(kAvLogHfCommand, four);

    if ((p = Is("AT+BRSF=")) != NULL) {
        /* Our features: none, or HF indicators for a device that has them. */
        Answer((Number(&p) & 0x100L) > 0 ? "+BRSF: 1024" : "+BRSF: 0");
    } else if (Is("AT+CIND=?") != NULL) {
        Answer("+CIND: (\"service\",(0,1)),(\"call\",(0,1)),(\"callsetup\",(0-3)),"
               "(\"callheld\",(0-2)),(\"signal\",(0-5)),(\"roam\",(0,1)),(\"battchg\",(0-5))");
    } else if (Is("AT+CIND?") != NULL) {
        Answer("+CIND: 1,0,0,0,5,0,5");
    } else if (Is("AT+CHLD=?") != NULL) {
        Answer("+CHLD: 0");
    } else if (Is("AT+BIND=?") != NULL) {
        Answer("+BIND: (2)");
    } else if (Is("AT+BIND?") != NULL) {
        Answer("+BIND: 2,1");
    } else if (Is("AT+COPS?") != NULL) {
        Answer("+COPS: 0");
    } else if (Is("AT+XAPL=") != NULL) {
        Answer("+XAPL=iPhone,2");               /* 2: we take battery levels */
    } else if ((p = Is("AT+IPHONEACCEV=")) != NULL) {
        long n = Number(&p);
        while (n-- > 0) {
            long key = Number(&p), v = Number(&p);
            if (key < 0 || v < 0) break;
            if (key == 1 && v <= 9) Battery((v + 1) * 10);
        }
    } else if ((p = Is("AT+BIEV=")) != NULL) {
        if (Number(&p) == 2) Battery(Number(&p));
    } else {
        for (i = 0; i < sizeof kFine / sizeof kFine[0]; i++) if (Is(kFine[i]) != NULL) break;
        if (i == sizeof kFine / sizeof kFine[0]) { Answer("ERROR"); return; }   /* dialling, voice */
    }
    Answer("OK");
}

static void Received(const unsigned char *b, int n)
{
    for (; n > 0; n--, b++) {
        char c = (char)*b;
        if (c == '\r' || c == '\n') {
            if (gLong) Answer("ERROR");
            else if (gLineLen > 0) { gLine[gLineLen] = 0; Command(); }
            gLineLen = gLong = 0;
        } else if (gLineLen < kLine - 1) {
            gLine[gLineLen++] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
        } else gLong = 1;
    }
    if (gOutLen > 0) (void)rfcomm_request_can_send_now_event(gCid);
}

static void Send(void)
{
    int n = gOutLen, max = (int)rfcomm_get_max_frame_size(gCid);
    if (n > max) n = max;
    if (n <= 0) return;
    if (rfcomm_send(gCid, (uint8_t *)gOut, (uint16_t)n) == ERROR_CODE_SUCCESS) {
        gOutLen -= n;
        memmove(gOut, gOut + n, (size_t)gOutLen);
    }
    if (gOutLen > 0) (void)rfcomm_request_can_send_now_event(gCid);
}

/* ---- the channel ---- */

static void HfBegin(btstack_timer_source_t *ts);
static void BeginIn(unsigned long ms)
{
    BT_HfStop();
    if (gTries >= kMaxTries) return;
    btstack_run_loop_set_timer_handler(&gTimer, &HfBegin);
    btstack_run_loop_set_timer(&gTimer, ms);
    btstack_run_loop_add_timer(&gTimer);
    gTimerOn = 1;
}

static void HfHandler(uint8_t type, uint16_t ch, uint8_t *p, uint16_t size)
{
    if (type == RFCOMM_DATA_PACKET) {
        if (ch == gCid) Received(p, size);
        return;
    }
    if (type != HCI_EVENT_PACKET) return;
    switch (hci_event_packet_get_type(p)) {
    case SDP_EVENT_QUERY_RFCOMM_SERVICE:
        gServer = sdp_event_query_rfcomm_service_get_rfcomm_channel(p);
        break;
    case SDP_EVENT_QUERY_COMPLETE:
        BT_AvLog(kAvLogHfService, ((unsigned long)sdp_event_query_complete_get_status(p) << 8) | gServer);
        if (sdp_event_query_complete_get_status(p) != 0 || gServer == 0 || gCid != 0) break;
        gLineLen = gOutLen = gLong = 0;
        if (rfcomm_create_channel(&HfHandler, gAddr, gServer, &gCid) != ERROR_CODE_SUCCESS) {
            gCid = 0;
            BeginIn(kAgainMs);
        }
        break;
    case RFCOMM_EVENT_CHANNEL_OPENED:
        BT_AvLog(kAvLogHfChannel, rfcomm_event_channel_opened_get_status(p));
        if (rfcomm_event_channel_opened_get_status(p) != 0) { gCid = 0; BeginIn(kAgainMs); }
        else gCid = rfcomm_event_channel_opened_get_rfcomm_cid(p);
        break;                                  /* the device speaks first */
    case RFCOMM_EVENT_CAN_SEND_NOW:
        Send();
        break;
    case RFCOMM_EVENT_CHANNEL_CLOSED:
        BT_AvLog(kAvLogHfChannel, 0x100UL);
        gCid = 0;
        break;
    default:
        break;
    }
}

static void HfBegin(btstack_timer_source_t *ts)
{
    (void)ts;
    gTimerOn = 0;
    /* Asking a device that left would call it back. */
    if (gCid != 0 || ((BTAudioShare *)BT_AvShareGet())->state < kAvOpen) return;
    gTries++;
    gServer = 0;
    /* Refused while another query runs: the sound channel's, or a gamepad's. */
    if (sdp_client_query_rfcomm_channel_and_name_for_service_class_uuid(&HfHandler, gAddr,
            BLUETOOTH_SERVICE_CLASS_HANDSFREE) != ERROR_CODE_SUCCESS) BeginIn(kAgainMs);
}

void BT_HfStart(const unsigned char *a)
{
    if (gCid != 0) return;
    memcpy(gAddr, a, sizeof gAddr);
    gTries = 0;
    BeginIn(kBeginMs);
}

void BT_HfStop(void)
{
    if (gTimerOn) btstack_run_loop_remove_timer(&gTimer);
    gTimerOn = 0;
}

void BT_HfInit(void)
{
    rfcomm_init();                              /* no service of ours: we only call */
    gCid = 0;
}
