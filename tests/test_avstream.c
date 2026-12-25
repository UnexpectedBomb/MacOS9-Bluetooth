/* test_avstream.c -- the test tune and the sound packets, in every format a sink may ask for.
 * run-tests.sh links it with the SBC encoder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/bt_avstream.h"

static BTAvStream s;
static int bad;
static void ok(int c, const char *what) { if (!c) { printf("  FAIL %s\n", what); bad++; } }

static void tune(unsigned long rate, int ch)
{
    short p[256];
    long n = 0, peak = 0, jump = 0, onlyL = 0, onlyR = 0, last[2] = { 0, 0 };
    int i, c;
    memset(&s, 0, sizeof s);
    s.fmt.rate = rate; s.fmt.channels = (unsigned char)ch;
    while (BT_AvTune(&s, p, 128)) {
        for (i = 0; i < 128; i++) {
            for (c = 0; c < ch; c++) {
                long v = p[i * ch + c];
                if (labs(v) > peak) peak = labs(v);
                if (labs(v - last[c]) > jump) jump = labs(v - last[c]);
                last[c] = v;
            }
            if (ch == 2 && p[2 * i] && !p[2 * i + 1]) onlyL++;
            if (ch == 2 && !p[2 * i] && p[2 * i + 1]) onlyR++;
        }
        n += 128;
    }
    ok(n / (long)rate == 24, "the tune lasts 24.6 s");
    ok(peak > 5900 && peak <= 6000, "its level");
    /* 1047 Hz at 6000 moves this much in a sample; a click would move more */
    ok(jump <= 6000L * 66 / 10 * 1047 / (long)rate + 60, "no clicks");
    ok(ch == 1 || (onlyL > (long)rate && onlyR > (long)rate), "one ear, then the other");
}

static void stream(const BTAvFormat *f, int payload, int step, char *name)
{
    unsigned long now = 0xFFFFFF00UL, t0 = now, stamp, next = 0, frames = 0;
    unsigned char out[1100];
    int len, first = -1;
    if (!BT_AvStreamStart(&s, f, NULL, payload, now)) { ok(0, name); return; }
    while (!BT_AvStreamDone(&s)) {
        now = (now + (unsigned long)step) & 0xFFFFFFFFUL;
        if (BT_AvStreamTick(&s, now))
            while ((len = BT_AvStreamPacket(&s, out, payload, &stamp)) != 0) {
                int i, one = (len - 1) / out[0];
                if (first < 0) first = one;
                if (len > payload || out[0] == 0 || out[0] > 15 || stamp != next
                    || one != first || one * out[0] != len - 1) { ok(0, name); return; }
                for (i = 0; i < out[0]; i++)
                    if (out[1 + i * one] != 0x9C || out[3 + i * one] != f->bitpool) {
                        ok(0, name); return;
                    }
                next += (unsigned long)out[0] * f->blocks * f->subbands;
                frames += out[0];
            }
        if (((now - t0) & 0xFFFFFFFFUL) > 60000) { ok(0, name); return; }
    }
    /* real time: 24.6 s of sound takes 24.6 s, less the packets sent ahead */
    now = (now - t0) & 0xFFFFFFFFUL;
    ok(now > 24200 && now < 24700 && s.dropped == 0 && frames == s.made, name);
}

/* What the component does every 5 ms, a ramp in place of music. */
static BTSoundLink lk;
static short ramp;
static void feed(unsigned long n)
{
    while (n) {
        unsigned long room, i;
        short *p = BT_SndRoom(&lk, &room);
        if (room == 0) { lk.lost += n; return; }
        if (room > n) room = n;
        for (i = 0; i < room; i++) { p[2 * i] = ramp; p[2 * i + 1] = (short)-ramp; ramp++; }
        lk.head += room;
        n -= room;
    }
}

static void live(const BTAvFormat *f, unsigned long start)
{
    unsigned long now, stamp, owed = 0, given = 0, most = 0;
    unsigned char out[1100];
    memset(&lk, 0, sizeof lk);
    lk.head = lk.tail = start;                          /* the counts wrap */
    ok(BT_AvStreamStart(&s, f, &lk, 660, 0), "live starts");
    for (now = 0; now < 20000; now += 5) {
        int stalled = now >= 8000 && now < 8300;        /* the radio stops for 300 ms */
        owed += 5 * 44100; feed(owed / 1000); given += owed / 1000; owed %= 1000;
        if (now % 10 == 0 && BT_AvStreamTick(&s, now) && !stalled)
            while (BT_AvStreamPacket(&s, out, 660, &stamp)) {}
        if (now > 9000 && BT_SndHeld(&lk) > most) most = BT_SndHeld(&lk);
    }
    ok(lk.lost == 0 && s.dropped == 0, "a 300 ms stall loses nothing");
    ok(most < 1000, "and is made up for");
    ok(s.sent * s.perFrame + BT_SndHeld(&lk) + 2000 > given, "it was all sent");
    ok(!BT_AvStreamDone(&s), "live never ends by itself");
}

static void take(void)
{
    short p[256];
    int i, good = 1;
    memset(&lk, 0, sizeof lk);
    lk.head = lk.tail = 0xFFFFFFF0UL;
    ramp = 100;
    ok(!BT_SndTake(&lk, p, 1, 2), "an empty ring gives nothing");
    feed(128);
    ok(BT_SndTake(&lk, p, 128, 2) && BT_SndHeld(&lk) == 0, "take over the wrap");
    for (i = 0; i < 128; i++) if (p[2 * i] != 100 + i || p[2 * i + 1] != -100 - i) good = 0;
    ok(good, "in order");
    feed(128);
    ok(BT_SndTake(&lk, p, 128, 1) && p[5] == 0, "mixed down to one channel");
    feed(BT_SND_RING + 5);
    ok(BT_SndHeld(&lk) == BT_SND_RING && lk.lost == 5, "a full ring");
}

int main(void)
{
    static const unsigned long rates[4] = { 16000, 32000, 44100, 48000 };
    static const int blocks[4] = { 4, 8, 12, 16 }, pays[3] = { 660, 883, 1005 };
    BTAvFormat f;
    char name[80];
    int r, m, b, sb, a, n = 0;
    unsigned long stamp;
    unsigned char out[1100];

    for (r = 0; r < 4; r++) { tune(rates[r], 1); tune(rates[r], 2); }
    for (r = 0; r < 4; r++) for (m = 0; m < 4; m++) for (b = 0; b < 4; b++)
        for (sb = 4; sb <= 8; sb += 4) for (a = 0; a < 2; a++) {
            f.rate = rates[r]; f.mode = (unsigned char)m; f.channels = m ? 2 : 1;
            f.blocks = (unsigned char)blocks[b]; f.subbands = (unsigned char)sb;
            f.snr = (unsigned char)a; f.bitpool = m == 1 ? 26 : m == 0 ? 31 : 53;
            snprintf(name, sizeof name, "%lu Hz mode %d blocks %d subbands %d snr %d", f.rate, m, blocks[b], sb, a);
            stream(&f, pays[n % 3], 10 + n % 3 * 5, name);
            n++;
        }

    /* the usual headphones: 44.1 kHz joint stereo, 5 frames of 119 bytes in a 672-byte MTU */
    f.rate = 44100; f.mode = 3; f.channels = 2; f.blocks = 16; f.subbands = 8; f.snr = 0; f.bitpool = 53;
    ok(BT_AvStreamStart(&s, &f, NULL, 660, 0) && s.perPacket == 5, "five frames fit");
    ok(BT_AvStreamTick(&s, 0) && BT_AvStreamPacket(&s, out, 660, &stamp) == 1 + 5 * 119, "its size");
    /* a radio that takes nothing for a while loses sound, not memory */
    for (r = 0; r < 100; r++) BT_AvStreamTick(&s, (unsigned long)r * 10);
    ok(s.head - s.tail == BT_AV_RING && s.dropped > 0, "a full ring drops");
    ok(!BT_AvStreamStart(&s, &f, NULL, 100, 0), "a frame that cannot fit");
    f.bitpool = 250;
    ok(!BT_AvStreamStart(&s, &f, NULL, 660, 0), "a frame too large");
    f.bitpool = 53; f.rate = 22050;
    ok(!BT_AvStreamStart(&s, &f, NULL, 660, 0), "an unknown rate");
    f.rate = 44100;
    take();
    live(&f, 0); live(&f, 0xFFFF0000UL);
    f.mode = 0; f.channels = 1; f.bitpool = 31;
    live(&f, 123);
    f.rate = 48000;
    ok(!BT_AvStreamStart(&s, &f, &lk, 660, 0), "live is 44.1 kHz only");
    if (!bad) printf("all avstream tests passed (%d formats)\n", n);
    return bad != 0;
}
