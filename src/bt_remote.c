/*
 * bt_remote.c -- the buttons on headphones: the receiving half of AVRCP 1.0, small enough to
 * write out. Volume goes the way of a keyboard's volume keys, the rest to bt_player.c.
 *
 * One L2CAP channel, PSM 0x17, opened by either side. A command is
 *   label<<4 | type<<2 | answer<<1 | wrong profile,  0x110E,  AV/C: ctype, subunit, opcode, ...
 * and the answer is the same with the answer bit set and another ctype. Everything newer than
 * 1.0 (song titles, absolute volume) is answered "not implemented", as 1.0 asks.
 *
 * Everything here runs at secondary interrupt level.
 */
#include <string.h>
#include "btstack_config.h"
#include "btstack_run_loop.h"
#include "btstack_event.h"
#include "bluetooth_psm.h"
#include "gap.h"
#include "l2cap.h"
#include "bt_a2dp.h"
#include "bt_avshare.h"
#include "bt_bootreport.h"
#include "bt_inject.h"
#include "bt_remote.h"

#define kCallMs      6000UL         /* after the battery's turn; most headphones call first */
#define kPid         0x110E
#define kMaxAnswer   64
#define kSlots       4              /* answers waiting to go: a press and its release, twice */

enum { kAccepted = 0x09, kNotImplemented = 0x08, kStable = 0x0C };
enum { kUnitInfo = 0x30, kSubunitInfo = 0x31, kPassThrough = 0x7C };

static btstack_timer_source_t gRcTimer;
static int       gRcTimerOn, gRcOpen;
static bd_addr_t gRcAddr;
static uint16_t  gRcCid;            /* open or being opened */
static struct { uint8_t len, b[kMaxAnswer]; } gRcOut[kSlots];
static int       gRcHead, gRcCount;

static void Button(unsigned char op)
{
    BT_AvLog(kAvLogButton, op);
    switch (op) {
    case 0x41: BT_MediaKeyPressed(BT_CONSUMER_VOL_UP); break;
    case 0x42: BT_MediaKeyPressed(BT_CONSUMER_VOL_DN); break;
    case 0x43: BT_MediaKeyPressed(BT_CONSUMER_MUTE);   break;
    /* One button that does both sends one of the two, by what it believes we are doing;
     * and we never told it. */
    case 0x44:
    case 0x46: BT_PlayerAsk(kPlayerPlayPause); break;
    case 0x45: BT_PlayerAsk(kPlayerStop);      break;
    case 0x4B: BT_PlayerAsk(kPlayerNext);      break;
    case 0x4C: BT_PlayerAsk(kPlayerPrevious);  break;
    default: break;
    }
}

static void Answer(const uint8_t *p, int n)
{
    int i = (gRcHead + gRcCount) % kSlots;
    if (gRcCount == kSlots || n > kMaxAnswer) return;
    memcpy(gRcOut[i].b, p, (size_t)n);
    gRcOut[i].len = (uint8_t)n;
    gRcCount++;
    (void)l2cap_request_can_send_now_event(gRcCid);
}

static void RemoteCommand(const uint8_t *p, int n)
{
    uint8_t a[kMaxAnswer];
    /* Whole packets only, and commands only: we ask nothing, so no answer is for us. */
    if (n < 3 || (p[0] & 0x0E) != 0) return;
    if (((p[1] << 8) | p[2]) != kPid) {
        a[0] = (uint8_t)((p[0] & 0xF0) | 0x03);
        a[1] = p[1];
        a[2] = p[2];
        Answer(a, 3);
        return;
    }
    if (n < 6) return;
    if (n > kMaxAnswer) n = kMaxAnswer;
    memcpy(a, p, (size_t)n);
    a[0] |= 0x02;
    a[3]  = kNotImplemented;
    if (p[5] == kPassThrough && n >= 8) {
        a[3] = kAccepted;
        if ((p[6] & 0x80) == 0) Button(p[6]);           /* 0x80: let go */
    } else if ((p[5] == kUnitInfo || p[5] == kSubunitInfo) && n >= 11) {
        a[3] = kStable;
        a[6] = 0x07;
        a[7] = 0x48;                                    /* a panel */
        a[8] = a[9] = a[10] = p[5] == kUnitInfo ? 0x00 : 0xFF;
        if (p[5] == kUnitInfo) { a[9] = 0x19; a[10] = 0x58; }   /* the Bluetooth SIG */
    }
    Answer(a, n);
}

static void RcHandler(uint8_t type, uint16_t ch, uint8_t *p, uint16_t size)
{
    if (type == L2CAP_DATA_PACKET) {
        if (gRcOpen && ch == gRcCid) RemoteCommand(p, size);
        return;
    }
    if (type != HCI_EVENT_PACKET) return;
    switch (hci_event_packet_get_type(p)) {
    case L2CAP_EVENT_INCOMING_CONNECTION: {
        uint16_t cid = l2cap_event_incoming_connection_get_local_cid(p);
        if (gRcCid != 0) { l2cap_decline_connection(cid); break; }
        BT_RcStop();
        gRcCid = cid;
        l2cap_accept_connection(cid);
        break;
    }
    case L2CAP_EVENT_CHANNEL_OPENED: {
        uint16_t cid = l2cap_event_channel_opened_get_local_cid(p);
        uint8_t  st  = l2cap_event_channel_opened_get_status(p);
        if (cid != gRcCid) break;
        BT_AvLog(kAvLogRemote, st);
        gRcOpen  = st == ERROR_CODE_SUCCESS;
        gRcCount = gRcHead = 0;
        if (!gRcOpen) gRcCid = 0;
        break;
    }
    case L2CAP_EVENT_CHANNEL_CLOSED:
        if (l2cap_event_channel_closed_get_local_cid(p) != gRcCid) break;
        BT_AvLog(kAvLogRemote, 0x100UL);
        gRcCid = 0;
        gRcOpen = gRcCount = 0;
        break;
    case L2CAP_EVENT_CAN_SEND_NOW:
        if (gRcCount == 0) break;
        if (l2cap_send(gRcCid, gRcOut[gRcHead].b, gRcOut[gRcHead].len) == ERROR_CODE_SUCCESS) {
            gRcHead = (gRcHead + 1) % kSlots;
            gRcCount--;
        }
        if (gRcCount > 0) (void)l2cap_request_can_send_now_event(gRcCid);
        break;
    default:
        break;
    }
}

static void RcCall(btstack_timer_source_t *ts)
{
    (void)ts;
    gRcTimerOn = 0;
    /* Asking a device that left would call it back. */
    if (gRcCid != 0 || ((BTAudioShare *)BT_AvShareGet())->state < kAvOpen) return;
    if (l2cap_create_channel(&RcHandler, gRcAddr, BLUETOOTH_PSM_AVCTP, 256, &gRcCid)
        != ERROR_CODE_SUCCESS) gRcCid = 0;
}

void BT_RcStart(const unsigned char *a)
{
    if (gRcCid != 0) return;
    memcpy(gRcAddr, a, sizeof gRcAddr);
    BT_RcStop();
    btstack_run_loop_set_timer_handler(&gRcTimer, &RcCall);
    btstack_run_loop_set_timer(&gRcTimer, kCallMs);
    btstack_run_loop_add_timer(&gRcTimer);
    gRcTimerOn = 1;
}

void BT_RcStop(void)
{
    if (gRcTimerOn) btstack_run_loop_remove_timer(&gRcTimer);
    gRcTimerOn = 0;
}

void BT_RcInit(void)
{
    gRcCid = 0;
    gRcOpen = gRcCount = 0;
    (void)l2cap_register_service(&RcHandler, BLUETOOTH_PSM_AVCTP, 256, gap_get_security_level());
}
