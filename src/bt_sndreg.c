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
#include "bt_a2dp.h"
#include "bt_avshare.h"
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

/* The name and the icon stay ours: one copy, made at startup, serves every time. */
static Handle gNameH, gIconH;

static void Show(void)
{
    ComponentDescription cd;
    THz zone = GetZone();
    cd.componentType         = kSoundOutputDeviceType;
    cd.componentSubType      = (OSType)BT_SND_MAGIC;
    cd.componentManufacturer = 'OS9B';
    cd.componentFlags        = 0;
    cd.componentFlagsMask    = 0;
    SetZone(SystemZone());
    /* The entry is a routine descriptor already. */
    gK->component = (unsigned long)RegisterComponent(&cd, (ComponentRoutineUPP)gK->regMain,
                                       registerComponentGlobal, gNameH, NULL, gIconH);
    SetZone(zone);
    if (gK->component == 0) gK->regErr = 0x10000UL | (unsigned long)(unsigned short)paramErr;
    else gK->shownFor = gK->component;
    BT_AvLog(kAvLogOutput, gK->component != 0 ? 1UL : gK->regErr);
}

/* The Component Manager refuses while a program still has it open, which goes on on the
 * speakers (sound/bt_sound.c); it is asked again until that program lets go. */
/* A program still has it open, so it cannot be unregistered: captured, it leaves every list,
 * and that program goes on, on the speakers, and is back on the headphones when they are. */
static void TakeOffLists(void)
{
    if (gK->speakerDev == 0) return;
    gK->captured = (unsigned long)CaptureComponent((Component)gK->component,
                                                   (Component)gK->speakerDev);
    if (gK->captured == 0) return;
    gK->shownFor = 0;
    BT_AvLog(kAvLogOutput, 2UL);
}

static void PutBackOnLists(void)
{
    ComponentDescription cd;
    Component c;
    OSErr err = UncaptureComponent((Component)gK->captured);

    gK->captured = 0;
    cd.componentType         = kSoundOutputDeviceType;
    cd.componentSubType      = (OSType)BT_SND_MAGIC;
    cd.componentManufacturer = 0;
    cd.componentFlags        = 0;
    cd.componentFlagsMask    = 0;
    c = FindNextComponent(0, &cd);
    gK->component = gK->shownFor = (unsigned long)c;    /* none: Show makes another */
    BT_AvLog(kAvLogOutput, err == noErr ? 3UL : 0x10000UL | (unsigned long)(unsigned short)err);
}

static void Hide(void)
{
    static OSErr was;
    OSErr err;
    if ((unsigned long)Chosen() == gK->component && gK->speakerDev != 0)
        gK->setErr = 0x10000UL
                   | (unsigned short)SoundOutputCall(BT_SND_SET, gK->speakerDev);
    gK->chosen = (unsigned long)Chosen();
    err = UnregisterComponent((Component)gK->component);
    if (err == noErr) gK->component = gK->shownFor = 0;
    if (err == noErr || err != was)
        BT_AvLog(kAvLogOutput, err == noErr ? 0UL : 0x10000UL | (unsigned long)(unsigned short)err);
    was = err;
    if (err == validInstancesExist) TakeOffLists();
}

static void FindSpeakers(void)
{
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

/* "Bluetooth Audio" is offered, and chosen, while headphones or a speaker are connected. */
void BT_SoundServiceAtTask(void)
{
    ComponentDescription cd;

    if (gK == NULL || gK->regMain == 0 || gK->regErr != 0) return;
    if (gK->speakerDev == 0) FindSpeakers();
    if (gK->captured != 0) {
        if (!gK->present) return;
        PutBackOnLists();
    }
    if (gK->component != 0
        && GetComponentInfo((Component)gK->component, &cd, NULL, NULL, NULL) != noErr)
        gK->component = gK->seen = 0;       /* gone without us: put it back */
    if (gK->present) {
        if (gK->component == 0) Show();
        if (gK->component == 0 || gK->seen) return;
        gK->seen = 1;
        ChooseOurs();
    } else {
        gK->seen = 0;
        if (gK->component != 0) Hide();
    }
}

/* Task level, at startup: the code is loaded then, so that it belongs to no program. */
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
    if (k == NULL || k->regMain != 0 || k->regErr != 0) return k;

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
        gNameH = SysHandle(kName, (Size)kName[0] + 1);
        gIconH = SysHandle(kIcon, (Size)sizeof kIcon);
    }
    SetZone(zone);
    k->regErr = err == noErr ? 0 : 0x10000UL | (unsigned long)(unsigned short)err;
    return k;
}
