/*
 * bt_audiowin.c -- the Sound Test window: plays the driver's test tune on headphones or a
 * speaker, shows how the connection does, and saves "Bluetooth Audio Log" when asked to.
 */
#include <Appearance.h>
#include <Controls.h>
#include <ControlDefinitions.h>
#include <Events.h>
#include <Files.h>
#include <Folders.h>
#include <Fonts.h>
#include <Gestalt.h>
#include <Quickdraw.h>
#include <Script.h>
#include <Sound.h>
#include <ToolUtils.h>
#include <Windows.h>
#include <stdio.h>
#include <string.h>

#include "bt_audiowin.h"
#include "../src/bt_sndlink.h"
#include "bt_padwin.h"          /* PanelRedraw, PanelMenusModal */

#define kWide    420
#define kHigh    236
#define kLines   7
#define kRowTop  58
#define kRowH    18
#define kChars   80

static const BTAudioShare *gSh;
static WindowPtr           gAWin;
static const char         *gName;
static char                gShown[kLines][kChars];
static const char *const   kTitles[kLines] = {
    "Status:", "Format:", "Packets:", "Sound lost:", "Longest pause:", "Longest wait:", "Encoding:"
};

static const char *StateText(void)
{
    static const char *const kText[] = {
        "Not connected", "Waiting to connect", "Connecting", "Agreeing on the format",
        "Connected", "Starting", "Playing the test tune"
    };
    unsigned long s = gSh->state;
    if (s == kAvPlaying && gSh->live) return "Playing the sound of this Mac";
    return s <= kAvPlaying ? kText[s] : "?";
}

static const char *ModeText(unsigned long m)
{
    return m == 0 ? "mono" : m == 1 ? "dual channel" : m == 2 ? "stereo" : "joint stereo";
}

static void LineText(short i, char *s)
{
    s[0] = 0;
    if (i != 0 && gSh->rate == 0) return;
    switch (i) {
    case 0: strcpy(s, StateText()); break;
    case 1: sprintf(s, "SBC, %lu Hz, %s, bitpool %lu", gSh->rate, ModeText(gSh->mode),
                    gSh->bitpool); break;
    case 2: sprintf(s, "%lu sent, %lu refused", gSh->packets, gSh->sendErrs); break;
    case 3: sprintf(s, "%lu of %lu frames", gSh->dropped, gSh->made + gSh->dropped); break;
    case 4: sprintf(s, "%lu ms between packets", gSh->worstGapMs); break;
    case 5: sprintf(s, "%lu ms for the radio", gSh->worstWaitMs); break;
    case 6: sprintf(s, "%lu us at most", gSh->worstEncodeUs); break;
    default: break;
    }
}

static void Draw(const char *s) { DrawText(s, 0, (short)strlen(s)); }

static void DrawLine(short i)
{
    Rect r;
    short y = (short)(kRowTop + i * kRowH);
    SetRect(&r, 130, (short)(y - 12), kWide - 10, (short)(y + 5));
    EraseRect(&r);
    MoveTo(130, y);
    Draw(gShown[i]);
}

static void DrawAll(void)
{
    short i;
    SetPort(gAWin);
    EraseRect(&gAWin->portRect);
    TextFont(systemFont); TextSize(12);
    MoveTo(20, 28);
    Draw(gName);
    TextFont(applFont); TextSize(10);
    for (i = 0; i < kLines; i++) {
        MoveTo(20, (short)(kRowTop + i * kRowH));
        Draw(kTitles[i]);
        LineText(i, gShown[i]);
        DrawLine(i);
    }
    MoveTo(20, kHigh - 42);
    Draw("Left ear, right ear, then a melody in both, for 25 seconds.");
    DrawControls(gAWin);
}

static void DrawChanges(void)
{
    char  s[kChars];
    short i;
    SetPort(gAWin);
    TextFont(applFont); TextSize(10);
    for (i = 0; i < kLines; i++) {
        LineText(i, s);
        if (strcmp(s, gShown[i]) != 0) { strcpy(gShown[i], s); DrawLine(i); }
    }
}

/* ---- the log ---- */

static const char *const kCodes[] = {
    "-", "asked", "connect", "control channel", "SBC it takes", "other codec", "format agreed",
    "sound channel", "payload/frames", "start", "started", "suspended", "stopped",
    "sound channel closed", "control channel closed", "rejected", "tune ended", "gave up",
    "send refused", "cannot send this format", "Mac's sound", "no answer",
    "out of range", "hands-free service", "hands-free channel", "hands-free AT+", "battery",
    "buttons channel", "button", "to iTunes",
    "touch", "scroll"
};

static OSErr Put(short ref, const char *s)
{
    long n = (long)strlen(s);
    return FSWrite(ref, &n, s);
}

static Boolean SaveLog(void)
{
    FSSpec        spec;
    short         v, ref, i;
    long          dir;
    unsigned long k, first;
    char          s[256], t[kChars];
    OSErr         e;

    if (FindFolder(kOnSystemDisk, kDesktopFolderType, kCreateFolder, &v, &dir) != noErr) return false;
    e = FSMakeFSSpec(v, dir, "\pBluetooth Audio Log", &spec);
    if (e == fnfErr) e = FSpCreate(&spec, 'ttxt', 'TEXT', smSystemScript);
    if (e != noErr || FSpOpenDF(&spec, fsRdWrPerm, &ref) != noErr) return false;
    e = SetEOF(ref, 0);
    sprintf(s, "Bluetooth Audio Log 1\rdevice %06lX%06lX\r", gSh->hi, gSh->lo);
    if (e == noErr) e = Put(ref, s);
    for (i = 0; i < kLines && e == noErr; i++) {
        LineText(i, t);
        sprintf(s, "%s %s\r", kTitles[i], t);
        e = Put(ref, s);
    }
    sprintf(s, "blocks %lu, subbands %lu, snr %lu, payload %lu, frames a packet %lu, "
               "made %lu, sent %lu\r\r", gSh->blocks, gSh->subbands, gSh->snr, gSh->payload,
            gSh->perPacket, gSh->made, gSh->sent);
    if (e == noErr) e = Put(ref, s);
    /* the sound output's side */
    {
        long         g = 0;
        BTSoundLink *k;
        if (Gestalt((OSType)BT_SND_MAGIC, &g) != noErr || g == 0) strcpy(s, "sound output: none\r\r");
        else {
            k = (BTSoundLink *)g;
            sprintf(s, "sound output: in use %lu, ready %lu, running %lu, loud %lu, ticks %lu, held %lu, "
                       "lost %lu, late %lu ms, volume %08lX\r\r", k->inUse, k->ready, k->running,
                    k->loud, k->ticks, BT_SndHeld(k), k->lost, k->worstLateMs, k->volume);
        }
        if (e == noErr) e = Put(ref, s);
        if (g != 0 && ((BTSoundLink *)g)->version == BT_SND_VERS) {
            k = (BTSoundLink *)g;
            sprintf(s, "speakers: state %lu, opened %lu, error %lX, buffers %lu, died %lu\r"
                       "component: %08lX, step %lu, error %lX, entry %08lX, block %08lX\r\r",
                    k->speakers, k->spkOpens, k->spkErr, k->spkBuffers, k->spkLost,
                    k->component, k->regStep, k->regErr, k->regMain, (unsigned long)k);
            if (e == noErr) e = Put(ref, s);
            sprintf(s, "choice: started %lu, seen %lu, wanted %lu, chosen %08lX, error %lX, speakers "
                       "%08lX, patch %08lX, patched %lu, asked %lu\r\r", k->started, k->seen, k->wanted, k->chosen,
                    k->setErr, k->speakerDev, k->patch, k->patched, k->asked);
            if (e == noErr) e = Put(ref, s);
        }
    }
    first = gSh->logCount > BT_AVLOG_SIZE ? gSh->logCount - BT_AVLOG_SIZE : 0;
    for (k = first; k < gSh->logCount && e == noErr; k++) {
        unsigned long at = k & (BT_AVLOG_SIZE - 1), c = gSh->log[at].code;
        sprintf(s, "%10lu ms  %-24s 0x%08lX\r", gSh->log[at].ms,
                c < sizeof(kCodes) / sizeof(kCodes[0]) ? kCodes[c] : "?", gSh->log[at].value);
        e = Put(ref, s);
    }
    if (FSClose(ref) != noErr) return false;
    return (Boolean)(e == noErr);
}

/* ---- the window ---- */

static ControlHandle NewPush(short left, short right, ConstStr255Param title)
{
    Rect r;
    SetRect(&r, left, kHigh - 30, right, kHigh - 10);
    return NewControl(gAWin, &r, title, true, 0, 0, 1, pushButProc, 0);
}

void AudioWindowRun(const BTAudioShare *sh, unsigned long hi, unsigned long lo,
                       const char *deviceName,
                       void (*send)(unsigned long, unsigned long, unsigned long))
{
    EventRecord   e;
    Rect          r;
    ControlHandle play, save, close;
    Boolean       go = true, busy = false;

    gSh = sh; gName = deviceName;
    SetRect(&r, (short)((qd.screenBits.bounds.right - kWide) / 2),
                (short)((qd.screenBits.bounds.bottom - kHigh) / 2), 0, 0);
    r.right  = (short)(r.left + kWide);
    r.bottom = (short)(r.top + kHigh);
    gAWin = NewCWindow(NULL, &r, "\pSound Test", false, movableDBoxProc, (WindowPtr)-1L, false, 0);
    if (gAWin == NULL) return;
    SetPort(gAWin);
    (void)SetThemeWindowBackground(gAWin, kThemeBrushDialogBackgroundActive, false);
    play  = NewPush(kWide - 196, kWide - 106, "\pPlay");
    save  = NewPush(20, 110, "\pSave Log");
    close = NewPush(kWide - 94, kWide - 14, "\pClose");
    PanelMenusModal(true);
    ShowWindow(gAWin);
    DrawAll();

    while (go) {
        Boolean now = (Boolean)((sh->state == kAvPlaying && !sh->live) || sh->state == kAvStarting
                                || sh->state == kAvConnecting || sh->state == kAvWaiting);
        if (now != busy && play != NULL) {
            busy = now;
            SetPort(gAWin);
            SetControlTitle(play, busy ? "\pStop" : "\pPlay");
        }
        DrawChanges();
        if (!WaitNextEvent(mDownMask | keyDownMask | updateMask | activMask, &e, 10, NULL)) continue;
        switch (e.what) {
        case updateEvt:
            if ((WindowPtr)e.message == gAWin) {
                BeginUpdate(gAWin);
                DrawAll();
                EndUpdate(gAWin);
            } else PanelRedraw();
            break;
        case keyDown: {
            char ch = (char)(e.message & charCodeMask);
            if (ch == 0x1B || ch == 0x0D || ch == 0x03
                || (ch == '.' && (e.modifiers & cmdKey))) go = false;
            break;
        }
        case mouseDown: {
            WindowPtr     hit = NULL;
            ControlHandle c = NULL;
            Point         p = e.where;
            short         part = FindWindow(e.where, &hit);
            if (part == inMenuBar) { (void)MenuSelect(e.where); HiliteMenu(0); break; }
            if (part == inSysWindow) { SystemClick(&e, hit); break; }
            if (hit != gAWin) break;
            if (part == inDrag) { DragWindow(gAWin, e.where, &qd.screenBits.bounds); break; }
            if (part != inContent) break;
            SetPort(gAWin);
            GlobalToLocal(&p);
            if (FindControl(p, gAWin, &c) != 0 && c != NULL && TrackControl(c, p, NULL) != 0) {
                if (c == close) go = false;
                else if (c == save) {
                    if (!SaveLog()) SysBeep(30);
                    else SetControlTitle(save, "\pSaved");
                }
                else if (c == play) (*send)(busy ? kCmdAudioStop : kCmdAudioTest, hi, lo);
            }
            break;
        }
        default:
            break;
        }
    }
    if (busy) (*send)(kCmdAudioStop, 0, 0);
    PanelMenusModal(false);
    DisposeWindow(gAWin);
    gAWin = NULL;
    PanelRedraw();
}
