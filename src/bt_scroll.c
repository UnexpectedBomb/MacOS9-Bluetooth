/*
 * bt_scroll.c -- scrolling, with the code of the MacOS9-Trackpad driver (scroll/hook.c), where
 * it was made and tested. Mac OS 9 has no scroll wheel event: that code makes the program in
 * front call TrackControl for its scroll bar, and there runs the program's own scrolling
 * procedure once per line. It is 68K code, carried here as bytes, and it lives in the system
 * heap for good, so nothing has to be undone when this driver goes away.
 *
 * With the trackpad driver installed too there is one copy, whoever loads first, and one count
 * of lines, the trackpad's. That driver puts the event filter in at its own first scroll and does
 * not look whether it is in already, which would make the filter call itself for ever. So when
 * it goes in from here it does so behind a few instructions that step aside in that case.
 */
#include <Events.h>
#include <Gestalt.h>
#include <MacMemory.h>
#include <MixedMode.h>
#include <Processes.h>
#include "bt_a2dp.h"
#include "bt_avshare.h"
#include "bt_defer.h"
#include "bt_scroll.h"
#include "../scroll/sc_shared.h"
#include "../scroll/tp_shared.h"

#define kGNEFilter   ((volatile unsigned long *)0x29A)
#define kApplZone    ((volatile unsigned long *)0x2AA)
#define kMaxOwed     64
#define kLookTicks   60UL       /* how often the counters are looked at */

extern const unsigned char kScrollCode[];       /* made by scripts/bin-to-c.py */
extern const unsigned long kScrollCodeSize;

static ScBlock                *gHook;
static TpScrollBlock * volatile gCount;         /* set when all is ready */
static volatile long           gEighths;        /* of a line, not handed on yet; down positive */
static unsigned long           gLooked, gSaid;

static void Say(unsigned long what)             /* once each: the log is short */
{
    if (gSaid & (1UL << what)) return;
    gSaid |= 1UL << what;
    BT_AvLog(kAvLogScroll, what);
}

/* During startup, as the trackpad driver does. It sets itself up; nothing calls it yet. */
void BT_ScrollLoad(void)
{
    static int    done;
    Ptr           code;
    unsigned long zone;
    long          v;

    if (done) return;
    done = 1;
    if (Gestalt(kScSelector, &v) != noErr) {
        code = NewPtrSys((Size)kScrollCodeSize);
        if (code == NULL) return;
        BlockMove(kScrollCode, code, (Size)kScrollCodeSize);    /* flushes the caches */
        /* With no application zone it puts its globals in the system heap. */
        zone = *kApplZone;
        *kApplZone = 0;
        (void)CallUniversalProc((UniversalProcPtr)code, 0);
        *kApplZone = zone;
        if (Gestalt(kScSelector, &v) != noErr) return;
    }
    if (((ScBlock *)v)->magic == kScMagic) gHook = (ScBlock *)v;
}

/* Interrupt level. The code scrolls speed/8 lines for each count. */
void BT_ScrollBy(short lines)
{
    TpScrollBlock *b = gCount;
    unsigned long  now;
    long           n, speed;

    if (lines == 0 || gHook == NULL) return;
    now = TickCount();
    if (b == NULL || now - gLooked > kLookTicks) { gLooked = now; BT_DeferRequest(); }
    if (b == NULL) return;
    if (lines > kMaxOwed)  lines = kMaxOwed;
    if (lines < -kMaxOwed) lines = -kMaxOwed;
    if (gEighths * lines > 0) gEighths = 0;     /* the other way: at once */
    gEighths -= (long)lines * 8;
    speed = (long)gHook->speed;
    if (speed <= 0) return;
    n = gEighths / speed;
    gEighths -= n * speed;
    if (n == 0) return;
    b->lines += n;
    b->tick   = now;
}

static int FinderRuns(void)
{
    ProcessSerialNumber psn;
    ProcessInfoRec      info;
    psn.highLongOfPSN = 0;
    psn.lowLongOfPSN  = kNoProcess;
    while (GetNextProcess(&psn) == noErr) {
        BlockZero(&info, sizeof info);
        info.processInfoLength = sizeof info;
        if (GetProcessInformation(&psn, &info) == noErr && info.processSignature == 'MACS') return 1;
    }
    return 0;
}

/* "While the saved filter is the one we saved, go to the scrolling code; else the trackpad
 * driver has put it in itself: go on to that one." No register is touched. */
static int PutFilterIn(void)
{
    unsigned short c[15], *at = (unsigned short *)NewPtrSys((Size)sizeof c);
    unsigned long  old, next;

    if (at == NULL) return 0;
    old  = *kGNEFilter;
    next = old != 0 ? old : (unsigned long)(at + 14);           /* nobody: our RTS */
#define LONG(i, v) (c[i] = (unsigned short)((v) >> 16), c[(i) + 1] = (unsigned short)(v))
    c[0]  = 0x2F39; LONG(1, gHook->oldSlot);    /*    move.l oldSlot, -(sp) */
    c[3]  = 0x0C97; LONG(4, old);               /*    cmpi.l #old, (sp)     */
    c[6]  = 0x6608;                             /*    bne.s  1f             */
    c[7]  = 0x2EBC; LONG(8, gHook->entry);      /*    move.l #entry, (sp)   */
    c[10] = 0x4E75;                             /*    rts                   */
    c[11] = 0x2EBC; LONG(12, next);             /* 1: move.l #next, (sp)    */
    c[14] = 0x4E75;                             /*    rts                   */
#undef LONG
    BlockMove(c, at, (Size)sizeof c);
    *(volatile unsigned long *)gHook->oldSlot = old;
    *kGNEFilter = (unsigned long)at;
    return 1;
}

static void GetReady(void)
{
    TpScrollBlock *b = NULL;
    long           v;

    if (!FinderRuns()) return;                  /* the next scroll asks again */
    if (Gestalt(kTpScrollSelector, &v) == noErr && ((TpScrollBlock *)v)->magic == kTpScrollMagic) {
        b = (TpScrollBlock *)v;
        Say(kScrollShared);
    } else {
        b = (TpScrollBlock *)NewPtrSysClear((Size)sizeof *b);
        if (b == NULL) return;
        b->magic = kTpScrollMagic;
        if (NewGestaltValue(kTpScrollSelector, (long)b) != noErr) {
            DisposePtr((Ptr)b);
            return;
        }
    }
    if (gHook->events == 0 && *kGNEFilter != gHook->entry && !PutFilterIn()) return;
    gCount = b;
    Say(kScrollReady);
}

void BT_ScrollServiceAtTask(void)
{
    if (gHook == NULL || gLooked == 0) return;
    if (gCount == NULL) { GetReady(); return; }
    if (gHook->handled != 0) Say(kScrollDone);
    if (gHook->missed  != 0) Say(kScrollMissed);
    if (gHook->noBar   != 0) Say(kScrollNoBar);
    if (gHook->outside != 0) Say(kScrollOutside);
}
