/* Host test for the gamepad decoder and the key events it produces. */
#include <stdio.h>
#include "../src/bt_bootreport.h"

static int fails;
static void ok(int c, const char *what)
{
    printf("  %s %s\n", c ? "ok  " : "FAIL", what);
    if (!c) fails++;
}

static BTHidReport pad(unsigned hat, unsigned x, unsigned y, unsigned buttons)
{
    unsigned char p[11] = { 0xA1, 0x03, 0, 0, 0, 0x80, 0x80, 0, 0, 0, 0 };
    BTHidReport r = { 0 };
    p[2] = (unsigned char)hat; p[3] = (unsigned char)x; p[4] = (unsigned char)y;
    p[9] = (unsigned char)buttons; p[10] = (unsigned char)(buttons >> 8);
    ok(BT_DecodeGamepad(p, 11, &r) == 1, "report accepted");
    return r;
}

static int has(const BTHidReport *r, unsigned char k)
{
    int i;
    for (i = 0; i < r->nKeys; i++) if (r->keys[i] == k) return 1;
    return 0;
}

int main(void)
{
    static const unsigned char kArrows[8][2] = {
        {0x52,0}, {0x52,0x4F}, {0x4F,0}, {0x4F,0x51}, {0x51,0}, {0x51,0x50}, {0x50,0}, {0x50,0x52}
    };
    unsigned char bad[11] = { 0xA1, 0x03 };
    unsigned char batt[3] = { 0xA1, 0x06, 0x64 };
    BTHidReport r;
    BTMouseReport m;
    BTKeyState st;
    unsigned short ev[BT_MAX_KEY_EVENTS];
    int i;

    r = pad(8, 0x80, 0x7F, 0);
    ok(r.nKeys == 0 && r.mods == 0, "at rest: nothing held");
    r = pad(0x0F, 0x80, 0x80, 0);
    ok(r.nKeys == 0, "hat 0x0F is centred too");
    for (i = 0; i < 8; i++) {
        r = pad((unsigned)i, 0x80, 0x80, 0);
        ok(r.nKeys == (kArrows[i][1] ? 2 : 1) && has(&r, kArrows[i][0])
           && (!kArrows[i][1] || has(&r, kArrows[i][1])), "d-pad direction");
    }
    r = pad(8, 0x00, 0xFF, 0);
    ok(r.nKeys == 2 && has(&r, 0x50) && has(&r, 0x51), "stick down-left");
    r = pad(2, 0x00, 0x80, 0);
    ok(r.nKeys == 0, "d-pad right against stick left cancels");
    r = pad(8, 0x80, 0x80, 0x0001);
    ok(r.nKeys == 1 && has(&r, 0x28), "button 1 is Return");
    r = pad(8, 0x80, 0x80, 0x0800);
    ok(r.nKeys == 1 && has(&r, 0x13), "button 12 is P");
    r = pad(8, 0x80, 0x80, 0x0058);
    ok(r.nKeys == 0 && r.mods == (BT_MOD_LCTRL | BT_MOD_LSHIFT | BT_MOD_LALT), "modifiers");
    r = pad(1, 0x80, 0x80, 0xFFFF);
    ok(r.nKeys == BT_BOOT_MAX_KEYS && has(&r, 0x52) && has(&r, 0x4F), "all held keeps directions");

    BT_KeyStateInit(&st);
    r = pad(0, 0x80, 0x80, 0x0002);
    ok(BT_KeyEvents(&st, &r, ev, BT_MAX_KEY_EVENTS) == 2, "two presses");
    ok(BT_KeyEvents(&st, &r, ev, BT_MAX_KEY_EVENTS) == 0, "held: no repeats");
    r = pad(8, 0x80, 0x80, 0);
    ok(BT_KeyEvents(&st, &r, ev, BT_MAX_KEY_EVENTS) == 2
       && (ev[0] & BT_KEYEV_UP) && (ev[1] & BT_KEYEV_UP), "two releases");

    ok(BT_DecodeGamepad(bad, 10, &r) == 0, "wrong length refused");
    bad[1] = 0x01;
    ok(BT_DecodeGamepad(bad, 11, &r) == 0, "keyboard report refused");
    bad[1] = 0x03;
    ok(BT_DecodeHidReport(bad, 11, &r) == 0, "pad report is not a keyboard report");
    ok(BT_DecodeMouseReport(bad, 11, &m) == 0, "nor a mouse report");
    ok(BT_DecodeMouseReport(batt, 3, &m) == 0, "pad battery is not motion");

    if (fails) { printf("\n%d FAILURE(S)\n", fails); return 1; }
    printf("\nall gamepad tests passed\n");
    return 0;
}
