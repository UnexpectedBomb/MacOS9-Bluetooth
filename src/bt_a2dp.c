/*
 * bt_a2dp.c -- sending sound to A2DP headphones and speakers: the BTstack side. The sound
 * itself is bt_avstream.c's.
 *
 * Any sink: BTstack asks the device what it takes and settles on SBC, which every A2DP
 * device must accept, preferring 44.1 kHz joint stereo at the highest bitpool both allow.
 *
 * Everything here runs at secondary interrupt level.
 */
#include <string.h>
#include "btstack_config.h"
#include "btstack_run_loop.h"
#include "btstack_event.h"
#include "hci.h"
#include "l2cap.h"
#include "gap.h"
#include "classic/a2dp_source.h"
#include "classic/avdtp.h"
#include "classic/avdtp_util.h"
#include "bt_pump.h"
#include "bt_a2dp.h"
#include "bt_avshare.h"
#include "bt_avstream.h"

/* Pairing ends with BTstack dropping the link, and a device that calls us needs a moment to
 * open its own channel first. */
#define kAfterPairingMs  1500UL
#define kAfterLinkMs     3000UL
#define kRetryMs         2500UL
#define kMaxTries        3          /* each may page for 5 s, which deafens AirPort */

static BTAudioShare  gSh = { BT_AVSHARE_MAGIC, BT_AVSHARE_VERS };
static BTAvStream    gStream;
static BTAvFormat    gFmt;
static unsigned char gConfig[4];
static unsigned char gOut[HCI_ACL_PAYLOAD_SIZE];
/* 44.1 and 48 kHz; mono, stereo, joint stereo; every block, subband and allocation choice. */
static const unsigned char kCaps[4] = { 0x3B, 0xFF, 2, 53 };

static btstack_timer_source_t gTimer;
static int           gTimerOn, gTries;
static bd_addr_t     gAddr;
static uint16_t      gCid;                  /* 0 = no control channel */
static uint8_t       gSeid;
static int           gOpen, gWantTune, gAsked, gStreaming;
static unsigned long gAskedMs, gLastSentMs;

static void Log(unsigned long code, unsigned long value)
{
    unsigned long i = gSh.logCount & (BT_AVLOG_SIZE - 1);
    gSh.log[i].ms    = hal_time_ms();
    gSh.log[i].code  = code;
    gSh.log[i].value = value;
    gSh.logCount++;
}

void *BT_AvShareGet(void) { return &gSh; }
int   BT_AvPlaying(void)  { return gSh.state == kAvPlaying; }

static void SetDevice(const unsigned char *a)
{
    memcpy(gAddr, a, sizeof gAddr);
    gSh.hi = ((unsigned long)a[0] << 16) | ((unsigned long)a[1] << 8) | a[2];
    gSh.lo = ((unsigned long)a[3] << 16) | ((unsigned long)a[4] << 8) | a[5];
}

/* ---- connecting ---- */

static void TimerOff(void)
{
    if (gTimerOn) btstack_run_loop_remove_timer(&gTimer);
    gTimerOn = 0;
}

static void Connect(btstack_timer_source_t *ts);
static void ConnectIn(unsigned long ms)
{
    TimerOff();
    btstack_run_loop_set_timer_handler(&gTimer, &Connect);
    btstack_run_loop_set_timer(&gTimer, ms);
    btstack_run_loop_add_timer(&gTimer);
    gTimerOn = 1;
    if (gSh.state == kAvIdle) gSh.state = kAvWaiting;
}

static void Failed(void)
{
    if (gOpen) return;
    if (gTries < kMaxTries) { gSh.state = kAvWaiting; ConnectIn(kRetryMs); return; }
    Log(kAvLogGiveUp, (unsigned long)gTries);
    gWantTune = 0;
    gSh.state = kAvIdle;
}

static void Connect(btstack_timer_source_t *ts)
{
    uint16_t cid = 0;
    uint8_t  rc;
    if (ts != NULL) gTimerOn = 0;
    if (gOpen || hci_get_state() != HCI_STATE_WORKING) return;
    gTries++;
    gSh.state = kAvConnecting;
    rc = a2dp_source_establish_stream(gAddr, &cid);
    Log(kAvLogConnect, ((unsigned long)gTries << 16) | 0x100UL | rc);
    if (rc == ERROR_CODE_SUCCESS) gCid = cid;
    else Failed();                      /* also when the device is opening it itself */
}

void BT_AvAfterPairing(const unsigned char *a)
{
    if (gOpen) return;
    SetDevice(a);
    Log(kAvLogAsked, 3);
    gTries = 0;
    ConnectIn(kAfterPairingMs);
}

void BT_AvLinkUp(const unsigned char *a)
{
    /* One device at a time; and our own attempts bring links up too. */
    if (gSh.state != kAvIdle) return;
    SetDevice(a);
    Log(kAvLogAsked, 4);
    gTries = kMaxTries - 1;             /* it is here: one try */
    ConnectIn(kAfterLinkMs);
}

/* ---- playing ---- */

static void StartTune(void)
{
    uint8_t rc;
    if (gStreaming || gSh.state == kAvStarting) return;
    rc = a2dp_source_start_stream(gCid, gSeid);
    Log(kAvLogStart, 0x100UL | rc);
    if (rc == ERROR_CODE_SUCCESS) gSh.state = kAvStarting;
    else gWantTune = 0;
}

static void Begin(void)
{
    /* The sink's limit, and the size of BTstack's one packet buffer. */
    int max = a2dp_max_media_payload_size(gCid, gSeid), own = (int)l2cap_max_mtu() - 12;
    if (max > own) max = own;
    if (max > (int)sizeof gOut) max = (int)sizeof gOut;
    if (max < 0 || !BT_AvStreamStart(&gStream, &gFmt, max, hal_time_ms())) {
        Log(kAvLogNotStarted, (unsigned long)max);
        gWantTune = 0;
        gSh.state = kAvOpen;
        (void)a2dp_source_pause_stream(gCid, gSeid);
        return;
    }
    gSh.payload   = (unsigned long)max;
    gSh.perPacket = gStream.perPacket;
    gSh.packets = gSh.sendErrs = gSh.worstGapMs = gSh.worstWaitMs = gSh.worstEncodeUs = 0;
    gAsked = 0;
    gLastSentMs = 0;
    Log(kAvLogMtu, (gSh.payload << 16) | gSh.perPacket);
    gSh.state = kAvPlaying;
}

static void Finish(void)
{
    Log(kAvLogTuneEnd, gStream.sent);
    gWantTune = 0;
    gSh.state = gOpen ? kAvOpen : kAvIdle;
    if (gOpen) (void)a2dp_source_pause_stream(gCid, gSeid);
}

static void AskToSend(void)
{
    if (gAsked) return;
    gAsked   = 1;                       /* first: the answer may come from inside the call */
    gAskedMs = hal_time_ms();
    a2dp_source_stream_endpoint_request_can_send_now(gCid, gSeid);
}

void BT_AvTick(void)
{
    unsigned long t0;
    int ready;
    if (gSh.state != kAvPlaying) return;
    t0 = BT_AvMicros();
    ready = BT_AvStreamTick(&gStream, hal_time_ms());
    t0 = BT_AvMicros() - t0;
    if (t0 > gSh.worstEncodeUs) gSh.worstEncodeUs = t0;
    gSh.made    = gStream.made;
    gSh.dropped = gStream.dropped;
    if (BT_AvStreamDone(&gStream)) Finish();
    else if (ready) AskToSend();
}

static void CanSend(void)
{
    unsigned long now = hal_time_ms(), stamp = 0;
    int     n;
    uint8_t rc;

    gAsked = 0;
    if (gSh.state != kAvPlaying) return;
    if (now - gAskedMs > gSh.worstWaitMs) gSh.worstWaitMs = now - gAskedMs;
    n = BT_AvStreamPacket(&gStream, gOut, (int)gSh.payload, &stamp);
    if (n == 0) return;
    rc = a2dp_source_stream_send_media_payload_rtp(gCid, gSeid, 0, stamp, gOut, (uint16_t)n);
    if (rc != ERROR_CODE_SUCCESS) {
        if (gSh.sendErrs++ == 0) Log(kAvLogSendErr, rc);
    } else {
        gSh.packets++;
        if (gLastSentMs != 0 && now - gLastSentMs > gSh.worstGapMs)
            gSh.worstGapMs = now - gLastSentMs;
        gLastSentMs = now;
    }
    gSh.sent = gStream.sent;
    /* A sink with a small MTU takes packets faster than the ticks come. */
    if (BT_AvStreamReady(&gStream)) AskToSend();
}

unsigned long BT_AvTest(unsigned long hi, unsigned long lo)
{
    bd_addr_t a;
    int k;
    for (k = 0; k < 3; k++) {
        a[k]     = (uint8_t)(hi >> (16 - 8 * k));
        a[3 + k] = (uint8_t)(lo >> (16 - 8 * k));
    }
    if (gOpen && memcmp(a, gAddr, sizeof a) != 0) return 1;     /* another one is in use */
    Log(kAvLogAsked, 1);
    gWantTune = 1;
    if (gOpen) { StartTune(); return 0; }
    if (gSh.state >= kAvConnecting && memcmp(a, gAddr, sizeof a) == 0) return 0;
    if (gSh.state >= kAvConnecting) { gWantTune = 0; return 1; }
    SetDevice(a);
    gTries = 0;
    TimerOff();
    Connect(NULL);
    return 0;
}

unsigned long BT_AvStop(void)
{
    Log(kAvLogAsked, 2);
    gWantTune = 0;
    if (gSh.state == kAvPlaying) Finish();
    else if (gSh.state == kAvWaiting) { TimerOff(); gSh.state = kAvIdle; }
    /* sdp_client has no timeout: this is the way out of a device that went silent. */
    else if (gSh.state == kAvConnecting && gCid != 0) {
        gTries = kMaxTries;
        (void)a2dp_source_disconnect(gCid);
        gCid = 0;
        gSh.state = kAvIdle;
    }
    return 0;
}

/* ---- what BTstack tells us ---- */

static void Closed(void)
{
    gOpen = gStreaming = gAsked = 0;
    gWantTune = 0;
    if (gSh.state > kAvSignaling) gSh.state = kAvSignaling;
}

static void Handler(uint8_t type, uint16_t ch, uint8_t *p, uint16_t size)
{
    (void)ch; (void)size;
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(p) != HCI_EVENT_A2DP_META) return;

    switch (hci_event_a2dp_meta_get_subevent_code(p)) {
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED: {
        uint8_t   st = a2dp_subevent_signaling_connection_established_get_status(p);
        bd_addr_t a;
        a2dp_subevent_signaling_connection_established_get_bd_addr(p, a);
        Log(kAvLogSignaling, st);
        if (st != ERROR_CODE_SUCCESS) break;        /* STREAM_ESTABLISHED says it again */
        if (gOpen && memcmp(a, gAddr, sizeof a) != 0) break;
        TimerOff();
        SetDevice(a);
        gCid = a2dp_subevent_signaling_connection_established_get_a2dp_cid(p);
        gSh.state = kAvSignaling;
        /* The driver's links are made of the smallest packets, which suit a keyboard and
         * cannot carry music; and sniff mode would starve it. */
        {
            unsigned long h = a2dp_subevent_signaling_connection_established_get_con_handle(p);
            BT_LinkCmdEnqueue(kLinkCmdBigPackets, h);
            BT_LinkCmdEnqueue(kLinkCmdNoSniff, h);
        }
        break;
    }
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CAPABILITY:
        Log(kAvLogSbcCaps,
            ((unsigned long)a2dp_subevent_signaling_media_codec_sbc_capability_get_sampling_frequency_bitmap(p) << 28)
          | ((unsigned long)a2dp_subevent_signaling_media_codec_sbc_capability_get_channel_mode_bitmap(p) << 24)
          | ((unsigned long)a2dp_subevent_signaling_media_codec_sbc_capability_get_block_length_bitmap(p) << 20)
          | ((unsigned long)a2dp_subevent_signaling_media_codec_sbc_capability_get_subbands_bitmap(p) << 18)
          | ((unsigned long)a2dp_subevent_signaling_media_codec_sbc_capability_get_allocation_method_bitmap(p) << 16)
          |  (unsigned long)a2dp_subevent_signaling_media_codec_sbc_capability_get_max_bitpool_value(p));
        break;
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AUDIO_CAPABILITY:
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AAC_CAPABILITY:
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_ATRAC_CAPABILITY:
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_OTHER_CAPABILITY:
        Log(kAvLogOtherCodec, hci_event_a2dp_meta_get_subevent_code(p));
        break;
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION:
        gFmt.rate     = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(p);
        gFmt.blocks   = a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(p);
        gFmt.subbands = a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(p);
        gFmt.bitpool  = a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(p);
        gFmt.snr      = a2dp_subevent_signaling_media_codec_sbc_configuration_get_allocation_method(p)
                        == AVDTP_SBC_ALLOCATION_METHOD_SNR;
        switch (a2dp_subevent_signaling_media_codec_sbc_configuration_get_channel_mode(p)) {
        case AVDTP_CHANNEL_MODE_MONO:         gFmt.mode = 0; break;
        case AVDTP_CHANNEL_MODE_DUAL_CHANNEL: gFmt.mode = 1; break;
        case AVDTP_CHANNEL_MODE_STEREO:       gFmt.mode = 2; break;
        default:                              gFmt.mode = 3; break;
        }
        gFmt.channels = gFmt.mode == 0 ? 1 : 2;
        /* The device may have chosen; the encoder's frame is what limits us. */
        if (gFmt.bitpool > 53) gFmt.bitpool = 53;
        gSh.rate = gFmt.rate;         gSh.mode = gFmt.mode;     gSh.blocks  = gFmt.blocks;
        gSh.subbands = gFmt.subbands; gSh.snr  = gFmt.snr;      gSh.bitpool = gFmt.bitpool;
        Log(kAvLogConfig, (gFmt.rate << 16) | gFmt.bitpool);
        break;
    case A2DP_SUBEVENT_STREAM_ESTABLISHED: {
        uint8_t st = a2dp_subevent_stream_established_get_status(p);
        Log(kAvLogStream, st);
        if (st != ERROR_CODE_SUCCESS) { Failed(); break; }
        gCid  = a2dp_subevent_stream_established_get_a2dp_cid(p);
        gSeid = a2dp_subevent_stream_established_get_local_seid(p);
        gOpen = 1;
        gTries = 0;
        gSh.state = kAvOpen;
        if (gWantTune) StartTune();
        break;
    }
    case A2DP_SUBEVENT_STREAM_STARTED:
        Log(kAvLogStarted, 0);
        gStreaming = 1;
        /* The device can start the stream itself; then there is nothing to play yet. */
        if (gWantTune) Begin(); else gSh.state = kAvOpen;
        break;
    case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW:
        CanSend();
        break;
    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        Log(kAvLogSuspended, 0);
        gStreaming = 0;
        gSh.state = kAvOpen;
        if (gWantTune) StartTune();     /* asked for again while it was pausing */
        break;
    case A2DP_SUBEVENT_STREAM_STOPPED:
        Log(kAvLogStopped, 0);
        gStreaming = 0;
        break;
    case A2DP_SUBEVENT_STREAM_RELEASED:
        if (a2dp_subevent_stream_released_get_a2dp_cid(p) != gCid) break;
        Log(kAvLogReleased, 0);
        Closed();
        break;
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
        if (a2dp_subevent_signaling_connection_released_get_a2dp_cid(p) != gCid) break;
        Log(kAvLogSigReleased, 0);
        Closed();
        gCid = 0;
        gSh.state = kAvIdle;
        break;
    case A2DP_SUBEVENT_COMMAND_REJECTED:
        Log(kAvLogRejected, a2dp_subevent_command_rejected_get_signal_identifier(p));
        if (gSh.state == kAvStarting) { gSh.state = kAvOpen; gWantTune = 0; }
        else if (!gOpen) Failed();
        break;
    default:
        break;
    }
}

void BT_AvInit(void)
{
    avdtp_stream_endpoint_t *ep;
    a2dp_source_init();
    a2dp_source_register_packet_handler(&Handler);
    ep = a2dp_source_create_stream_endpoint(AVDTP_AUDIO, AVDTP_CODEC_SBC, kCaps, sizeof kCaps,
                                            gConfig, sizeof gConfig);
    if (ep == NULL) return;
    avdtp_set_preferred_sampling_frequency(ep, 44100);
    avdtp_set_preferred_channel_mode(ep, AVDTP_SBC_JOINT_STEREO);
    gSeid = avdtp_local_seid(ep);
}
