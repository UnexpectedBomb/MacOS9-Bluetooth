/* Host test for bt_padmap.c: descriptors of real shapes, and damaged ones. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/bt_padmap.h"

static int fails;
static void ok(int c, const char *what)
{
    printf("  %s %s\n", c ? "ok  " : "FAIL", what);
    if (!c) fails++;
}
static int has(const BTHidReport *r, unsigned char k)
{
    int i;
    for (i = 0; i < r->nKeys; i++) if (r->keys[i] == k) return 1;
    return 0;
}

/* 8BitDo SN30 Pro, as Leopard read it from the pad. */
static const unsigned char kSN30[] = {
    0x05,0x01,0x09,0x05,0xa1,0x01,0x85,0x03,0x05,0x01,0x15,0x00,0x25,0x07,0x46,0x3b,0x01,
    0x95,0x01,0x75,0x04,0x65,0x14,0x09,0x39,0x81,0x42,0x75,0x01,0x95,0x04,0x81,0x01,0x15,
    0x00,0x26,0xff,0x00,0x09,0x30,0x09,0x31,0x09,0x32,0x09,0x35,0x95,0x04,0x75,0x08,0x81,
    0x02,0x05,0x02,0x15,0x00,0x26,0xff,0x00,0x09,0xc4,0x09,0xc5,0x95,0x02,0x75,0x08,0x81,
    0x02,0x05,0x09,0x19,0x01,0x29,0x10,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x10,0x81,0x02,
    0x06,0x00,0xff,0x85,0x04,0x09,0x23,0x75,0x08,0x95,0x1f,0x81,0x03,0x06,0x00,0xff,0x85,
    0x06,0x09,0x23,0x95,0x3f,0xb1,0x02,0x05,0x06,0x09,0x20,0x15,0x00,0x25,0x64,0x75,0x08,
    0x95,0x01,0x81,0x02,0x05,0x0f,0x09,0x70,0x85,0x05,0x15,0x00,0x25,0x64,0x75,0x08,0x95,
    0x04,0x91,0x02,0xc0
};
/* The PlayStation 4 shape: ID 1, four sticks, 4-bit hat, 14 buttons. A1 + 10 bytes, the
 * same length and ID as an A1016 keyboard report. */
static const unsigned char kPS4[] = {
    0x05,0x01,0x09,0x05,0xa1,0x01,0x85,0x01,0x09,0x30,0x09,0x31,0x09,0x32,0x09,0x35,0x15,
    0x00,0x26,0xff,0x00,0x75,0x08,0x95,0x04,0x81,0x02,0x09,0x39,0x15,0x00,0x25,0x07,0x75,
    0x04,0x95,0x01,0x81,0x42,0x05,0x09,0x19,0x01,0x29,0x0e,0x15,0x00,0x25,0x01,0x75,0x01,
    0x95,0x0e,0x81,0x02,0x75,0x06,0x95,0x01,0x81,0x01,0x05,0x01,0x09,0x33,0x09,0x34,0x15,
    0x00,0x26,0xff,0x00,0x75,0x08,0x95,0x02,0x81,0x02,0xc0
};
/* No report ID, signed two-bit axes, ten buttons, and 255 written in one byte elsewhere. */
static const unsigned char kTiny[] = {
    0x05,0x01,0x09,0x04,0xa1,0x01,0x15,0xff,0x25,0x01,0x75,0x02,0x95,0x02,0x09,0x30,0x09,
    0x31,0x81,0x02,0x75,0x04,0x95,0x01,0x81,0x01,0x05,0x09,0x19,0x01,0x29,0x0a,0x15,0x00,
    0x25,0x01,0x75,0x01,0x95,0x0a,0x81,0x02,0xc0
};
static const unsigned char kSlip[] = {      /* X, Y with 15 00 25 FF */
    0x05,0x01,0x09,0x05,0xa1,0x01,0x15,0x00,0x25,0xff,0x75,0x08,0x95,0x02,0x09,0x30,0x09,
    0x31,0x81,0x02,0xc0
};
static const unsigned char kMouse[] = {
    0x05,0x01,0x09,0x02,0xa1,0x01,0x15,0x81,0x25,0x7f,0x75,0x08,0x95,0x02,0x09,0x30,0x09,
    0x31,0x81,0x06,0xc0
};

int main(void)
{
    BTPadMap m, slip;
    BTPadConfig c, c2;
    BTHidReport r, r2;
    const unsigned char *d;
    unsigned short n;
    int i;

    printf("=== 8BitDo SN30 Pro\n");
    ok(BT_PadMapParse(kSN30, sizeof kSN30, &m) == 1, "parsed");
    BT_PadStandard(&m, &c);
    ok(m.nButtons == 16 && m.hat.bit == 0 && m.x.bit == 8 && m.y.bit == 16
       && m.button[0].bit == 56 && m.battery.reportId == 6, "layout");
    {
        unsigned char p[11] = { 0xA1,3,8,0x80,0x7F,0x80,0x80,0,0,0,0 };
        unsigned char b[3] = { 0xA1,6,0x5E }, v[33] = { 0xA1,4 };
        BTMouseReport mo;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 0 && r.mods == 0, "at rest");
        p[2] = 1;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 2 && has(&r,0x52) && has(&r,0x4F), "up-right");
        p[2] = 0x0F; p[3] = 0; p[4] = 0xFF;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 2 && has(&r,0x50) && has(&r,0x51), "stick");
        p[2] = 2;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 1 && has(&r,0x51), "opposites cancel");
        p[2] = 8; p[3] = p[4] = 0x80; p[9] = 0x01; p[10] = 0x08;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 2 && has(&r,0x28) && has(&r,0x13), "A, Start");
        p[9] = 0x58; p[10] = 0;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 0
           && r.mods == (BT_MOD_LCTRL|BT_MOD_LSHIFT|BT_MOD_LALT), "Y L X");
        p[2] = 1; p[9] = p[10] = 0xFF;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == BT_BOOT_MAX_KEYS && has(&r,0x52), "all held");
        ok(BT_PadBattery(&m, b, 3) == 94 && BT_PadBattery(&m, p, 11) == -1, "battery");
        ok(!BT_PadDecode(&m, &c, b, 3, &r) && !BT_PadDecode(&m, &c, v, 33, &r), "other reports");
        ok(!BT_DecodeMouseReport(b, 3, &mo), "battery is not mouse motion");
        ok(BT_PadDecode(&m, &c, p, 4, &r), "a short report gives what it holds");
    }
    {   /* Measured on the wire: 12 bytes, one more than the descriptor declares. */
        unsigned char p[12] = { 0xA1,3,0x0F,0x80,0x80,0x80,0x80,0,0,0x02,0,0x64 };
        ok(BT_PadDecode(&m, &c, p, 12, &r) && r.nKeys == 1 && has(&r,0x2C) && r.mods == 0,
           "the 12-byte report it really sends");
    }

    {   /* The second stick: Z and Rz here. */
        unsigned char p[12] = { 0xA1,3,0x0F,0x80,0x80,0xFF,0x80,0,0,0,0,0x64 };
        BTPadPointer s;
        short dx, dy;
        long sum = 0;
        memset(&s, 0, sizeof s);
        BT_PadMapParse(kSN30, sizeof kSN30, &m);        /* a fresh connection */
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.x == 0 && m.stick == -1, "held at connect: waits");
        p[5] = 0x84;
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.x == 0 && s.y == 0 && m.stick == 0, "at rest");
        p[5] = 0xFF; p[6] = 0;
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.x == 256 && s.y == -256, "right and up");
        for (i = 0; i < 100; i++) { BT_PadPointerMove(&s, &c, 10, &dx, &dy); sum += dx; }
        ok(sum == 1600, "full speed over a second, fractions kept");
        p[5] = 0xA0; p[6] = 0x80;
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.x > 0 && s.x < 16 && s.y == 0, "slow near the centre");
        p[10] = 0x20;
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.buttons == 1, "L3 is the left button");
        ok(BT_PadDecode(&m, &c, p, 12, &r) && r.nKeys == 0 && r.mods == 0, "and types nothing");
        p[1] = 6;
        ok(!BT_PadPointerRead(&m, &c, p, 3, &s) && s.buttons == 1, "another report leaves it");
        p[1] = 3; p[9] = 0; p[10] = 0x03;
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.buttons == 0
           && BT_PadDecode(&m, &c, p, 12, &r) && has(&r,0x1D) && has(&r,0x1B), "L2 Z, R2 X");
        p[10] = 0x40;
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.buttons == 2
           && BT_PadDecode(&m, &c, p, 12, &r) && r.nKeys == 0 && r.mods == BT_MOD_LCTRL,
           "R3 is the right button, with Control");
        p[10] = 0;
        ok(BT_PadPointerRead(&m, &c, p, 12, &s) && s.buttons == 0, "let go");
    }

    printf("=== a racing profile, made by hand\n");
    c2 = c;
    c2.stick[0] = BT_PADDIR_LEFTRIGHT; c2.stick[1] = BT_PADDIR_UPDOWN;
    c2.dpad = BT_PADDIR_WASD; c2.button[0] = 0x04; c2.button[1] = BT_PADACT_LEFT; c2.speed = 3;
    {
        unsigned char p[12] = { 0xA1,3,0x0F,0xFF,0xFF,0x00,0x00,0,0,0,0,0x64 };
        unsigned long h = 0;
        BTPadPointer s;
        short dx, dy;
        ok(BT_PadDecode(&m, &c2, p, 12, &r) && r.nKeys == 2 && has(&r,0x4F) && has(&r,0x52),
           "left steers only, right accelerates only");
        ok(BT_PadHeld(&m, p, 12, &h) && h == (BT_PADHELD_STICK1|BT_PADHELD_STICK2), "both show as held");
        p[2] = 6; p[3] = p[4] = p[5] = p[6] = 0x80; p[9] = 0x03;
        ok(BT_PadDecode(&m, &c2, p, 12, &r) && r.nKeys == 1 && has(&r,0x04),
           "d-pad A and button A are one key");
        memset(&s, 0, sizeof s);
        ok(BT_PadPointerRead(&m, &c2, p, 12, &s) && s.buttons == 1 && s.x == 0, "a button clicks");
        ok(BT_PadHeld(&m, p, 12, &h) && h == (BT_PADHELD_DPAD|3), "held");
        ok(BT_PadHas(&m) == (0xFFFFUL|BT_PADHELD_DPAD|BT_PADHELD_STICK1|BT_PADHELD_STICK2), "has");
        c2.stick[0] = BT_PADDIR_POINTER;
        p[3] = 0;
        ok(BT_PadPointerRead(&m, &c2, p, 12, &s) && s.x == -256, "the left stick can point");
        BT_PadPointerMove(&s, &c2, 100, &dx, &dy);
        ok(dx == -450 && dy == 0, "at the speed chosen");
        ok(sizeof(BTPadConfig) == 20, "configuration is 20 bytes on disk");
    }

    printf("=== PlayStation 4 shape\n");
    ok(BT_PadMapParse(kPS4, sizeof kPS4, &m) == 1 && m.nButtons == 14
       && m.hat.bit == 32 && m.button[0].bit == 36, "layout");
    BT_PadStandard(&m, &c);
    {
        unsigned char p[11] = { 0xA1,1,0x80,0x80,0x80,0x80,0x08,0,0,0,0 };
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 0 && r.mods == 0, "at rest");
        p[6] = 0x28;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 1 && has(&r,0x2C), "Cross is Space");
        p[6] = 0x08; p[7] = 0x20;
        ok(BT_PadDecode(&m, &c, p, 11, &r) && r.nKeys == 1 && has(&r,0x13), "Options is P");
        {
            BTPadPointer s;
            BTPadMap t = m;
            t.stick = -1;
            memset(&s, 0, sizeof s);
            ok(BT_PadPointerRead(&m, &c, p, 11, &s) && m.stick == 0, "triggers at 0: Z, Rz is the stick");
            p[7] = 0x40;
            ok(BT_PadPointerRead(&m, &c, p, 11, &s) && s.buttons == 1, "L3 here too");
            p[4] = p[5] = 0; p[9] = p[10] = 0x80;
            ok(BT_PadPointerRead(&t, &c, p, 11, &s) && t.stick == 1, "and the reverse layout");
        }
    }

    printf("=== small and odd\n");
    ok(BT_PadMapParse(kTiny, sizeof kTiny, &m) == 1, "no report ID");
    BT_PadStandard(&m, &c);
    {
        unsigned char p[4] = { 0xA1,0x0D,0x02,0 };     /* X = 1, Y = -1, button 2 */
        ok(BT_PadDecode(&m, &c, p, 4, &r) && r.nKeys == 3 && has(&r,0x4F) && has(&r,0x52)
           && has(&r,0x2C), "signed axes");
        p[1] = 0; p[2] = 0;
        ok(BT_PadDecode(&m, &c, p, 4, &r) && r.nKeys == 0, "centred");
    }
    ok(BT_PadMapParse(kSlip, sizeof kSlip, &slip) == 1 && slip.x.max == 255, "maximum FF is 255");
    ok(BT_PadMapParse(kMouse, sizeof kMouse, &m) == 0, "a mouse is not a pad");
    ok(BT_PadMapParse(kSN30, 0, &m) == 0, "empty");

    printf("=== the SDP wrapper\n");
    {
        unsigned char a[sizeof kSN30 + 8];
        unsigned short s = sizeof kSN30;
        a[0] = 0x35; a[1] = (unsigned char)(s + 6);
        a[2] = 0x35; a[3] = (unsigned char)(s + 4);
        a[4] = 0x08; a[5] = 0x22; a[6] = 0x25; a[7] = (unsigned char)s;
        memcpy(a + 8, kSN30, s);
        n = BT_PadFindDescriptor(a, (unsigned short)sizeof a, &d);
        ok(n == s && memcmp(d, kSN30, s) == 0, "found");
        for (i = 0; i < (int)sizeof a; i++)
            if (BT_PadFindDescriptor(a, (unsigned short)i, &d) != 0) break;
        ok(i == (int)sizeof a, "cut short: refused at every length");

        /* As sdp_client.c delivers it: the length reads 0 for the two header bytes. */
        {
            unsigned char got[sizeof a], tiny[16];
            unsigned short done = 0, early = 0;
            for (i = 0; i < (int)sizeof a; i++) {
                unsigned short l = (unsigned short)(i < 2 ? 0 : sizeof a);
                done = BT_PadCollect(got, sizeof got, (unsigned short)i, l, a[i]);
                if (done != 0 && i + 1 < (int)sizeof a) early = 1;
                if (BT_PadCollect(tiny, sizeof tiny, (unsigned short)i, l, a[i]) != 0) early = 1;
            }
            ok(done == sizeof a && !early, "collected whole, and not when it does not fit");
            n = BT_PadFindDescriptor(got, done, &d);
            ok(n == s && BT_PadMapParse(d, n, &m) == 1 && m.nButtons == 16, "and usable");
        }
    }

    /* Built with the address sanitizer: a read out of bounds stops the test. */
    printf("=== damaged descriptors\n");
    srand(1);
    for (i = 0; i < 300000; i++) {
        const unsigned char *src = (i & 1) ? kSN30 : kPS4;
        unsigned short len = (unsigned short)((i & 1) ? sizeof kSN30 : sizeof kPS4);
        unsigned short cut = (unsigned short)(1 + rand() % len);
        unsigned char *t = malloc(cut), *p;
        int k, w = 1 + rand() % 40;
        memcpy(t, src, cut);
        for (k = rand() % 6; k > 0; k--) t[rand() % cut] = (unsigned char)rand();
        p = malloc((size_t)w);
        for (k = 0; k < w; k++) p[k] = (unsigned char)rand();
        p[0] = 0xA1;
        if (BT_PadMapParse(t, cut, &m)) {
            unsigned long h;
            for (k = 0; k < (int)sizeof c; k++) ((unsigned char *)&c)[k] = (unsigned char)rand();
            (void)BT_PadHeld(&m, p, (unsigned short)w, &h);
            (void)BT_PadHas(&m);
            if (BT_PadDecode(&m, &c, p, (unsigned short)w, &r2) && r2.nKeys > BT_BOOT_MAX_KEYS) fails++;
            if (BT_PadBattery(&m, p, (unsigned short)w) > 100) fails++;
            {
                BTPadPointer s;
                short dx, dy;
                memset(&s, 0, sizeof s);
                (void)BT_PadPointerRead(&m, &c, p, (unsigned short)w, &s);
                if (s.x < -256 || s.x > 256 || s.y < -256 || s.y > 256) fails++;
                BT_PadPointerMove(&s, &c, 999999, &dx, &dy);
                if (dx < -675 || dx > 675 || dy < -675 || dy > 675) fails++;
            }
        }
        (void)BT_PadFindDescriptor(t, cut, &d);
        free(t); free(p);
    }
    ok(1, "300000 survived");

    if (fails) { printf("\n%d FAILURE(S)\n", fails); return 1; }
    printf("\nall padmap tests passed\n");
    return 0;
}
