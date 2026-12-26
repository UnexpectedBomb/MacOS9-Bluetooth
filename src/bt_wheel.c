/*
 * bt_wheel.c -- see bt_wheel.h. The layout is the one of Linux's hid-magicmouse.c:
 * A1 12, buttons, X16, Y16, 8 more bytes, then 8 for each finger, of which
 *   bytes 1-2  the upper 12 bits: how far up it is, signed
 *   bytes 5-6  the finger's number, 4 bits
 *   byte  7    upper half: 3 = just down, 4 = there, 0 = gone
 * Before it is asked for the fingers the report ends after Y and 2 bytes.
 */
#include "bt_bootreport.h"
#include "bt_wheel.h"

#define kHead       15      /* with the A1 */
#define kFinger     8
#define kStart      90      /* a finger at rest trembles by less */
#define kLine       70
#define kMouseMoves 8       /* the hand is moving the mouse: its fingers move too */

int BT_IsTouchMouse(const unsigned char *p, unsigned short len)
{
    return p != 0 && len >= 2 && p[0] == HIDP_DATA_INPUT && p[1] == BT_RID_MAGIC_MOUSE
        && (len == 9 || (len >= kHead && (len - kHead) % kFinger == 0));
}

static long Size(long v) { return v < 0 ? -v : v; }

short BT_TouchLines(BTTouch *t, const unsigned char *p, unsigned short len)
{
    unsigned short at, here = 0;
    long           best = 0, dx, dy;

    if (!BT_IsTouchMouse(p, len) || len < kHead) return 0;
    dx = (short)(p[3] | ((unsigned short)p[4] << 8));
    dy = (short)(p[5] | ((unsigned short)p[6] << 8));
    if ((p[2] & 3) != 0 || Size(dx) + Size(dy) > kMouseMoves) {
        t->on = t->moving = 0;
        return 0;
    }
    for (at = kHead; at + kFinger <= len; at = (unsigned short)(at + kFinger)) {
        const unsigned char *f = p + at;
        short          id = (short)(((f[6] << 2) | (f[5] >> 6)) & 0x0F);
        unsigned short bit = (unsigned short)(1 << id);
        long           y = ((long)f[2] << 4) | (f[1] >> 4), d;
        if (y & 0x800) y -= 0x1000;
        if ((f[7] & 0xF0) == 0) continue;
        here |= bit;
        if (!(t->on & bit) || (f[7] & 0xF0) != 0x40) {
            t->y[id] = (short)y;
            t->moving &= (unsigned short)~bit;
            continue;
        }
        d = y - t->y[id];
        if (!(t->moving & bit)) {
            if (Size(d) < kStart) continue;
            t->moving |= bit;
            t->y[id] = (short)y;
            continue;
        }
        d /= kLine;
        t->y[id] = (short)(t->y[id] + d * kLine);
        if (Size(d) > Size(best)) best = d;
    }
    t->on = here;
    t->moving &= here;
    return (short)best;
}
