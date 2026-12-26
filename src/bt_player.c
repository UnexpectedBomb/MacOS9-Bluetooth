/*
 * bt_player.c -- play, pause and skip from headphones, passed on to iTunes as Apple events.
 * Mac OS 9 has no such keys that every player obeys; iTunes is the one with commands for them.
 * If it is not running nothing happens.
 */
#include <stdbool.h>
#include <AppleEvents.h>
#include <MacMemory.h>
#include <Processes.h>
#include "bt_a2dp.h"
#include "bt_avshare.h"
#include "bt_defer.h"
#include "bt_remote.h"

#define kITunes 'hook'          /* its creator, and the class of its events */

static volatile unsigned long gWant;

/* A press lost to the race with the task half is a button to press again. */
void BT_PlayerAsk(unsigned long what)
{
    gWant |= what;
    BT_DeferRequest();
}

static int FindITunes(ProcessSerialNumber *psn)
{
    ProcessInfoRec info;
    psn->highLongOfPSN = 0;
    psn->lowLongOfPSN  = kNoProcess;
    while (GetNextProcess(psn) == noErr) {
        BlockZero(&info, sizeof info);
        info.processInfoLength = sizeof info;
        if (GetProcessInformation(psn, &info) == noErr && info.processSignature == kITunes) return 1;
    }
    return 0;
}

static OSErr TellITunes(const ProcessSerialNumber *psn, AEEventID id)
{
    AEDesc     to = { typeNull, NULL };
    AppleEvent e = { typeNull, NULL }, reply = { typeNull, NULL };
    OSErr      err = AECreateDesc(typeProcessSerialNumber, psn, sizeof *psn, &to);
    if (err != noErr) return err;
    err = AECreateAppleEvent(kITunes, id, &to, kAutoGenerateReturnID, kAnyTransactionID, &e);
    if (err == noErr)
        err = AESend(&e, &reply, kAENoReply | kAENeverInteract, kAENormalPriority, kNoTimeOut,
                     NULL, NULL);
    (void)AEDisposeDesc(&e);
    (void)AEDisposeDesc(&to);
    return err;
}

void BT_PlayerServiceAtTask(void)
{
    static const struct { unsigned long what; AEEventID id; } kDo[] = {
        { kPlayerPlayPause, 'PlPs' }, { kPlayerPlay, 'Play' }, { kPlayerPause, 'Paus' },
        { kPlayerStop, 'Stop' }, { kPlayerNext, 'Next' }, { kPlayerPrevious, 'Prev' }
    };
    ProcessSerialNumber psn;
    unsigned long want = gWant;
    unsigned      i;

    if (want == 0) return;
    gWant = 0;
    if (!FindITunes(&psn)) { BT_AvLog(kAvLogPlayer, 1); return; }
    for (i = 0; i < sizeof kDo / sizeof kDo[0]; i++)
        if (want & kDo[i].what)
            BT_AvLog(kAvLogPlayer, 0x10000UL | (unsigned short)TellITunes(&psn, kDo[i].id));
}
