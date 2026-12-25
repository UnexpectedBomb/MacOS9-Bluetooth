/*
 * bt_sound.c -- "Bluetooth Sound": Bluetooth headphones and speakers as a sound output of
 * Mac OS 9, chosen in the Sound control panel.
 *
 * A Component Manager file (type 'thng') for the Extensions folder, holding one 'sdev'
 * component in PowerPC code. Apple's mixer mixes; a Time Manager task takes the result at the
 * pace of the clock and puts it in the ring of bt_sndlink.h, from where the driver sends it.
 *
 * With no headphones the sound is still taken, and thrown away: a program that waits for its
 * sound to end must never wait for ever.
 *
 * The component may be unloaded whenever nobody has it open, so nothing is kept from one
 * opening to the next. The shape is that of the iBook Sound extension (MacOS9-Audio).
 */
#include <Components.h>
#include <MacMemory.h>
#include <MixedMode.h>
#include <ShutDown.h>
#include <Sound.h>
#include <Timer.h>

#define BT_SNDLINK_MAC
#include "../src/bt_sndlink.h"

#define kRate44100   0xAC440000UL
#define kMixFrames   1024
#define kTickMs      5
#define kMaxLateUs   200000UL               /* after a longer stall, no flood */
#define kStartVolume 0x00800080L            /* half: these are on somebody's ears */
#define kPrefType    'BTsn'

typedef struct { long volume; short mute; } Settings;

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

/* ---- settings ---- */

static void LoadSettings(void)
{
    Handle h = NewHandle(sizeof(Settings));
    if (h == NULL) return;
    if (GetSoundPreference(kPrefType, (StringPtr)"\pBluetooth Sound", h) == noErr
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
    (void)SetSoundPreference(kPrefType, (StringPtr)"\pBluetooth Sound", h);
    DisposeHandle(h);
}

static void NoteVolume(void)
{
    if (gLink == NULL) return;
    gLink->volume = (unsigned long)gVolume;
    gLink->mute   = (unsigned long)gMute;
}

/* ---- at interrupt time ---- */

/* out == NULL: skip them. */
static void CopyFrames(SInt16 *out, long frames)
{
    long l = gMute ? 0 : gVolume & 0xFFFF, r = gMute ? 0 : (gVolume >> 16) & 0xFFFF;
    int  stereo = gSource->numChannels == 2, wide = gSource->sampleSize == 16;
    long i, step = (stereo ? 2 : 1) * (wide ? 2 : 1);

    if (out == NULL) { gFrom += frames * step; return; }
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

static void Take(long want)
{
    while (want > 0) {
        unsigned long room = 0;
        SInt16 *out = NULL;
        long    n = want;

        if (gLeft <= 0) {
            gSource = NULL;
            gLeft   = 0;
            if (gMixer != NULL && SoundComponentGetSourceData(gMixer, &gSource) == noErr
                && gSource != NULL && gSource->sampleCount > 0 && gSource->buffer != NULL) {
                gFrom = gSource->buffer;
                gLeft = gSource->sampleCount;
                gQuiet = IsQuiet();
                if (!gQuiet) gLink->loud++;
            }
        }
        if (gLink->ready && ((gLeft > 0 && !gQuiet) || gLink->running)) {
            out = BT_SndRoom(gLink, &room);
            if (room == 0) { out = NULL; gLink->lost += (unsigned long)(gLeft > 0 && gLeft < n ? gLeft : n); }
            else if ((unsigned long)n > room) n = (long)room;
        }
        if (gLeft > 0) {
            if (n > gLeft) n = gLeft;
            CopyFrames(out, n);
            gLeft -= n;
        } else if (out != NULL) {
            long i;
            for (i = 0; i < 2 * n; i++) out[i] = 0;
        }
        if (out != NULL) gLink->head += (unsigned long)n;   /* last: now they are there */
        want -= n;
    }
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
    Take((long)n);
    PrimeTime((QElemPtr)task, kTickMs);
}

/* ---- starting and stopping, at task time ---- */

static pascal void OnShutDown(short stage)
{
    (void)stage;
    gMixer = NULL;
    if (gTimerUPP != NULL) RmvTime((QElemPtr)&gTimer);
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
    if (gLink != NULL) gLink->inUse = 0;
}

static int StartTimer(void)
{
    THz zone = GetZone();                   /* the descriptor must outlive any program */
    SetZone(SystemZone());
    gTimerUPP = NewTimerUPP(Tick);
    SetZone(zone);
    if (gTimerUPP == NULL) return 0;
    gLeft = 0;
    gOwed = 0;
    gLink->worstLateMs = gLink->lost = 0;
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

static ComponentResult GetInfo(SoundSource source, OSType selector, void *p)
{
    static const short kSizes[1] = { 16 }, kChannels[1] = { 2 };
    static const UnsignedFixed kRates[1] = { kRate44100 };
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
