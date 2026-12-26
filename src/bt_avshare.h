/*
 * bt_avshare.h -- what the driver tells the control panel about Bluetooth sound.
 *
 * kCmdAudioShare returns the address of the driver's BTAudioShare, as kCmdPadShare does for
 * gamepads. Only the driver writes it.
 */
#ifndef OS9BT_AVSHARE_H
#define OS9BT_AVSHARE_H

#define kCmdAudioShare   12             /* result: the address */
#define kCmdAudioTest    13             /* Arg0, Arg1 = the device: connect it, play the tune */
#define kCmdAudioStop    14

#define BT_AVSHARE_MAGIC 0x42544156UL   /* 'BTAV' */
#define BT_AVSHARE_VERS  2UL
#define BT_AVLOG_SIZE    128            /* a power of two */

/* state */
enum {
    kAvIdle = 0, kAvWaiting, kAvConnecting, kAvSignaling, kAvOpen, kAvStarting, kAvPlaying
};

/* log codes; the comment says what `value` is */
enum {
    kAvLogNone = 0,
    kAvLogAsked,            /* 1 test, 2 stop, 3 after pairing, 4 it connected to us */
    kAvLogConnect,          /* 0x100 | BTstack's answer; bits 16+: the attempt */
    kAvLogSignaling,        /* status of the control channel */
    kAvLogSbcCaps,          /* freq, modes, blocks/subbands/alloc bitmaps, max bitpool */
    kAvLogOtherCodec,       /* the A2DP subevent */
    kAvLogConfig,           /* rate << 16 | bitpool */
    kAvLogStream,           /* status of the sound channel */
    kAvLogMtu,              /* payload << 16 | frames in a packet */
    kAvLogStart,            /* 0x100 | BTstack's answer */
    kAvLogStarted, kAvLogSuspended, kAvLogStopped, kAvLogReleased, kAvLogSigReleased,
    kAvLogRejected,         /* the AVDTP signal */
    kAvLogTuneEnd,          /* frames sent */
    kAvLogGiveUp,
    kAvLogSendErr,          /* BTstack's answer, first time only */
    kAvLogNotStarted,       /* the format cannot be sent */
    kAvLogLive,             /* 1 the Mac's sound begins, 0 it paused */
    kAvLogNoAnswer,         /* the state it was in */
    kAvLogLinkLost,         /* the HCI reason; the driver calls the device back */
    kAvLogHfService,        /* the Hands-Free service: SDP status << 8 | its channel, 0 = none */
    kAvLogHfChannel,        /* status; 0x100 closed */
    kAvLogHfCommand,        /* the first four letters after AT+ */
    kAvLogBattery,          /* percent */
    kAvLogRemote,           /* the buttons' channel: status; 0x100 closed */
    kAvLogButton,           /* the AVRCP operation */
    kAvLogPlayer,           /* 1 iTunes is not running; 0x10000 | the answer of AESend */
    kAvLogTouch,            /* a mouse asked for its fingers: the HIDP answer, 0 = yes */
    kAvLogScroll,           /* one of these, the first time only */
    kAvLogOutput            /* "Bluetooth Audio" shown 1, hidden 0, in use: captured 2,
                             * given back 3; or 0x10000 | error */
};
enum { kScrollReady = 1, kScrollShared, kScrollDone, kScrollMissed, kScrollNoBar, kScrollOutside };

typedef struct {
    unsigned long magic, version;
    volatile unsigned long state;
    volatile unsigned long hi, lo;                  /* the device */
    unsigned long rate, mode, blocks, subbands, snr, bitpool;       /* the agreed format */
    unsigned long payload, perPacket;               /* bytes, frames */
    volatile unsigned long made, sent, dropped;     /* frames, this tune */
    volatile unsigned long packets, sendErrs;
    volatile unsigned long worstGapMs;              /* between two packets */
    volatile unsigned long worstWaitMs;             /* from asking to send to being let */
    volatile unsigned long worstEncodeUs;
    volatile unsigned long live;                    /* 1: playing the Mac's sound */
    volatile unsigned long logCount;                /* ever written */
    struct { unsigned long ms, code, value; } log[BT_AVLOG_SIZE];
} BTAudioShare;

/* Major class audio/video and a kind that plays sound: headset, hands-free, loudspeaker,
 * headphones, portable, car, hi-fi. Or any that says it renders audio. */
static __inline__ int BT_CodIsAudio(unsigned long cod)
{
    unsigned long kind = (cod >> 2) & 0x3FUL;
    if (((cod >> 8) & 0x1FUL) != 4) return 0;
    if ((cod & 0x240000UL) == 0x240000UL) return 1;         /* Audio and Rendering */
    return kind == 1 || kind == 2 || (kind >= 5 && kind <= 8) || kind == 10;
}

#endif
