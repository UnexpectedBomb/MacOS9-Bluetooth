/*
 * bt_sndlink.h -- between the Bluetooth Sound component (sound/bt_sound.c), which makes the
 * Mac's sound, and the driver, which sends it to the headphones.
 *
 * One block in the System heap, never freed, found through Gestalt. Whichever side comes first
 * makes it, at task level. The component writes the ring and `head`, the driver `tail`; each
 * word has one writer, so interrupt level needs no locks.
 *
 * Plain C (bt_sndlink_mac.h finds or makes the block), so tests/test_avstream.c runs it on the build host.
 */
#ifndef OS9BT_SNDLINK_H
#define OS9BT_SNDLINK_H

#define BT_SND_MAGIC  0x4254736EUL          /* 'BTsn', the Gestalt selector too */
#define BT_SND_VERS   6UL
#define BT_SND_RING   16384UL               /* stereo frames, a power of two: 370 ms */
#define BT_SND_RATE   44100UL

typedef struct {
    unsigned long magic, version;
    /* the component's */
    volatile unsigned long head;            /* frames ever written */
    volatile unsigned long loud;            /* moves whenever a program plays something */
    volatile unsigned long inUse;           /* 1 = Mac OS has this output open */
    volatile unsigned long ticks, lost, worstLateMs;    /* lost: frames, the ring was full */
    volatile unsigned long volume, mute;    /* for the log; already applied */
    /* the driver's */
    volatile unsigned long tail;            /* frames ever taken */
    volatile unsigned long ready;           /* headphones there and free */
    volatile unsigned long running;         /* the stream runs: send silence as well */
    volatile unsigned long present;         /* headphones connected, free or not */
    /* the component again: the speakers, while the headphones are away */
    volatile unsigned long speakers;        /* 0 closed, 1 playing, 2 to be closed */
    volatile unsigned long spkOpens, spkErr, spkBuffers, spkLost;
    /* the driver, at task level: see bt_sndreg.c */
    unsigned long component, regStep, regErr, regMain;
    volatile unsigned long seen;            /* chosen since they connected */
    volatile unsigned long shownFor, speakerDev, asked;     /* see bt_sndpatch.h */
    unsigned long patch, patched;           /* its address; how often a panel got it */
    unsigned long chosen, setErr;
    volatile unsigned long captured;        /* what gives it back; not 0 = off every list */
    short pcm[BT_SND_RING * 2];             /* left, right */
} BTSoundLink;

static __inline__ unsigned long BT_SndHeld(const BTSoundLink *k)
{
    return (k->head - k->tail) & 0xFFFFFFFFUL;
}

/* Where the next frames go and how many fit there in one piece; then move `head`. */
static __inline__ short *BT_SndRoom(BTSoundLink *k, unsigned long *frames)
{
    unsigned long at = k->head & (BT_SND_RING - 1), room = BT_SND_RING - BT_SndHeld(k);
    if (room > BT_SND_RING - at) room = BT_SND_RING - at;
    *frames = room;
    return k->pcm + 2 * at;
}

/* Takes n frames, all or nothing, mixed down to one channel if asked. */
static __inline__ int BT_SndTake(BTSoundLink *k, short *out, unsigned long n, int channels)
{
    unsigned long i, at = k->tail;
    if (BT_SndHeld(k) < n) return 0;
    for (i = 0; i < n; i++, at++) {
        const short *p = k->pcm + 2 * (at & (BT_SND_RING - 1));
        if (channels == 1) *out++ = (short)(((long)p[0] + p[1]) >> 1);
        else { *out++ = p[0]; *out++ = p[1]; }
    }
    k->tail += n;
    return 1;
}

#endif
