/*
 * sbc_bench.c -- SBC Speed: can this Mac encode SBC, the sound format of Bluetooth
 * headphones, in real time? No Bluetooth involved.
 *
 * Test 1: the encoder alone, as fast as it goes, and whether its bytes are the ones the
 *         build host gets (tests/test_sbc_bench.c).
 * Test 2: one minute the way a driver would do it. A Time Manager task encodes the audio
 *         that has come due every 20 ms, at interrupt level, while the user works. Its delays
 *         say how much sound must be kept in reserve.
 *
 * The results go to the window and to "SBC Speed Log" beside the program.
 */
#include <Events.h>
#include <Files.h>
#include <Fonts.h>
#include <Gestalt.h>
#include <Menus.h>
#include <Quickdraw.h>
#include <Script.h>
#include <Timer.h>
#include <Windows.h>
#include <stdio.h>
#include <string.h>

#include "sbc_bench_core.h"

#define kLines      26
#define kPeriodMs   20
#define kLiveMs     60000L
#define kPasses     20              /* of about one second of audio each */

static short     gPcm[kClipShorts];
static WindowPtr gWin;
static char      gText[kLines][100];
static short     gN;
static Boolean   gQuit;

/* Test 2. Written by the task, read here. */
static struct {
    TMTask        tm;               /* first: the task gets its address */
    volatile long run, done;
    unsigned long t0, last, frames, busy, longest, worstGap, worstLate, calls;
    unsigned long gap[5];           /* up to 25, 40, 100, 250 ms, more */
    long          at;
} gLive;

static unsigned long Micros(void)       /* wraps after 71 minutes; only differences count */
{
    UnsignedWide w;
    Microseconds(&w);
    return w.lo;
}

/* ---- window and log ---- */

static void Redraw(void)
{
    short i;
    SetPort(gWin);
    EraseRect(&gWin->portRect);
    TextFont(kFontIDMonaco);
    TextSize(9);
    for (i = 0; i < gN; i++) {
        MoveTo(10, (short)(18 + i * 13));
        DrawText(gText[i], 0, (short)strlen(gText[i]));
    }
}

static void Say(const char *s)
{
    if (gN < kLines) {
        strncpy(gText[gN], s, sizeof gText[0] - 1);
        gN++;
    }
    Redraw();
}

static void SayAgain(const char *s) { if (gN > 0) gN--; Say(s); }

static void Events(long sleep)
{
    EventRecord e;
    WindowPtr   w;
    if (!WaitNextEvent(everyEvent, &e, sleep, NULL)) return;
    switch (e.what) {
    case updateEvt:
        BeginUpdate((WindowPtr)e.message);
        Redraw();
        EndUpdate((WindowPtr)e.message);
        break;
    case keyDown:
        if ((e.modifiers & cmdKey) != 0) {
            char c = (char)(e.message & charCodeMask);
            if (c == 'q' || c == 'Q' || c == '.') gQuit = true;
        }
        break;
    case mouseDown:
        switch (FindWindow(e.where, &w)) {
        case inMenuBar: (void)MenuSelect(e.where); HiliteMenu(0); break;
        case inDrag:    DragWindow(w, e.where, &qd.screenBits.bounds); break;
        case inGoAway:  if (TrackGoAway(w, e.where)) gQuit = true; break;
        case inContent: if (w != FrontWindow()) SelectWindow(w); break;
        default: break;
        }
        break;
    default:
        break;
    }
}

static Boolean SaveLog(void)
{
    FSSpec spec;
    short  ref, i;
    long   n;
    OSErr  e = FSMakeFSSpec(0, 0, "\pSBC Speed Log", &spec);
    if (e == fnfErr) e = FSpCreate(&spec, 'ttxt', 'TEXT', smSystemScript);
    if (e != noErr || FSpOpenDF(&spec, fsRdWrPerm, &ref) != noErr) return false;
    e = SetEOF(ref, 0);
    for (i = 0; i < gN && e == noErr; i++) {
        n = (long)strlen(gText[i]);
        if (n > 0) e = FSWrite(ref, &n, gText[i]);
        n = 1;
        if (e == noErr) e = FSWrite(ref, &n, "\r");
    }
    if (FSClose(ref) != noErr) return false;
    return (Boolean)(e == noErr);
}

/* ---- test 1 ---- */

static void Speed(int bitpool, unsigned long want, const char *name)
{
    char          s[100];
    unsigned long total = 0, worst = 0, crc = 0;
    long          audio = (long)kClipFrames * kFrameSamples * 1000L / 441 * 10;    /* us a pass */
    short         pass, i;
    int           len;

    Bench_Start(bitpool);
    for (i = 0; i < kClipFrames; i++) {
        unsigned char *p = Bench_Frame(gPcm + (long)i * kFrameSamples * 2, &len);
        crc = Bench_Crc(crc, p, len);
    }
    for (pass = 0; pass < kPasses && !gQuit; pass++) {
        unsigned long t = Micros();
        for (i = 0; i < kClipFrames; i++)
            (void)Bench_Frame(gPcm + (long)i * kFrameSamples * 2, &len);
        t = Micros() - t;
        total += t;
        if (t > worst) worst = t;
        Events(0);
    }
    if (pass == 0) return;
    total /= pass;
    sprintf(s, "%s  average %lu.%02lu%% of the processor, slowest pass %lu.%02lu%%", name,
            total * 100 / (audio / 100) / 100, total * 100 / (audio / 100) % 100,
            worst * 100 / (audio / 100) / 100, worst * 100 / (audio / 100) % 100);
    Say(s);
    sprintf(s, "                one frame (2.9 ms of sound) takes %lu us; bytes %s (%08lX)",
            total / kClipFrames, crc == want ? "correct" : "WRONG", crc);
    Say(s);
}

/* ---- test 2 ---- */

/* Interrupt level. */
static pascal void LiveTask(TMTaskPtr t)
{
    unsigned long now = Micros(), due, gap, late;
    int len;

    (void)t;
    if (!gLive.run) { gLive.done = 1; return; }
    if (gLive.calls++ == 0) gLive.t0 = now;
    else {
        gap = now - gLive.last;
        if (gap > gLive.worstGap) gLive.worstGap = gap;
        gLive.gap[gap <= 25000 ? 0 : gap <= 40000 ? 1 : gap <= 100000 ? 2 : gap <= 250000 ? 3 : 4]++;
    }
    gLive.last = now;

    /* All the frames that have come due: 44100 / 128 a second. */
    due = (now - gLive.t0) / 1000 * 441 / 1280 + 1;
    if (due > gLive.frames) {
        late = due - gLive.frames;
        if (late > gLive.worstLate) gLive.worstLate = late;
    }
    while (gLive.frames < due) {
        (void)Bench_Frame(gPcm + gLive.at * kFrameSamples * 2, &len);
        if (++gLive.at == kClipFrames) gLive.at = 0;
        gLive.frames++;
    }
    now = Micros() - now;
    gLive.busy += now;
    if (now > gLive.longest) gLive.longest = now;
    PrimeTime((QElemPtr)&gLive.tm, kPeriodMs);
}

static void Live(void)
{
    char          s[100];
    unsigned long start, passed = 0, shown = 999, all;

    Bench_Start(kBitpoolHigh);
    memset(&gLive, 0, sizeof gLive);
    gLive.tm.tmAddr = NewTimerUPP(LiveTask);
    gLive.run = 1;
    InsXTime((QElemPtr)&gLive.tm);
    start = TickCount();
    PrimeTime((QElemPtr)&gLive.tm, kPeriodMs);
    Say("");
    while (!gQuit && (passed = (TickCount() - start) * 50 / 3) < kLiveMs) {
        unsigned long left = (kLiveMs - passed + 999) / 1000;
        if (left != shown) {
            sprintf(s, "  USE THE MAC NOW: %lu seconds left", left);
            SayAgain(s);
            shown = left;
        }
        Events(6);
    }
    gLive.run = 0;
    RmvTime((QElemPtr)&gLive.tm);           /* no call comes after this */
    DisposeTimerUPP(gLive.tm.tmAddr);

    all = (gLive.last - gLive.t0) / 1000;
    if (gLive.calls < 2 || all == 0) { SayAgain("  the timer never ran"); return; }
    sprintf(s, "  %lu frames in %lu.%lu s, %lu calls", gLive.frames, all / 1000, all / 100 % 10,
            gLive.calls);
    SayAgain(s);
    sprintf(s, "  processor used    %lu.%02lu%%", gLive.busy / all / 10,
            gLive.busy / all * 10 % 100);
    Say(s);
    sprintf(s, "  longest call      %lu us", gLive.longest);
    Say(s);
    sprintf(s, "  longest wait      %lu.%lu ms between calls (20 is on time)",
            gLive.worstGap / 1000, gLive.worstGap / 100 % 10);
    Say(s);
    sprintf(s, "  most at once      %lu frames (7 is normal)", gLive.worstLate);
    Say(s);
    sprintf(s, "  waits             to 25 ms: %lu   40: %lu   100: %lu   250: %lu   more: %lu",
            gLive.gap[0], gLive.gap[1], gLive.gap[2], gLive.gap[3], gLive.gap[4]);
    Say(s);
}

int main(void)
{
    Rect r;
    char s[100];
    long mach = 0, clk = 0, cpu = 0, sys = 0, vm = 0;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    InitCursor();
    SetRect(&r, 30, 60, 570, 60 + kLines * 13 + 16);
    gWin = NewWindow(NULL, &r, "\pSBC Speed", true, documentProc, (WindowPtr)-1L, true, 0);
    if (gWin == NULL) return 1;

    (void)Gestalt(gestaltMachineType, &mach);
    (void)Gestalt(gestaltProcClkSpeed, &clk);
    (void)Gestalt(gestaltNativeCPUtype, &cpu);
    (void)Gestalt(gestaltSystemVersion, &sys);
    (void)Gestalt(gestaltVMAttr, &vm);
    Say("SBC Speed 1.0 -- can this Mac encode sound for Bluetooth headphones?");
    sprintf(s, "machine %ld, processor 0x%lX at %lu MHz, Mac OS %lX, virtual memory %s",
            mach, (unsigned long)cpu, (unsigned long)clk / 1000000UL, (unsigned long)sys,
            (vm & 1) ? "on" : "off");
    Say(s);
    Say("");
    Say("TEST 1: the encoder alone (100% would be too slow)");
    Bench_MakeClip(gPcm);
    Speed(kBitpoolHigh,   kCrcHigh,   "  high quality  ");
    if (!gQuit) Speed(kBitpoolMiddle, kCrcMiddle, "  middle quality");
    if (!gQuit) {
        Say("");
        Say("TEST 2: high quality for one minute, in the background. Meanwhile move the");
        Say("pointer, open folders, copy a file, hold a menu open for a few seconds.");
        Live();
    }
    if (!gQuit) {
        Say("");
        Say(SaveLog() ? "Done. Saved in the file SBC Speed Log, beside this program."
                      : "Done, but the log could not be saved. Please take a picture.");
        Say("Close the window to quit.");
        while (!gQuit) Events(30);
    }
    return 0;
}
