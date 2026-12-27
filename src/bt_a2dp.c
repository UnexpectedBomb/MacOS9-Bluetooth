/*
 * bt_a2dp.c -- sending sound to A2DP headphones and speakers: the BTstack side. The sound
 * itself is bt_avstream.c's: a test tune, or what Mac OS
 * plays, which the Bluetooth Sound component leaves in the ring of bt_sndlink.h.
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
#include "bt_sndlink.h"
#include "bt_defer.h"
#include "bt_handsfree.h"
#include "bt_remote.h"

/* Pairing ends with BTstack dropping the link, and a device that calls us needs a moment to
 * open its own channel first. */
#define kAfterPairingMs  1500UL
#define kAfterLinkMs     3000UL
#define kRetryMs         2500UL
#define kMaxTries        3          /* each may page for 5 s, which deafens AirPort */

/* Out of range: the waits before each call to the device, those of BlueZ (Linux), which also
 * does this only when a link is lost and not when either end closes it. */
static const unsigned char kBackSecs[] = { 1, 2, 4, 8, 16, 32, 64 };
#define kBackTries  ((int)sizeof kBackSecs)
#define kNoHandle   0xFFFFUL

static BTAudioShare  gSh = { BT_AVSHARE_MAGIC, BT_AVSHARE_VERS };
static BTAvStream    gStream;
static BTAvFormat    gFmt;
static unsigned char gConfig[4];
static unsigned char gOut[HCI_ACL_PAYLOAD_SIZE];
/* 44.1 kHz, which every sink takes and the Mac's sound comes in; mono, stereo, joint stereo; every block, subband and allocation choice. */
static const unsigned char kCaps[4] = { 0x2B, 0xFF, 2, 53 };

static btstack_timer_source_t gTimer;
static int           gTimerOn, gTries;
static int           gBack;                 /* calling it back: the next wait, from 1; 0 = no */
static unsigned long gHandle = kNoHandle;   /* the link of the last open sound channel */
static unsigned long gSigHandle = kNoHandle;    /* and of the control channel */
static bd_addr_t     gAddr;
static uint16_t      gCid;                  /* 0 = no control channel */
static uint8_t       gSeid;
static int           gOpen, gWantTune, gAsked, gStreaming;
static unsigned long gAskedMs, gLastSentMs;

/* The Mac's sound. The stream runs while something plays and pauses after kQuietMs without,
 * so that the radio and the headphones' battery rest. */
#define kQuietMs      5000UL
#define kNoAnswerMs   3000UL                /* start or pause: the device said nothing */
#define kLiveRetryMs  2000UL
#define kMostHeld     4096UL                /* frames */
static BTSoundLink  *gLink;
static int           gWantLive, gLive;      /* asked for; playing */
static unsigned long gLoud, gLoudMs;
static unsigned long gStartMs, gPauseMs, gHoldMs;   /* when asked; 0 = not waiting */

static void Log(unsigned long code, unsigned long value)
{
    unsigned long i = gSh.logCount & (BT_AVLOG_SIZE - 1);
    gSh.log[i].ms    = hal_time_ms();
    gSh.log[i].code  = code;
    gSh.log[i].value = value;
    gSh.logCount++;
}

void  BT_AvLog(unsigned long code, unsigned long value) { Log(code, value); }
void *BT_AvShareGet(void) { return &gSh; }
int   BT_AvPlaying(void)  { return gSh.state == kAvStarting || gSh.state == kAvPlaying; }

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
    /* Between calls to a lost device the state stays idle: another may connect, or the tune play. */
    if (gSh.state == kAvIdle && !gBack) gSh.state = kAvWaiting;
}

static void GiveUp(void)
{
    Log(kAvLogGiveUp, (unsigned long)gTries);
    gBack = 0;
    gWantTune = 0;
    gSh.state = kAvIdle;
}

static void Failed(void)
{
    if (gOpen) return;
    if (gBack) {
        if (gBack >= kBackTries) { GiveUp(); return; }
        gSh.state = kAvIdle;
        ConnectIn(kBackSecs[gBack++] * 1000UL);
        return;
    }
    if (gTries < kMaxTries) { gSh.state = kAvWaiting; ConnectIn(kRetryMs); return; }
    GiveUp();
}

static void Connect(btstack_timer_source_t *ts)
{
    uint16_t cid = 0;
    uint8_t  rc;
    if (ts != NULL) gTimerOn = 0;
    if (gOpen || hci_get_state() != HCI_STATE_WORKING) { gBack = 0; return; }
    /* Paging would get in the way of a scan or a pairing: this turn is skipped. */
    if (gBack && BT_ScanOrPairing()) { Failed(); return; }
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
    gBack = 0;
    SetDevice(a);
    Log(kAvLogAsked, 3);
    gTries = 0;
    ConnectIn(kAfterPairingMs);
}

void BT_AvLinkUp(const unsigned char *a)
{
    /* One device at a time; and our own attempts bring links up too. */
    if (gSh.state != kAvIdle) return;
    if (memcmp(a, gAddr, sizeof gAddr) != 0) gBack = 0;     /* else go on if this link fails */
    SetDevice(a);
    Log(kAvLogAsked, 4);
    gTries = kMaxTries - 1;             /* it is here: one try */
    ConnectIn(kAfterLinkMs);
}

/* The driver is closing the link for a sleep: headphones do not call, so they are called
 * back after the wake, as when they were out of range. */
static int gSlept;
void BT_AvSleep(void)
{
    if (gHandle != kNoHandle) gSlept = 1;
}

void BT_AvLinkDown(unsigned long handle, unsigned char reason)
{
    int slept = gSlept;
    if (handle != gHandle) return;
    gHandle = kNoHandle;
    gSlept  = 0;
    if (reason != ERROR_CODE_CONNECTION_TIMEOUT && !slept) return;    /* somebody closed it */
    Log(kAvLogLinkLost, reason);
    gTries = 0;
    gBack  = 1;
    ConnectIn(kBackSecs[0] * 1000UL);
}

void BT_AvForget(unsigned long hi, unsigned long lo)
{
    if (hi != gSh.hi || lo != gSh.lo) return;
    gHandle = kNoHandle;
    if (!gBack) return;
    TimerOff();
    gBack  = 0;
    gTries = kMaxTries;                 /* a call under way is the last */
}

/* ---- playing ---- */

/* 0 means "not waiting" in the words that hold a time. */
static unsigned long Stamp(void)
{
    unsigned long t = hal_time_ms();
    return t != 0 ? t : 1;
}

static void Pause(void)
{
    if (!gOpen) return;
    gPauseMs = Stamp();
    (void)a2dp_source_pause_stream(gCid, gSeid);
}

static void StartStream(void)
{
    uint8_t rc;
    if (gStreaming || gSh.state == kAvStarting) return;
    rc = a2dp_source_start_stream(gCid, gSeid);
    Log(kAvLogStart, 0x100UL | rc);
    if (rc == ERROR_CODE_SUCCESS) { gSh.state = kAvStarting; gStartMs = Stamp(); }
    else { gWantTune = gWantLive = 0; gHoldMs = Stamp(); }
}

static void Begin(void)
{
    /* The sink's limit, and the size of BTstack's one packet buffer. */
    int max = a2dp_max_media_payload_size(gCid, gSeid), own = (int)l2cap_max_mtu() - 12;
    if (max > own) max = own;
    if (max > (int)sizeof gOut) max = (int)sizeof gOut;
    gStartMs = 0;
    gLive    = !gWantTune && gLink != NULL;         /* the tune goes first */
    if (max < 0 || !BT_AvStreamStart(&gStream, &gFmt, gLive ? gLink : NULL, max, hal_time_ms())) {
        Log(kAvLogNotStarted, (unsigned long)max);
        gWantTune = gWantLive = gLive = 0;
        gHoldMs   = Stamp();
        gSh.state = kAvOpen;
        Pause();
        return;
    }
    gSh.payload   = (unsigned long)max;
    gSh.perPacket = gStream.perPacket;
    gSh.packets = gSh.sendErrs = gSh.worstGapMs = gSh.worstWaitMs = gSh.worstEncodeUs = 0;
    gAsked = 0;
    gLastSentMs = 0;
    gSh.live = (unsigned long)gLive;
    if (gLive) {
        /* What waited for the stream to start plays late for as long as it runs: keep it
         * under a tenth of a second. */
        if (BT_SndHeld(gLink) > kMostHeld) gLink->tail = gLink->head - kMostHeld;
        gLink->running = 1;
        gLoudMs = hal_time_ms();
        Log(kAvLogLive, 1);
    }
    Log(kAvLogMtu, (gSh.payload << 16) | gSh.perPacket);
    gSh.state = kAvPlaying;
}

static void Finish(void)
{
    if (gLive) {
        gLink->running = 0;
        gWantLive = 0;
        Log(kAvLogLive, 0);
    } else {
        Log(kAvLogTuneEnd, gStream.sent);
        gWantTune = 0;
    }
    gLive = 0;
    gSh.live = 0;
    gSh.state = gOpen ? kAvOpen : kAvIdle;
    Pause();
}

static void AskToSend(void)
{
    if (gAsked) return;
    gAsked   = 1;                       /* first: the answer may come from inside the call */
    gAskedMs = hal_time_ms();
    a2dp_source_stream_endpoint_request_can_send_now(gCid, gSeid);
}

/* What Mac OS plays starts the stream, and its silence pauses it. */
static void WatchSound(void)
{
    unsigned long now = hal_time_ms(), loud = gLink->loud;
    int sound = loud != gLoud;

    gLoud = loud;
    if (sound) gLoudMs = now;

    if (gHoldMs  != 0 && now - gHoldMs  > kLiveRetryMs) gHoldMs = 0;
    if (gPauseMs != 0 && now - gPauseMs > kNoAnswerMs) { Log(kAvLogNoAnswer, gSh.state); gPauseMs = 0; }
    if (gSh.state == kAvStarting && now - gStartMs > kNoAnswerMs) {
        Log(kAvLogNoAnswer, gSh.state);
        gSh.state = kAvOpen;
        gWantTune = gWantLive = 0;
        gHoldMs   = Stamp();
    }

    if (gWantTune && gStreaming && gPauseMs == 0 && gSh.state == kAvOpen) Begin();

    gLink->present = (unsigned long)gOpen;
    /* bt_sndreg.c has something to do at task level; asked again until it is done. */
    if (gLink->regMain != 0 && gLink->regErr == 0
        && (gLink->present ? !gLink->seen
                           : gLink->component != 0 && gLink->captured == 0)) {
        static int wait;
        if (--wait <= 0) { wait = 50; BT_DeferRequest(); }
    }

    /* While the tune has the headphones, and while they are away, the sound goes nowhere. */
    if (!gOpen || gWantTune) {
        gLink->ready = 0;
        gLink->tail  = gLink->head;
        return;
    }
    gLink->ready = 1;

    if (gLive) {
        if (gSh.state == kAvPlaying && now - gLoudMs > kQuietMs) Finish();
    } else if (gSh.state == kAvOpen && sound && gHoldMs == 0) gWantLive = 1;

    if (gWantLive && !gLive && gSh.state == kAvOpen && gPauseMs == 0) {
        if (gStreaming) Begin();        /* it never stopped, or started by itself */
        else StartStream();
    }
}

void BT_AvGone(void)
{
    if (gLink != NULL) gLink->present = gLink->ready = gLink->running = 0;
}

void BT_AvLinkSound(void *link)
{
    if (gLink == NULL) gLink = (BTSoundLink *)link;
}

void BT_AvTick(void)
{
    unsigned long t0;
    int ready;
    if (gLink != NULL) WatchSound();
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
    if (gLive) Finish();                /* the Mac's sound makes way */
    gWantTune = 1;
    if (gOpen) {
        if (gStreaming && gPauseMs == 0) { if (gSh.state == kAvOpen) Begin(); }
        else StartStream();             /* if it is pausing, SUSPENDED starts it */
        return 0;
    }
    if (gSh.state >= kAvConnecting && memcmp(a, gAddr, sizeof a) == 0) return 0;
    if (gSh.state >= kAvConnecting) { gWantTune = 0; return 1; }
    gBack = 0;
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
    if (gBack) return 0;                /* only the tune was to stop */
    if (gSh.state == kAvPlaying && !gLive) Finish();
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
    BT_HfStop();
    BT_RcStop();
    gOpen = gStreaming = gAsked = 0;
    gWantTune = gWantLive = gLive = 0;
    gStartMs = gPauseMs = gHoldMs = 0;
    gSh.live = 0;
    if (gLink != NULL) gLink->ready = gLink->running = 0;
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
            gSigHandle = h;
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
        gHandle = gSigHandle;
        gOpen = 1;
        gTries = gBack = 0;
        gSh.state = kAvOpen;
        BT_HfStart(gAddr);
        BT_RcStart(gAddr);
        if (gWantTune) StartStream();
        break;
    }
    case A2DP_SUBEVENT_STREAM_STARTED:
        Log(kAvLogStarted, 0);
        gStreaming = 1;
        gPauseMs = 0;
        /* The device can start the stream itself; then there is nothing to play yet. */
        if (gWantTune || gWantLive) Begin(); else gSh.state = kAvOpen;
        break;
    case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW:
        CanSend();
        break;
    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        Log(kAvLogSuspended, 0);
        gStreaming = 0;
        gPauseMs = 0;
        if (gLive) {                    /* the device paused it: go on when it can */
            gLive = 0;
            gSh.live = 0;
            gLink->running = 0;
            gHoldMs = Stamp();
        }
        gWantLive = 0;
        gSh.state = kAvOpen;
        if (gWantTune) StartStream();   /* asked for again while it was pausing */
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
        gPauseMs = 0;
        if (gSh.state == kAvStarting) {
            gSh.state = kAvOpen;
            gWantTune = gWantLive = 0;
            gHoldMs = Stamp();
        }
        else if (!gOpen) Failed();
        break;
    default:
        break;
    }
}

void BT_AvInit(void)
{
    avdtp_stream_endpoint_t *ep;
    BT_HfInit();
    BT_RcInit();
    a2dp_source_init();
    a2dp_source_register_packet_handler(&Handler);
    ep = a2dp_source_create_stream_endpoint(AVDTP_AUDIO, AVDTP_CODEC_SBC, kCaps, sizeof kCaps,
                                            gConfig, sizeof gConfig);
    if (ep == NULL) return;
    avdtp_set_preferred_sampling_frequency(ep, 44100);
    avdtp_set_preferred_channel_mode(ep, AVDTP_SBC_JOINT_STEREO);
    gSeid = avdtp_local_seid(ep);
}
