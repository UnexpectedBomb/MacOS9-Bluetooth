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
    if (!BT_AvStreamStart(&s, f, payload, now)) { ok(0, name); return; }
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
    ok(BT_AvStreamStart(&s, &f, 660, 0) && s.perPacket == 5, "five frames fit");
    ok(BT_AvStreamTick(&s, 0) && BT_AvStreamPacket(&s, out, 660, &stamp) == 1 + 5 * 119, "its size");
    /* a radio that takes nothing for a while loses sound, not memory */
    for (r = 0; r < 100; r++) BT_AvStreamTick(&s, (unsigned long)r * 10);
    ok(s.head - s.tail == BT_AV_RING && s.dropped > 0, "a full ring drops");
    ok(!BT_AvStreamStart(&s, &f, 100, 0), "a frame that cannot fit");
    f.bitpool = 250;
    ok(!BT_AvStreamStart(&s, &f, 660, 0), "a frame too large");
    f.bitpool = 53; f.rate = 22050;
    ok(!BT_AvStreamStart(&s, &f, 660, 0), "an unknown rate");
    if (!bad) printf("all avstream tests passed (%d formats)\n", n);
    return bad != 0;
}
