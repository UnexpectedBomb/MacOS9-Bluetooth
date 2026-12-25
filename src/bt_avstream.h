/*
 * bt_avstream.h -- sound for an A2DP sink: a test tune or the Mac's own sound, the pace of a real-time source, SBC
 * encoding and packets. Plain C with no Toolbox and no BTstack, so tests/test_avstream.c
 * runs it on the build host. Integers only: it runs at secondary interrupt level.
 */
#ifndef OS9BT_AVSTREAM_H
#define OS9BT_AVSTREAM_H

#include "bt_sndlink.h"

#define BT_AV_MAXFRAME   128        /* bytes; bitpool 53 in joint stereo needs 119 */
#define BT_AV_RING       128        /* frames, a power of two: 370 ms of the usual 128 samples */
#define BT_AV_MAXSAMPLES 128

/* What the sink agreed to. */
typedef struct {
    unsigned long  rate;                    /* 16000, 32000, 44100 or 48000 */
    unsigned char  channels;                /* 1 or 2 */
    unsigned char  mode;                    /* 0 mono, 1 dual, 2 stereo, 3 joint stereo */
    unsigned char  blocks, subbands;
    unsigned char  snr;                     /* allocation: 1 SNR, 0 loudness */
    unsigned char  bitpool;
} BTAvFormat;

typedef struct {
    BTAvFormat     fmt;
    BTSoundLink   *live;                    /* the Mac's sound; NULL = the test tune */
    unsigned long  lead;                    /* frames of silence to send first */
    unsigned short perFrame;                /* samples */
    unsigned short perPacket;               /* frames */
    unsigned long  due;                     /* samples * 1000 owed to the sink */
    unsigned long  head, tail;              /* frames made, frames sent */
    unsigned long  stamp;                   /* RTP time of the next packet */
    unsigned long  made, sent, dropped;     /* frames */
    unsigned long  lastMs;
    unsigned char  ended;                   /* the tune is over; the ring may not be empty */
    /* the tune */
    unsigned long  phase, step, left;       /* left: samples of this note */
    unsigned long  noteLen, atNote;
    unsigned char  frame[BT_AV_RING][BT_AV_MAXFRAME];
    unsigned short len[BT_AV_RING];
} BTAvStream;

/* live: play what the Bluetooth Sound component puts there, at its pace, until stopped.
 * maxPayload: the most the sink takes after the RTP header. 0 if the format cannot be sent. */
int BT_AvStreamStart(BTAvStream *s, const BTAvFormat *fmt, BTSoundLink *live, int maxPayload,
                     unsigned long nowMs);
/* Encodes what has come due. Returns BT_AvStreamReady: a full packet waits,
 * or the last one. */
int BT_AvStreamTick(BTAvStream *s, unsigned long nowMs);
int BT_AvStreamReady(const BTAvStream *s);
/* Builds the next media payload: the SBC header byte and the frames. Returns its length,
 * 0 if there is none; *stamp gets its RTP time. */
int BT_AvStreamPacket(BTAvStream *s, unsigned char *out, int max, unsigned long *stamp);
/* The tune ended and everything was sent. */
int BT_AvStreamDone(const BTAvStream *s);

/* The tune alone: one ear, the other, then a melody in both. 0 when it is over. */
int BT_AvTune(BTAvStream *s, short *pcm, int samples);

#endif
