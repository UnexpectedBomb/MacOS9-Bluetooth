/*
 * bt_sndreg.c -- gives Mac OS the sound output of sound/bt_sound.c.
 *
 * The output has to outlive the driver, which is unloaded whenever the adapter resets, while a
 * program may be playing. So it is a code fragment of its own, carried in the driver as data:
 * the first driver of a session copies it to the System heap, loads it from there and
 * registers it, and it stays until restart.
 *
 * Task level only.
 */
#include <stdbool.h>
#include <CodeFragments.h>
#include <Components.h>
#include <MacMemory.h>
#include <OSUtils.h>
#include <Sound.h>

#include "bt_sndlink_mac.h"
#include "bt_sndreg.h"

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
    k->regErr = err == noErr ? 0 : 0x10000UL | (unsigned long)(unsigned short)err;
    return k;
}
