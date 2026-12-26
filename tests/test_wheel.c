/* test_wheel.c -- scrolling: a wheel by the mouse's own descriptor, fingers on a Magic Mouse 2. */
#include <stdio.h>
#include <string.h>
#include "../src/bt_padmap.h"
#include "../src/bt_wheel.h"

static int bad;
static void ok(int c, const char *what) { if (!c) { printf("  FAIL %s\n", what); bad++; } }

static BTTouch T;
static unsigned char R[15 + 8 * 16];
static unsigned short N;
static void begin(int btn, int dx, int dy)
{
    memset(R, 0, sizeof R);
    R[0] = 0xA1; R[1] = 0x12; R[2] = (unsigned char)btn;
    R[3] = (unsigned char)dx; R[4] = (unsigned char)(dx >> 8);
    R[5] = (unsigned char)dy; R[6] = (unsigned char)(dy >> 8);
    N = 15;
}
static void finger(int id, int y, int state)
{
    unsigned char *f = R + N;
    f[0] = 0x55; f[1] = (unsigned char)(0x0A | ((y & 0x0F) << 4)); f[2] = (unsigned char)(y >> 4);
    f[5] = (unsigned char)(0x11 | ((id & 3) << 6)); f[6] = (unsigned char)(0x80 | (id >> 2));
    f[7] = (unsigned char)(state << 4);
    N += 8;
}
static int one(int id, int y, int state) { begin(0, 0, 0); finger(id, y, state); return BT_TouchLines(&T, R, N); }

int main(void)
{
    /* A common wheel mouse: ID 3, 8 buttons, X and Y of 12 bits, wheel, and a tilt. */
    static const unsigned char kMouse[] = {
        0x05,1, 0x09,6, 0xA1,1, 0x85,1, 0x05,7, 0x19,0, 0x29,0x65, 0x75,8, 0x95,6, 0x81,0, 0xC0,
        0x05,1, 0x09,2, 0xA1,1, 0x85,3, 0x09,1, 0xA1,0,
        0x05,9, 0x19,1, 0x29,8, 0x15,0, 0x25,1, 0x75,1, 0x95,8, 0x81,2,
        0x05,1, 0x16,0x01,0xF8, 0x26,0xFF,0x07, 0x75,12, 0x95,2, 0x09,0x30, 0x09,0x31, 0x81,6,
        0x15,0x81, 0x25,0x7F, 0x75,8, 0x95,1, 0x09,0x38, 0x81,6,
        0x05,0x0C, 0x0A,0x38,0x02, 0x95,1, 0x81,6, 0xC0, 0xC0 };
    static const unsigned char kPad[] = { 0x05,1, 0x09,5, 0xA1,1, 0x09,0x30, 0x09,0x31, 0x15,0,
        0x26,0xFF,0, 0x75,8, 0x95,2, 0x81,2, 0xC0 };
    unsigned char r[8] = { 0xA1, 3, 0x05, 0xFE, 0x2F, 0x00, 0xFF, 0 };
    BTPadMap m; BTMouseReport o;
    int i, sum;

    ok(BT_MouseMapParse(kMouse, sizeof kMouse, &m), "a mouse");
    ok(!BT_PadMapParse(kMouse, sizeof kMouse, &m), "is no pad");
    ok(!BT_MouseMapParse(kPad, sizeof kPad, &m), "a pad is no mouse");
    for (i = 0; i < (int)sizeof kMouse; i++) (void)BT_MouseMapParse(kMouse, (unsigned short)i, &m);
    (void)BT_MouseMapParse(kMouse, sizeof kMouse, &m);
    ok(BT_MouseMapDecode(&m, r, 8, &o) && o.dx == -2 && o.dy == 2 && o.buttons == 5
       && o.hasWheel && o.wheel == -1, "motion, buttons, wheel");
    r[1] = 1; ok(!BT_MouseMapDecode(&m, r, 8, &o), "another report");
    r[1] = 3; ok(!BT_MouseMapDecode(&m, r, 4, &o), "cut short");

    begin(1, -300, 5);
    ok(BT_DecodeMouseReport(R, N, &o) && o.dx == -300 && o.dy == 5 && o.buttons == 1 && !o.wheel,
       "fingers do not disturb the motion");
    finger(3, 100, 4); ok(BT_DecodeMouseReport(R, N, &o) && o.dx == -300, "nor does one on it");
    ok(!BT_DecodeMouseReport(R, 20, &o), "an odd length");

    ok(one(9, 0, 3) == 0, "down");
    for (sum = 0, i = 5; i <= 80; i += 5) sum += one(9, i, 4);
    ok(sum == 0, "a tremble");
    for (; i <= 800; i += 5) sum += one(9, i, 4);
    ok(sum == 10, "up is up");
    ok(one(9, 800, 0) == 0 && one(9, -900, 4) == 0, "gone and back elsewhere");
    (void)one(9, 0, 3); (void)one(9, -100, 4); ok(one(9, -240, 4) == -2, "down is down, below zero");

    begin(0, 0, 0); finger(1, 0, 3); finger(2, 0, 3); (void)BT_TouchLines(&T, R, N);
    begin(0, 0, 0); finger(1, 3, 4); finger(2, 100, 4); (void)BT_TouchLines(&T, R, N);
    begin(0, 0, 0); finger(1, 3, 4); finger(2, 180, 4); ok(BT_TouchLines(&T, R, N) == 1, "one rests, one moves");
    begin(0, 20, 0); finger(2, 400, 4); ok(BT_TouchLines(&T, R, N) == 0, "the mouse is moving");
    ok(one(2, 900, 4) == 0, "and that is forgotten");
    begin(1, 0, 0); finger(2, 1500, 4); ok(BT_TouchLines(&T, R, N) == 0, "a click");
    begin(0, 0, 0); for (i = 0; i < 16; i++) finger(i, -2048, 3); (void)BT_TouchLines(&T, R, N);
    begin(0, 0, 0); for (i = 0; i < 16; i++) finger(i, 2047, 4); (void)BT_TouchLines(&T, R, N);
    printf(bad ? "%d checks FAILED\n" : "all wheel tests passed\n", bad);
    return bad != 0;
}
