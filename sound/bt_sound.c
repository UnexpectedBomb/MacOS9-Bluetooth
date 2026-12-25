/*
 * bt_sound.c -- Bluetooth headphones and speakers as a sound output of Mac OS 9, chosen in the
 * Sound control panel.
 *
 * One 'sdev' component in PowerPC code. It is a code fragment of its own that travels inside
 * the driver; src/bt_sndreg.c loads and registers it. Apple's mixer mixes; a Time Manager task
 * takes the result at the pace of the clock and puts it in the ring of bt_sndlink.h, from where
 * the driver sends it.
 *
 * A program stays with the output it opened, so while the headphones are away the sound has
 * to go on from here: it is played on another output, the Mac's speakers, through a sound
 * channel of our own. That channel is opened and closed at task level, by way of the
 * Notification Manager. Until it is there, or if there is no other output, the sound is
 * thrown away at the same pace: a program that waits for its sound to end must never wait for
 * ever.
 *
 * The shape is that of the iBook Sound extension (MacOS9-Audio).
 */
#include <Components.h>
#include <MacMemory.h>
#include <MixedMode.h>
#include <Notification.h>
#include <OSUtils.h>
#include <Patches.h>
#include <Processes.h>
#include <ShutDown.h>
#include <Sound.h>
#include <Timer.h>

#include "../src/bt_sndlink_mac.h"
#include "../src/bt_sndpatch.h"

#define kRate44100   0xAC440000UL
#define kMixFrames   1024
#define kTickMs      5
#define kMaxLateUs   200000UL               /* after a longer stall, no flood */
#define kStartVolume 0x00800080L            /* half: these are on somebody's ears */
#define kPrefType    'BTsn'
#define kSubType     'BTsn'
#define kSpkFrames   1024
#define kAwayTicks   100                    /* of 5 ms: half a second without headphones */
#define kDeadTicks   200                    /* the speakers asked for nothing for a second */
#define kRetryTicks  400
#define kMaxOpens    100                    /* a channel that died is left behind, not freed */

enum { kSpkClosed = 0, kSpkPlaying, kSpkClosing };

typedef struct { long volume; short mute; } Settings;

static Str255             kPrefName = "\pBluetooth Sound";
static BTSoundLink       *gLink;
static int                gOpenCount, gDirty, gShutdownInstalled;
static ComponentInstance  gMixer;
static SoundComponentData gFormat;          /* what we ask the mixer for */
static SoundComponentData *gSource;
static const UInt8       *gFrom;
static long               gLeft;            /* frames left at gFrom */
static int                gQuiet;           /* the mixer's buffer is all silence */
static TMTask             gTimer;
static TimerUPP           gTimerUPP;
static UInt32             gLastUs, gOwed;   /* gOwed: frames * 10000 */
static long               gVolume = kStartVolume;       /* right high word, left low; 0x100 = full */
static short              gMute;

/* the speakers */
static Component          gSpkDev;
static SndChannelPtr      gSpkChan;
static SndDoubleBufferHeader gSpkHead;
static SndDoubleBackUPP   gSpkUPP;
static NMRec              gNM;
static NMUPP              gNMUPP;
static volatile int       gNMQueued;
static volatile int       gSpk;             /* kSpk... */
static volatile long      gAwayFor, gSpkIdle, gSpkWait;

/* ---- settings ---- */

static void LoadSettings(void)
{
    Handle h = NewHandle(sizeof(Settings));
    if (h == NULL) return;
    if (GetSoundPreference(kPrefType, kPrefName, h) == noErr
        && GetHandleSize(h) >= (Size)sizeof(Settings)) {
        gVolume = ((Settings *)*h)->volume;
        gMute   = ((Settings *)*h)->mute;
    }
    DisposeHandle(h);
}

/* Allocates and writes a file, so only where interrupt level is impossible: the last close
 * and the shutdown procedure. */
static void SaveSettings(void)
{
    Handle h;
    if (!gDirty) return;
    gDirty = 0;
    h = NewHandle(sizeof(Settings));
    if (h == NULL) return;
    ((Settings *)*h)->volume = gVolume;
    ((Settings *)*h)->mute   = gMute;
    (void)SetSoundPreference(kPrefType, kPrefName, h);
    DisposeHandle(h);
}

static void NoteVolume(void)
{
    if (gLink == NULL) return;
    gLink->volume = (unsigned long)gVolume;
    gLink->mute   = (unsigned long)gMute;
}

/* ---- at interrupt time ---- */

/* out == NULL: skip them. full: for the speakers, which have a volume of their own. */
static void CopyFrames(SInt16 *out, long frames, int full)
{
    long l = gMute ? 0 : gVolume & 0xFFFF, r = gMute ? 0 : (gVolume >> 16) & 0xFFFF;
    int  stereo = gSource->numChannels == 2, wide = gSource->sampleSize == 16;
    long i, step = (stereo ? 2 : 1) * (wide ? 2 : 1);

    if (out == NULL) { gFrom += frames * step; return; }
    if (full) l = r = 0x100;
    if (l > 0x100) l = 0x100;
    if (r > 0x100) r = 0x100;
    for (i = 0; i < frames; i++, gFrom += step) {
        long a, b;
        if (wide) {
            const SInt16 *s = (const SInt16 *)gFrom;
            a = s[0];
            b = stereo ? s[1] : a;
        } else {                            /* 8 bit offset binary */
            a = ((long)gFrom[0] - 128) << 8;
            b = stereo ? ((long)gFrom[1] - 128) << 8 : a;
        }
        *out++ = (SInt16)((a * l) >> 8);
        *out++ = (SInt16)((b * r) >> 8);
    }
}

static int IsQuiet(void)
{
    long i, n = gSource->sampleCount * gSource->numChannels;
    if (gSource->sampleSize == 16) {
        const SInt16 *s = (const SInt16 *)gSource->buffer;
        for (i = 0; i < n; i++) if (s[i] != 0) return 0;
    } else {
        for (i = 0; i < n; i++) if (gSource->buffer[i] != 0x80) return 0;
    }
    return 1;
}

/* Asks the mixer for more when nothing is left. */
static void NeedSource(void)
{
    if (gLeft > 0) return;
    gSource = NULL;
    gLeft   = 0;
    if (gMixer != NULL && SoundComponentGetSourceData(gMixer, &gSource) == noErr
        && gSource != NULL && gSource->sampleCount > 0 && gSource->buffer != NULL) {
        gFrom  = gSource->buffer;
        gLeft  = gSource->sampleCount;
        gQuiet = IsQuiet();
        if (!gQuiet) gLink->loud++;
    }
}

static void Take(long want)
{
    while (want > 0) {
        unsigned long room = 0;
        SInt16 *out = NULL;
        long    n = want;

        NeedSource();
        if (gLink->ready && ((gLeft > 0 && !gQuiet) || gLink->running)) {
            out = BT_SndRoom(gLink, &room);
            if (room == 0) { out = NULL; gLink->lost += (unsigned long)(gLeft > 0 && gLeft < n ? gLeft : n); }
            else if ((unsigned long)n > room) n = (long)room;
        }
        if (gLeft > 0) {
            if (n > gLeft) n = gLeft;
            CopyFrames(out, n, 0);
            gLeft -= n;
        } else if (out != NULL) {
            long i;
            for (i = 0; i < 2 * n; i++) out[i] = 0;
        }
        if (out != NULL) gLink->head += (unsigned long)n;   /* last: now they are there */
        want -= n;
    }
}

/* The speakers want a buffer. While they play, theirs is the pace and Tick takes nothing. */
static pascal void SpeakersWant(SndChannelPtr chan, SndDoubleBufferPtr b)
{
    SInt16 *out = (SInt16 *)b->dbSoundData;
    long    done = 0, i;

    if (chan == gSpkChan && gSpk == kSpkPlaying) {
        gSpkIdle = 0;
        gLink->spkBuffers++;
        while (done < kSpkFrames) {
            long n;
            NeedSource();
            if (gLeft <= 0) break;
            n = kSpkFrames - done < gLeft ? kSpkFrames - done : gLeft;
            CopyFrames(out + 2 * done, n, 1);
            gLeft -= n;
            done  += n;
        }
    }
    for (i = 2 * done; i < 2 * kSpkFrames; i++) out[i] = 0;
    b->dbNumFrames = kSpkFrames;
    b->dbFlags    |= dbBufferReady;
}

static void SetSpk(int state)
{
    gSpk = state;
    gLink->speakers = (unsigned long)state;
}

static void AskForTask(void)
{
    if (gNMQueued || gNMUPP == NULL) return;
    gNMQueued = 1;
    if (NMInstall(&gNM) != noErr) gNMQueued = 0;
}

/* Every tick: should the sound be on the speakers? */
static void WatchHeadphones(void)
{
    if (gLink->present) {
        gAwayFor = 0;
        /* Back: Tick takes the sound again from now on; the channel is closed in a moment. */
        if (gSpk == kSpkPlaying) SetSpk(kSpkClosing);
    } else if (gAwayFor < kAwayTicks) gAwayFor++;

    if (gSpkWait > 0) gSpkWait--;
    if (gSpk == kSpkPlaying) {
        if (++gSpkIdle > kDeadTicks) {
            /* Gone with the program that was in front when it was opened, most likely. It is
             * not ours to dispose of any more. */
            gSpkChan = NULL;
            gLink->spkLost++;
            SetSpk(kSpkClosed);
        }
    } else if (gSpk == kSpkClosing) AskForTask();
    /* Without waiting for a sound: a short one would be over before the channel is open. */
    else if (gAwayFor >= kAwayTicks && gSpkWait == 0
             && gLink->spkOpens < kMaxOpens) AskForTask();
}

static UInt32 Now(void)
{
    UnsignedWide us;
    Microseconds(&us);
    return us.lo;
}

static pascal void Tick(TMTaskPtr task)
{
    UInt32 now = Now(), us = now - gLastUs, n;
    gLastUs = now;
    gLink->ticks++;
    if (us / 1000 > gLink->worstLateMs) gLink->worstLateMs = us / 1000;
    if (us > kMaxLateUs) us = kMaxLateUs;
    gOwed += us * 441;                      /* 44100 a second = 441 / 10000 a microsecond */
    n = gOwed / 10000;
    gOwed -= n * 10000;
    WatchHeadphones();
    if (gSpk != kSpkPlaying) Take((long)n);
    PrimeTime((QElemPtr)task, kTickMs);
}

/* ---- the speakers, at task time ---- */

static void CloseSpeakers(void)
{
    SndChannelPtr c = gSpkChan;
    gSpkChan = NULL;
    SetSpk(kSpkClosed);
    if (c == NULL) return;
    (void)SndDisposeChannel(c, true);
    DisposePtr((Ptr)c);
}

static OSErr OpenOn(Component dev)
{
    OSErr         err;
    SndChannelPtr c = (SndChannelPtr)NewPtrSysClear((Size)sizeof(SndChannel));
    int           k;

    if (c == NULL) return memFullErr;
    c->qLength = stdQLength;
    err = SndNewChannel(&c, kUseOptionalOutputDevice, (long)dev, NULL);
    if (err != noErr) { DisposePtr((Ptr)c); return err; }
    for (k = 0; k < 2; k++) {
        SndDoubleBufferPtr b = gSpkHead.dbhBufferPtr[k];
        if (b == NULL)
            b = (SndDoubleBufferPtr)NewPtrSysClear((Size)sizeof(SndDoubleBuffer) + kSpkFrames * 4);
        gSpkHead.dbhBufferPtr[k] = b;
        if (b == NULL) { err = memFullErr; break; }
        BlockZero(b->dbSoundData, kSpkFrames * 4);
        b->dbNumFrames = kSpkFrames;
        b->dbFlags     = dbBufferReady;
    }
    gSpkHead.dbhNumChannels = 2;
    gSpkHead.dbhSampleSize  = 16;
    gSpkHead.dbhSampleRate  = kRate44100;
    gSpkHead.dbhDoubleBack  = gSpkUPP;
    if (err == noErr) err = SndPlayDoubleBuffer(c, &gSpkHead);
    if (err != noErr) {
        (void)SndDisposeChannel(c, true);
        DisposePtr((Ptr)c);
        return err;
    }
    gSpkIdle = 0;
    gSpkDev  = dev;
    gSpkChan = c;
    SetSpk(kSpkPlaying);                    /* last: from here on it takes the sound */
    return noErr;
}

/* The first output that is not this one and works. */
static void OpenSpeakers(void)
{
    ComponentDescription cd, is;
    Component c = 0;
    OSErr     err = noHardwareErr;
    THz       zone = GetZone();

    gSpkWait = kRetryTicks;
    if (gSpkUPP == NULL) return;
    gLink->spkOpens++;
    SetZone(SystemZone());
    cd.componentType         = kSoundOutputDeviceType;
    cd.componentSubType      = 0;
    cd.componentManufacturer = 0;
    cd.componentFlags        = 0;
    cd.componentFlagsMask    = 0;
    while (gSpk == kSpkClosed && (c = FindNextComponent(c, &cd)) != 0) {
        if (GetComponentInfo(c, &is, NULL, NULL, NULL) != noErr
            || is.componentSubType == kSubType) continue;
        err = OpenOn(c);
    }
    SetZone(zone);
    gLink->spkErr = 0x10000UL | (unsigned long)(unsigned short)err;
}

static pascal void AtTask(NMRecPtr rec)
{
    (void)NMRemove(rec);
    gNMQueued = 0;
    if (gMixer == NULL) return;
    if (gSpk == kSpkClosing) CloseSpeakers();
    else if (gSpk == kSpkClosed && !gLink->present) OpenSpeakers();
}

/* ---- starting and stopping, at task time ---- */

static pascal void OnShutDown(short stage)
{
    (void)stage;
    gMixer = NULL;
    if (gTimerUPP != NULL) RmvTime((QElemPtr)&gTimer);
    SetSpk(kSpkClosed);                     /* its channel now plays silence */
    SaveSettings();
}
static RoutineDescriptor gShutDownRD = BUILD_ROUTINE_DESCRIPTOR(uppShutDwnProcInfo, OnShutDown);

static void StopTimer(void)
{
    if (gShutdownInstalled) { ShutDwnRemove((ShutDwnUPP)&gShutDownRD); gShutdownInstalled = 0; }
    if (gTimerUPP != NULL) {
        RmvTime((QElemPtr)&gTimer);
        DisposeTimerUPP(gTimerUPP);
        gTimerUPP = NULL;
    }
    if (gNMQueued) { (void)NMRemove(&gNM); gNMQueued = 0; }
    if (gLink != NULL) {
        CloseSpeakers();
        gLink->inUse = 0;
    }
}

static int StartTimer(void)
{
    THz zone = GetZone();                   /* the descriptor must outlive any program */
    SetZone(SystemZone());
    gTimerUPP = NewTimerUPP(Tick);
    if (gSpkUPP == NULL) gSpkUPP = NewSndDoubleBackUPP(SpeakersWant);
    if (gNMUPP == NULL) gNMUPP = NewNMUPP(AtTask);
    SetZone(zone);
    if (gTimerUPP == NULL) return 0;
    gNM.qType  = nmType;                    /* no text, no icon: only a turn at task level */
    gNM.nmResp = gNMUPP;
    gAwayFor = gSpkWait = 0;
    gLeft = 0;
    gOwed = 0;
    gLink->worstLateMs = gLink->lost = gLink->spkOpens = 0;
    gLink->inUse = 1;
    NoteVolume();
    gTimer.tmAddr     = gTimerUPP;
    gTimer.tmWakeUp   = 0;
    gTimer.tmReserved = 0;
    gLastUs = Now();
    InsXTime((QElemPtr)&gTimer);
    PrimeTime((QElemPtr)&gTimer, kTickMs);
    ShutDwnInstall((ShutDwnUPP)&gShutDownRD, sdOnUnmount);
    gShutdownInstalled = 1;
    return 1;
}

static ComponentResult InitOutputDevice(void)
{
    ComponentResult err;
    if (gMixer != NULL) return noErr;
    gLink = BT_SoundLinkGet();
    if (gLink == NULL) return noHardwareErr;
    gFormat.flags       = 0;
    gFormat.format      = 'twos';
    gFormat.numChannels = 2;
    gFormat.sampleSize  = 16;
    gFormat.sampleRate  = kRate44100;
    gFormat.sampleCount = kMixFrames;
    gFormat.buffer      = NULL;
    gFormat.reserved    = 0;
    err = OpenMixerSoundComponent(&gFormat, 0, &gMixer);
    if (err != noErr) { gMixer = NULL; return err; }
    if (!StartTimer()) {
        ComponentInstance mixer = gMixer;
        gMixer = NULL;
        StopTimer();
        (void)CloseMixerSoundComponent(mixer);
        return memFullErr;
    }
    return noErr;
}

/* ---- the component ---- */

static ComponentResult List(void *infoPtr, const void *values, short count, long each)
{
    SoundInfoList *list = (SoundInfoList *)infoPtr;
    Handle h = NewHandle(count * each);
    if (h == NULL) return memFullErr;
    BlockMoveData(values, *h, count * each);
    list->count      = count;
    list->infoHandle = h;
    return noErr;
}

/* ---- the Sound control panel: see bt_sndpatch.h ---- */

#define kPanelCreator 'soun'

static int InSoundPanel(void)
{
    ProcessSerialNumber psn;
    ProcessInfoRec      info;
    if (GetCurrentProcess(&psn) != noErr) return 0;
    BlockZero(&info, sizeof info);
    info.processInfoLength = sizeof info;
    return GetProcessInformation(&psn, &info) == noErr && info.processSignature == kPanelCreator;
}

static void PatchPanel(void)
{
    static const short kAt[6] = { kPatOrig1, kPatOrig2, kPatAsked, kPatShownFor, kPatPresent,
                                  kPatSpeaker };
    unsigned long    v[6];
    unsigned short  *p;
    UniversalProcPtr was;
    int              i;

    if (!InSoundPanel()) return;
    if (gLink == NULL) gLink = BT_SoundLinkGet();       /* nothing has played yet */
    if (gLink == NULL) return;
    was = NGetTrapAddress(BT_SND_TRAP, ToolTrap);
    if (gLink->patch != 0 && (unsigned long)was == gLink->patch) return;    /* has it */
    p = (unsigned short *)gLink->patch;
    if (p == NULL) p = (unsigned short *)NewPtrSys((Size)sizeof kSndPatch);
    if (p == NULL) return;
    v[0] = v[1] = (unsigned long)was;
    v[2] = (unsigned long)&gLink->asked;
    v[3] = (unsigned long)&gLink->shownFor;
    v[4] = (unsigned long)&gLink->present;
    v[5] = (unsigned long)&gLink->speakerDev;
    BlockMoveData(kSndPatch, p, (Size)sizeof kSndPatch);
    for (i = 0; i < 6; i++) {
        p[kAt[i]]     = (unsigned short)(v[i] >> 16);
        p[kAt[i] + 1] = (unsigned short)v[i];
    }
    MakeDataExecutable(p, sizeof kSndPatch);
    gLink->patch = (unsigned long)p;
    gLink->patched++;
    NSetTrapAddress((UniversalProcPtr)p, BT_SND_TRAP, ToolTrap);
}

/* While the speakers play, volume and mute are the speakers'. */
static int IsVolume(OSType selector)
{
    return gSpk == kSpkPlaying
        && (selector == siHardwareVolume || selector == siHardwareMute
            || selector == siSpeakerVolume || selector == siSpeakerMute);
}

static ComponentResult GetInfo(SoundSource source, OSType selector, void *p)
{
    static const short kSizes[1] = { 16 }, kChannels[1] = { 2 };
    static const UnsignedFixed kRates[1] = { kRate44100 };
    /* The panel asks these two and hardly anybody else does; never at interrupt time. */
    if (selector == 'wide' || selector == 'hmap') PatchPanel();
    if (IsVolume(selector)) return GetSoundOutputInfo(gSpkDev, selector, p);
    switch (selector) {
    case siSampleSize:          *(short *)p = 16; return noErr;
    case siSampleSizeAvailable: return List(p, kSizes, 1, sizeof(short));
    case siNumberChannels:      *(short *)p = 2; return noErr;
    case siChannelAvailable:    return List(p, kChannels, 1, sizeof(short));
    case siSampleRate:          *(UnsignedFixed *)p = kRate44100; return noErr;
    case siSampleRateAvailable: return List(p, kRates, 1, sizeof(UnsignedFixed));
    case siSpeakerVolume:
    case siHardwareVolume:      *(long *)p = gVolume; return noErr;
    case siSpeakerMute:
    case siHardwareMute:        *(short *)p = gMute; return noErr;
    case siHardwareVolumeSteps: *(short *)p = 7; return noErr;
    case siHardwareBusy:        *(short *)p = 0; return noErr;
    case siHardwareFormat:      BlockMoveData(&gFormat, p, sizeof(gFormat)); return noErr;
    default:
        return gMixer != NULL ? SoundComponentGetInfo(gMixer, source, selector, p)
                              : siUnknownInfoType;
    }
}

static ComponentResult SetInfo(SoundSource source, OSType selector, void *p)
{
    if (IsVolume(selector)) return SetSoundOutputInfo(gSpkDev, selector, p);
    switch (selector) {
    case siSampleSize:     return (long)p == 16 ? noErr : siInvalidSampleSize;
    case siNumberChannels: return (long)p == 2 ? noErr : notEnoughHardwareErr;
    case siSampleRate:     return (UInt32)p == kRate44100 ? noErr : siInvalidSampleRate;
    case siSpeakerVolume:
    case siHardwareVolume: gVolume = (long)p; gDirty = 1; NoteVolume(); return noErr;
    case siSpeakerMute:
    case siHardwareMute:   gMute = (short)(long)p; gDirty = 1; NoteVolume(); return noErr;
    default:
        return gMixer != NULL ? SoundComponentSetInfo(gMixer, source, selector, p)
                              : siUnknownInfoType;
    }
}

static pascal ComponentResult Dispatch(ComponentParameters *cp, Handle storage)
{
    short what = cp->what;
    (void)storage;

    switch (what) {
    case kComponentRegisterSelect:          /* 0 = register me */
        return 0;
    case kComponentOpenSelect:
        if (gOpenCount++ == 0) LoadSettings();
        return noErr;
    case kComponentCloseSelect:
        if (gOpenCount > 0) gOpenCount--;
        if (gOpenCount == 0) {
            ComponentInstance mixer = gMixer;
            gMixer = NULL;                  /* the timer stops asking first */
            StopTimer();
            SaveSettings();
            if (mixer != NULL) return CloseMixerSoundComponent(mixer);
        }
        return noErr;
    case kComponentCanDoSelect: {
        short s = *(short *)&cp->params[0];
        return (s >= kComponentRegisterSelect && s <= kComponentOpenSelect)
            || s == kSoundComponentInitOutputDeviceSelect || s == kSoundComponentGetSourceSelect
            || (s >= kSoundComponentAddSourceSelect && s <= kSoundComponentPlaySourceBufferSelect);
    }
    case kComponentVersionSelect:
        return 0x00010000;
    case kSoundComponentInitOutputDeviceSelect:
        return InitOutputDevice();
    case kSoundComponentGetSourceSelect:
        *(ComponentInstance *)cp->params[0] = gMixer;
        return noErr;
    case kSoundComponentGetInfoSelect:      /* (source, selector, pointer), last one first */
        return GetInfo((SoundSource)cp->params[2], (OSType)cp->params[1], (void *)cp->params[0]);
    case kSoundComponentSetInfoSelect:
        return SetInfo((SoundSource)cp->params[2], (OSType)cp->params[1], (void *)cp->params[0]);
    default:
        if (what >= 0x0100 && gMixer != NULL) return DelegateComponentCall(cp, gMixer);
        return badComponentSelector;
    }
}

/* The Component Manager calls the code resource as a universal procedure pointer, so the entry
 * has to be a routine descriptor, not the function itself (Apple TN 1004): calling the function
 * hangs the Mac at startup. */
RoutineDescriptor MainRD = BUILD_ROUTINE_DESCRIPTOR(uppComponentRoutineProcInfo, Dispatch);
