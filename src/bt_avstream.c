/* bt_avstream.c -- see bt_avstream.h. */
#include <string.h>
#include "bt_avstream.h"
#include "../vendor/btstack/3rd-party/bluedroid/encoder/include/sbc_encoder.h"

static SBC_ENC_PARAMS gEnc;
static short          gPcm[BT_AV_MAXSAMPLES * 2];

/* A quarter of a sine wave, 32767 at the top. */
static const short kSine[65] = {
        0,   804,  1608,  2410,  3212,  4011,  4808,  5602,  6393,  7179,  7962,  8739,  9512,
    10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868,
    19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319,
    26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113,
    31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767
};

static long Sine(unsigned long phase)           /* 2^32 = one turn */
{
    unsigned long p = (phase >> 16) & 0xFFFFUL, q = p & 0x3FFFUL;
    long v;
    if (p & 0x4000UL) q = 0x4000UL - q;
    v = kSine[q >> 8];
    if ((q >> 8) < 64) v += ((kSine[(q >> 8) + 1] - v) * (long)(q & 0xFFUL)) >> 8;
    return (p & 0x8000UL) ? -v : v;
}

/* Hz, milliseconds, ears (1 left, 2 right). 0 Hz is a rest. */
typedef struct { unsigned short hz, ms; unsigned char ears; } Note;
static const Note kOnce[] = {
    { 440, 1500, 1 }, { 0, 300, 3 }, { 660, 1500, 2 }, { 0, 300, 3 }
};
static const Note kLoop[] = {
    { 523, 250, 3 }, { 659, 250, 3 }, { 784, 250, 3 }, { 1047, 500, 3 },
    { 784, 250, 3 }, { 659, 250, 3 }, { 523, 500, 3 }, { 392, 750, 3 }
};
#define kOnceN   4
#define kLoopN   8
#define kLoops   7                              /* of 3 seconds */
#define kLevel   6000                           /* of 32767: safe to wear */

static const Note *NoteAt(unsigned long i)
{
    if (i < kOnceN) return &kOnce[i];
    i -= kOnceN;
    return i < kLoopN * kLoops ? &kLoop[i % kLoopN] : 0;
}

int BT_AvTune(BTAvStream *s, short *pcm, int samples)
{
    unsigned long ramp = s->fmt.rate / 100;     /* 10 ms up and down: no clicks */
    int i;
    for (i = 0; i < samples; i++) {
        const Note *n;
        long v = 0;
        if (s->left == 0) {
            n = NoteAt(s->atNote);
            if (n == 0) {
                if (i == 0) return 0;
                memset(pcm + i * s->fmt.channels, 0,
                       (size_t)(samples - i) * s->fmt.channels * sizeof(short));
                return 1;
            }
            s->atNote++;
            s->left = s->noteLen = s->fmt.rate / 50 * n->ms / 20;
            s->phase = 0;
            s->step = (0xFFFFFFFFUL / s->fmt.rate) * n->hz;
        }
        n = NoteAt(s->atNote - 1);
        if (n->hz != 0) {
            unsigned long in = s->noteLen - s->left, e = in < s->left ? in : s->left;
            v = Sine(s->phase) * kLevel >> 15;
            if (e < ramp) v = v * (long)e / (long)ramp;
        }
        s->phase = (s->phase + s->step) & 0xFFFFFFFFUL;
        s->left--;
        if (s->fmt.channels == 1) pcm[i] = (short)v;
        else {
            pcm[2 * i]     = (short)((n->ears & 1) ? v : 0);
            pcm[2 * i + 1] = (short)((n->ears & 2) ? v : 0);
        }
    }
    return 1;
}

static int FrameBytes(const BTAvFormat *f)      /* A2DP 12.9 */
{
    int bits;
    switch (f->mode) {
    case 0:  bits = f->blocks * f->bitpool; break;
    case 1:  bits = f->blocks * f->bitpool * 2; break;
    case 2:  bits = f->blocks * f->bitpool; break;
    default: bits = f->subbands + f->blocks * f->bitpool; break;
    }
    return 4 + f->subbands * f->channels / 2 + (bits + 7) / 8;
}

int BT_AvStreamStart(BTAvStream *s, const BTAvFormat *f, BTSoundLink *live, int maxPayload,
                     unsigned long nowMs)
{
    int bytes, n, freq;

    switch (f->rate) {
    case 16000: freq = SBC_sf16000; break;
    case 32000: freq = SBC_sf32000; break;
    case 44100: freq = SBC_sf44100; break;
    case 48000: freq = SBC_sf48000; break;
    default: return 0;
    }
    if (f->mode > 3 || f->channels != (f->mode == 0 ? 1 : 2) || f->bitpool < 2
        || (f->subbands != 4 && f->subbands != 8)
        || (f->blocks != 4 && f->blocks != 8 && f->blocks != 12 && f->blocks != 16)) return 0;
    bytes = FrameBytes(f);
    if (bytes > BT_AV_MAXFRAME) return 0;
    if (live != 0 && f->rate != BT_SND_RATE) return 0;
    n = (maxPayload - 1) / bytes;
    if (maxPayload <= bytes) return 0;
    if (n > 15) n = 15;                         /* the header has four bits for it */

    memset(s, 0, sizeof *s);
    s->fmt       = *f;
    s->live      = live;
    s->perFrame  = (unsigned short)(f->blocks * f->subbands);
    s->perPacket = (unsigned short)n;
    s->lastMs    = nowMs;
    /* Two packets at once, so that the sink has something in hand. */
    s->due       = (unsigned long)n * 2 * s->perFrame * 1000UL;
    s->lead      = (unsigned long)n * 2;

    memset(&gEnc, 0, sizeof gEnc);
    gEnc.s16SamplingFreq     = (SINT16)freq;
    gEnc.s16ChannelMode      = f->mode;         /* the same numbers */
    gEnc.s16NumOfSubBands    = f->subbands;
    gEnc.s16NumOfChannels    = f->channels;
    gEnc.s16NumOfBlocks      = f->blocks;
    gEnc.s16AllocationMethod = f->snr ? SBC_SNR : SBC_LOUDNESS;
    gEnc.s16BitPool          = f->bitpool;
    SBC_Encoder_Init(&gEnc);
    return 1;
}

static void Encode(BTAvStream *s)
{
    unsigned long at = s->head & (BT_AV_RING - 1);
    if (s->head - s->tail >= BT_AV_RING) { s->dropped++; return; }
    gEnc.ps16PcmBuffer = gPcm;
    gEnc.pu8Packet     = s->frame[at];
    SBC_Encoder(&gEnc);
    s->len[at] = gEnc.u16PacketLength;
    s->head++;
    s->made++;
}

/* A millisecond of work or so; at a tick every 10 ms it still catches up seven times as fast
 * as the sound plays. */
#define kMostAtOnce 24

int BT_AvStreamTick(BTAvStream *s, unsigned long nowMs)
{
    unsigned long ms = (nowMs - s->lastMs) & 0xFFFFFFFFUL, need = s->perFrame * 1000UL;

    if (s->live != 0) {
        int k;
        for (k = 0; k < kMostAtOnce; k++) {
            /* With the radio blocked the sound waits in the bigger ring. */
            if (s->head - s->tail >= BT_AV_RING) break;
            if (s->lead != 0) {
                memset(gPcm, 0, sizeof gPcm);
                s->lead--;
            } else if (!BT_SndTake(s->live, gPcm, s->perFrame, s->fmt.channels)) break;
            Encode(s);
        }
        return BT_AvStreamReady(s);
    }

    s->lastMs = nowMs;
    if (ms > 200) ms = 200;                     /* after a long stall, no flood */
    s->due += ms * s->fmt.rate;
    while (!s->ended && s->due >= need) {
        s->due -= need;
        if (!BT_AvTune(s, gPcm, s->perFrame)) { s->ended = 1; break; }
        Encode(s);
    }
    return BT_AvStreamReady(s);
}

int BT_AvStreamReady(const BTAvStream *s)
{
    return s->head - s->tail >= s->perPacket || (s->ended && s->head != s->tail);
}

int BT_AvStreamPacket(BTAvStream *s, unsigned char *out, int max, unsigned long *stamp)
{
    int n = 0, pos = 1;
    if (s->head - s->tail < s->perPacket && !s->ended) return 0;
    while (n < s->perPacket && s->tail != s->head) {
        unsigned long at = s->tail & (BT_AV_RING - 1);
        if (pos + s->len[at] > max) break;
        memcpy(out + pos, s->frame[at], s->len[at]);
        pos += s->len[at];
        s->tail++;
        n++;
    }
    if (n == 0) return 0;
    out[0] = (unsigned char)n;
    *stamp = s->stamp;
    s->stamp += (unsigned long)n * s->perFrame;
    s->sent += (unsigned long)n;
    return pos;
}

int BT_AvStreamDone(const BTAvStream *s) { return s->ended && s->head == s->tail; }
