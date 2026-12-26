/* From github.com/brunocastello/MacOS9-Trackpad, unchanged but for this line and one include.
 *
 * Two-finger scrolling for Mac OS 9. 68K code that the trackpad driver carries, copies to the system
 * heap and runs once; the driver puts the event filter in place later, when two fingers first scroll,
 * so that none of this runs while the system is starting up.
 *
 * The driver counts ticks. When the front application asks for an event and has nothing to do, and the
 * pointer is over its front window, a click on an arrow of that window's scroll bar is posted. The
 * application then calls TrackControl with its own scrolling procedure, which the patch here runs once
 * per line.
 * Written with the help of Claude (Anthropic). */
#include <MacTypes.h>
#include <MacMemory.h>
#include <Memory.h>
#include <Events.h>
#include <Gestalt.h>
#include <Quickdraw.h>
#include <MacWindows.h>
#include <Controls.h>
#include <Processes.h>
#include <Patches.h>
#include "Retro68Runtime.h"
#include "sc_shared.h"
#include "tp_shared.h"

#define kTrackControl 0xA968
#define kStillDown    0xA973
#define kMouseLoc     ((const Point *)0x830)
#define kUpPart       20
#define kDownPart     21
#define kMaxLines     16

typedef pascal short (*TrackProc)(ControlHandle, Point, void *);
typedef pascal void (*ActionProc)(ControlHandle, short);

static ScBlock        gSc;
unsigned long         gOldGNE, gOldStill;
long                  gStillCount;      /* StillDown answers "yes" this many more times */
static unsigned long  gOldTrack;
static TpScrollBlock *gDrv;
static long           gSeen, gRest;     /* gRest: eighths of a line not yet scrolled */
static ControlHandle  gFake;            /* the bar whose made-up click is on its way */
static short          gFakePart;
static long           gFakeLines;
static Point          gFakeLocal;
static ProcessSerialNumber gFakeApp;

void TPGNEEntry(void);
void TPStillDown(void);
void TPLook(const EventRecord *ev);

__asm__(
"   .text\n"
/* The event filter gets the event in A1; every register goes on to the previous filter unchanged. */
"   .globl TPGNEEntry\n"
"TPGNEEntry:\n"
"   movem.l %d0-%d2/%a0-%a1, -(%sp)\n"
"   move.l  %a1, -(%sp)\n"
"   jsr     TPLook\n"
"   addq.l  #4, %sp\n"
"   movem.l (%sp)+, %d0-%d2/%a0-%a1\n"
"   tst.l   gOldGNE\n"
"   beq.s   1f\n"
"   move.l  gOldGNE, -(%sp)\n"
"1: rts\n"
/* An application may ask whether the button is still down before it tracks a click. */
"   .globl TPStillDown\n"
"TPStillDown:\n"
"   tst.l   gStillCount\n"
"   ble.s   2f\n"
"   subq.l  #1, gStillCount\n"
"   move.b  #1, 4(%sp)\n"
"   rts\n"
"2: move.l  gOldStill, -(%sp)\n"
"   rts\n"
);

static pascal short TPTrack(ControlHandle c, Point start, void *action)
{
    if (gFake && (c == gFake || (start.h == gFakeLocal.h && start.v == gFakeLocal.v))) {
        short part = gFakePart;
        long n = gFakeLines;
        gFake = 0;
        gStillCount = 0;
        gSc.handled++;
        if (action == (void *)-1L) action = (void *)(*c)->contrlAction;
        if (action && action != (void *)-1L)
            while (n-- > 0) { ((ActionProc)action)(c, part); gSc.lines++; }
        return part;
    }
    return ((TrackProc)gOldTrack)(c, start, action);
}

/* The window's rightmost vertical scroll bar that can move. */
static ControlHandle VerticalBar(WindowPeek w)
{
    ControlHandle c, best = 0;
    int n;
    for (c = (ControlHandle)w->controlList, n = 0; c && *c && n < 64; c = (*c)->nextControl, n++) {
        const Rect *r = &(*c)->contrlRect;
        short wide = r->right - r->left, high = r->bottom - r->top;
        if (!(*c)->contrlVis || (UInt8)(*c)->contrlHilite == 255 || (*c)->contrlMax <= (*c)->contrlMin) continue;
        if (wide < 14 || wide > 17 || high < 48) continue;
        if (!best || r->left > (*best)->contrlRect.left) best = c;
    }
    return best;
}

/* Where the wanted arrow is: the Appearance settings may put both arrows at one end. */
static Boolean ArrowPoint(ControlHandle c, short part, Point *where)
{
    const Rect r = (*c)->contrlRect;
    Point p;
    p.h = (r.left + r.right) / 2;
    for (p.v = r.top + 4; p.v < r.bottom; p.v += 6)
        if (TestControl(c, p) == part) { *where = p; return true; }
    return false;
}

/* Runs inside whichever application is asking for an event. */
void TPLook(const EventRecord *ev)
{
    ProcessSerialNumber front, me;
    Boolean same = false;
    WindowPtr window, under;
    ControlHandle bar;
    GrafPtr old;
    Point where, local;
    EvQElPtr q;
    short part;
    long pending, value;

    gSc.events++;
    if (!gOldTrack) {                   /* noted now, after every extension has made its own patches */
        gOldStill = (unsigned long)NGetTrapAddress(kStillDown, ToolTrap);
        gOldTrack = (unsigned long)NGetTrapAddress(kTrackControl, ToolTrap);
    }
    /* A program's patches are its own, so each application is patched from inside it. Only over the
     * original routine: the patch goes on to one saved address. */
    if ((unsigned long)NGetTrapAddress(kTrackControl, ToolTrap) == gOldTrack)
        NSetTrapAddress((UniversalProcPtr)&TPTrack, kTrackControl, ToolTrap);
    if ((unsigned long)NGetTrapAddress(kStillDown, ToolTrap) == gOldStill)
        NSetTrapAddress((UniversalProcPtr)&TPStillDown, kStillDown, ToolTrap);

    if (ev->what != nullEvent) return;
    if (GetCurrentProcess(&me) != noErr) return;
    if (gFake && SameProcess(&me, &gFakeApp, &same) == noErr && same) {
        gFake = 0;
        gStillCount = 0;
        gSc.missed++;
    }

    if (!gDrv) {
        if (Gestalt(kTpScrollSelector, &value) != noErr || ((TpScrollBlock *)value)->magic != kTpScrollMagic)
            return;
        gDrv = (TpScrollBlock *)value;
        gSeen = gDrv->lines;
    }
    pending = gDrv->lines - gSeen;
    if (pending == 0) return;
    if (TickCount() - gDrv->tick > 30) { gSeen += pending; return; }        /* stale: drop it */
    if (GetFrontProcess(&front) != noErr || SameProcess(&me, &front, &same) != noErr || !same) return;
    gSeen += pending;
    if (Button()) return;

    gRest += pending * (long)gSc.speed;
    pending = gRest / 8;
    gRest -= pending * 8;
    if (pending == 0) return;
    part = pending > 0 ? kDownPart : kUpPart;
    if (pending < 0) pending = -pending;
    if (pending > kMaxLines) pending = kMaxLines;

    window = FrontWindow();
    if (!window || ((unsigned long)window & 1)) return;
    under = 0;
    (void)FindWindow(*kMouseLoc, &under);
    if (under != window) { gSc.outside++; return; }     /* scroll only what the pointer is over */
    bar = VerticalBar((WindowPeek)window);
    if (!bar) { gSc.noBar++; return; }

    GetPort(&old);
    SetPort((GrafPtr)window);
    if (!ArrowPoint(bar, part, &where)) { SetPort(old); gSc.noBar++; return; }
    local = where;
    LocalToGlobal(&where);
    SetPort(old);

    gFake = bar;
    gFakePart = part;
    gFakeLines = pending;
    gFakeApp = me;
    gFakeLocal = local;
    gStillCount = 3;
    gSc.clicks++;

    /* Real events in the queue, moved to the arrow. */
    if (PPostEvent(mouseDown, 0, &q) == noErr) { q->evtQWhere = where; q->evtQModifiers = 0; }
    if (PPostEvent(mouseUp, 0, &q) == noErr) { q->evtQWhere = where; q->evtQModifiers = btnState; }
}

void _start(void)
{
    long old;

    RETRO68_RELOCATE();
    Retro68CallConstructors();

    if (Gestalt(kScSelector, &old) == noErr) return;

    gSc.magic = kScMagic;
    gSc.speed = 4;
    gSc.entry = (unsigned long)&TPGNEEntry;
    gSc.oldSlot = (unsigned long)&gOldGNE;
    (void)NewGestaltValue(kScSelector, (long)&gSc);
}
