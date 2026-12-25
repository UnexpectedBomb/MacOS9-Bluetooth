/* sbc_bench_core.c -- a made-up piece of music, and the encoder around it. Integers only. */
#include <string.h>
#include "sbc_bench_core.h"

static SBC_ENC_PARAMS gEnc;
static unsigned char  gOut[1000];

/* A resonator: y[n] = 2cos(w) y[n-1] - y[n-2], with 2cos(w) in 1.14 bits. */
typedef struct { long c, y1, y2; } Osc;

static long OscNext(Osc *o)
{
    long y = ((o->c * o->y1) >> 14) - o->y2;
    if (y > 8000) y = 8000;
    if (y < -8000) y = -8000;
    o->y2 = o->y1;
    o->y1 = y;
    return y;
}

/* Tones across the band, different left and right, over noise that swells four times a
 * second: every subband has something to encode, and the bit allocation keeps changing. */
void Bench_MakeClip(short *pcm)
{
    Osc  l[3] = { { 32704, 500, 0 }, { 31800, 900, 0 }, { 14000, 1500, 0 } };
    Osc  r[3] = { { 32704, 500, 0 }, { 30500, 900, 0 }, { -9000, 1500, 0 } };
    unsigned long lfsr = 0x12345678UL;
    long i, k;
    for (i = 0; i < (long)kClipFrames * kFrameSamples; i++) {
        long a = 0, b = 0, swell = 4096 - (i % 11025) * 4096 / 11025, n;
        for (k = 0; k < 3; k++) { a += OscNext(&l[k]); b += OscNext(&r[k]); }
        lfsr = ((lfsr << 13) ^ lfsr) & 0xFFFFFFFFUL;
        lfsr ^= lfsr >> 17;
        lfsr = ((lfsr << 5) ^ lfsr) & 0xFFFFFFFFUL;
        n = ((long)(lfsr & 0x3FFF) - 0x2000) * swell / 4096;
        pcm[2 * i]     = (short)(a + n / 2);
        pcm[2 * i + 1] = (short)(b + n / 3);
    }
}

void Bench_Start(int bitpool)
{
    memset(&gEnc, 0, sizeof gEnc);
    gEnc.s16SamplingFreq    = SBC_sf44100;
    gEnc.s16ChannelMode     = SBC_JOINT_STEREO;
    gEnc.s16NumOfSubBands   = 8;
    gEnc.s16NumOfChannels   = 2;
    gEnc.s16NumOfBlocks     = 16;
    gEnc.s16AllocationMethod = SBC_LOUDNESS;
    gEnc.s16BitPool         = (SINT16)bitpool;
    gEnc.pu8Packet          = gOut;
    SBC_Encoder_Init(&gEnc);
    gEnc.s16BitPool         = (SINT16)bitpool;      /* Init works one out from a bit rate */
}

unsigned char *Bench_Frame(const short *pcm, int *len)
{
    gEnc.ps16PcmBuffer = (SINT16 *)pcm;
    gEnc.pu8Packet     = gOut;
    SBC_Encoder(&gEnc);
    *len = gEnc.u16PacketLength;
    return gOut;
}

unsigned long Bench_Crc(unsigned long crc, const unsigned char *p, int n)
{
    int k;
    crc = ~crc & 0xFFFFFFFFUL;
    while (n-- > 0) {
        crc ^= *p++;
        for (k = 0; k < 8; k++) crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320UL : 0);
    }
    return ~crc & 0xFFFFFFFFUL;
}
