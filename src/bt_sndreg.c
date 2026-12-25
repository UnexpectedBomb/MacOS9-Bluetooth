/*
 * bt_sndreg.c -- gives Mac OS the sound output of sound/bt_sound.c.
 *
 * The output has to outlive the driver, which is unloaded whenever the adapter resets, while a
 * program may be playing. So it is a code fragment of its own, carried in the driver as data:
 * the first driver of a session copies it to the System heap, loads it from there and
 * registers it, and it stays until restart.
 *
 * It also keeps the choice in the Sound control panel in step with the headphones.
 *
 * Task level only.
 */
#include <stdbool.h>
#include <CodeFragments.h>
#include <Components.h>
#include <MacMemory.h>
#include <MixedMode.h>
#include <OSUtils.h>
#include <Patches.h>
#include <Sound.h>

#include "bt_sndlink_mac.h"
#include "bt_sndreg.h"
#include "bt_sndpatch.h"

extern const unsigned char kSoundCode[];        /* made by scripts/bin-to-c.py */
extern const unsigned long kSoundCodeSize;

/* the 'ICON' of cpanel/bt_icon.r */
static const unsigned long kIcon[32] = {
    0xFFFFFFFF, 0x80800001, 0x80800001, 0x88807F01,
    0x9481FFC1, 0x9483FFE1, 0x9487EFF1, 0x9487E7F1,
    0x948FE3F9, 0x948FE1F9, 0x948FE0F9, 0x948F64F9,
    0x948F2679, 0xBE8F84F9, 0xA28FC1F9, 0xA28FE3F9,
    0xBE8FE3F9, 0x948FC1F9, 0x948F80F9, 0x948F2479,
    0x948F6679, 0x948FE4F9, 0x948FE0F9, 0x948FE1F9,
    0x9487E3F1, 0x9487E7F1, 0x9483EFE1, 0x9481FFC1,
    0x88807F01, 0x80800001, 0x80800001, 0xFFFFFFFF
};

static Handle SysHandle(const void *from, Size size)
{
    Handle h = NewHandleSys(size);
    if (h != NULL) BlockMoveData(from, *h, size);
    return h;
}

/* ---- the choice in the Sound control panel ---- */

static BTSoundLink *gK;

/* SoundLib's own glue for these two, which no header declares. */
static OSErr SoundOutputCall(unsigned long selector, unsigned long arg)
{
    return (OSErr)CallUniversalProc((UniversalProcPtr)NGetTrapAddress(BT_SND_TRAP, ToolTrap),
                                    0x3E8, selector, arg);
}

static Component Chosen(void)
{
    unsigned long c = 0, was = gK->shownFor;
    gK->shownFor = 0xFFFFFFFFUL;            /* the real one, not what the panel is told */
    if (SoundOutputCall(BT_SND_GET, (unsigned long)&c) != noErr) c = 0;
    gK->shownFor = was;
    return (Component)c;
}

static void ChooseOurs(void)
{
    if ((unsigned long)Chosen() != gK->component)
        gK->setErr = 0x10000UL
                   | (unsigned short)SoundOutputCall(BT_SND_SET, gK->component);
    gK->chosen = (unsigned long)Chosen();
}

static const Str255 kPrefName = "\pBluetooth Output";

static void Remember(unsigned long wanted)
{
    Handle h;
    if (gK->wanted == wanted) return;
    gK->wanted = wanted;
    h = NewHandle(sizeof wanted);
    if (h == NULL) return;
    *(unsigned long *)*h = wanted;
    (void)SetSoundPreference(BT_SND_MAGIC, (StringPtr)kPrefName, h);
    DisposeHandle(h);
}

static void Recall(void)
{
    Handle h = NewHandle(sizeof(unsigned long));
    if (h == NULL) return;
    if (GetSoundPreference(BT_SND_MAGIC, (StringPtr)kPrefName, h) == noErr
        && GetHandleSize(h) >= (Size)sizeof(unsigned long)) gK->wanted = *(unsigned long *)*h;
    DisposeHandle(h);
}

void BT_SoundServiceAtTask(void)
{
    unsigned long now;
    if (gK == NULL || gK->component == 0) return;

    if (gK->speakerDev == 0) {
        ComponentDescription cd, is;
        Component c = 0;
        cd.componentType         = kSoundOutputDeviceType;
        cd.componentSubType      = 0;
        cd.componentManufacturer = 0;
        cd.componentFlags        = 0;
        cd.componentFlagsMask    = 0;
        while ((c = FindNextComponent(c, &cd)) != 0)
            if (GetComponentInfo(c, &is, NULL, NULL, NULL) == noErr
                && is.componentSubType != (OSType)BT_SND_MAGIC) break;
        gK->speakerDev = (unsigned long)c;
    }

    if (!gK->started) {
        gK->started = 1;
        Recall();
        if (gK->wanted) ChooseOurs();
    }
    now = gK->present;
    if (now == gK->seen) return;
    gK->seen = now;
    if (now) {
        ChooseOurs();
        Remember(1);
    } else {
        gK->chosen = (unsigned long)Chosen();
        /* Another output was picked while they were on: not ours to undo at startup. */
        if (gK->chosen != gK->component) Remember(0);
    }
}

/* At startup, while patches still count for every program: later the Process Manager gives
 * each its own. */
static void Patch(BTSoundLink *k)
{
    unsigned short *p;
    unsigned long   orig;
    int             i;
    static const short kAt[6] = { kPatOrig1, kPatOrig2, kPatAsked, kPatShownFor, kPatPresent,
                                  kPatSpeaker };
    unsigned long v[6];

    if (k->patch != 0) return;
    p = (unsigned short *)NewPtrSys((Size)sizeof kSndPatch);
    if (p == NULL) return;
    orig = (unsigned long)NGetTrapAddress(BT_SND_TRAP, ToolTrap);
    v[0] = v[1] = orig;
    v[2] = (unsigned long)&k->asked;
    v[3] = (unsigned long)&k->shownFor;
    v[4] = (unsigned long)&k->present;
    v[5] = (unsigned long)&k->speakerDev;
    BlockMoveData(kSndPatch, p, (Size)sizeof kSndPatch);
    for (i = 0; i < 6; i++) {
        p[kAt[i]]     = (unsigned short)(v[i] >> 16);
        p[kAt[i] + 1] = (unsigned short)v[i];
    }
    MakeDataExecutable(p, sizeof kSndPatch);
    k->shownFor = k->component;
    k->patch    = (unsigned long)p;
    NSetTrapAddress((UniversalProcPtr)p, BT_SND_TRAP, ToolTrap);
}

void *BT_SoundRegister(void)
{
    static const unsigned char kName[] = "\pBluetooth Audio";
    BTSoundLink         *k = BT_SoundLinkGet();
    ComponentDescription cd;
    CFragConnectionID    conn;
    Ptr                  code, entry = NULL;
    Str255               msg;
    THz                  zone;
    OSErr                err;

    gK = k;
    if (k == NULL || k->component != 0 || k->regErr != 0) return k;

    cd.componentType         = kSoundOutputDeviceType;
    cd.componentSubType      = (OSType)BT_SND_MAGIC;
    cd.componentManufacturer = 0;
    cd.componentFlags        = 0;
    cd.componentFlagsMask    = 0;
    k->regStep = 1;
    if (FindNextComponent(0, &cd) != 0) { k->regErr = 1; return k; }    /* the old extension */

    zone = GetZone();
    SetZone(SystemZone());
    k->regStep = 2;
    code = NewPtrSys((Size)kSoundCodeSize);
    err  = code != NULL ? noErr : memFullErr;
    if (err == noErr) {
        BlockMoveData(kSoundCode, code, (Size)kSoundCodeSize);
        MakeDataExecutable(code, kSoundCodeSize);
        k->regStep = 3;
        err = GetMemFragment(code, kSoundCodeSize, "\pBluetoothSound", kPrivateCFragCopy, &conn,
                             &entry, msg);
        if (err == noErr && entry == NULL) err = paramErr;
    }
    if (err == noErr) {
        k->regStep = 4;
        k->regMain = (unsigned long)entry;
        cd.componentManufacturer = 'OS9B';
        /* The entry is a routine descriptor already. */
        k->component = (unsigned long)RegisterComponent(&cd, (ComponentRoutineUPP)entry,
                           registerComponentGlobal, SysHandle(kName, (Size)kName[0] + 1), NULL,
                           SysHandle(kIcon, (Size)sizeof kIcon));
        if (k->component == 0) err = paramErr;
    }
    SetZone(zone);
    if (err == noErr) Patch(k);
    k->regErr = err == noErr ? 0 : 0x10000UL | (unsigned long)(unsigned short)err;
    return k;
}
