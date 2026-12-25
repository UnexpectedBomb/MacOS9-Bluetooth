/* bt_sndlink_mac.h -- finds or makes the block of bt_sndlink.h. */
#ifndef OS9BT_SNDLINK_MAC_H
#define OS9BT_SNDLINK_MAC_H

#include <Gestalt.h>
#include <MacMemory.h>
#include "bt_sndlink.h"

/* Task level: it may allocate. */
static BTSoundLink *BT_SoundLinkGet(void)
{
    long         v = 0;
    BTSoundLink *k;
    if (Gestalt((OSType)BT_SND_MAGIC, &v) == noErr) {
        k = (BTSoundLink *)v;
        return (k != NULL && k->magic == BT_SND_MAGIC && k->version == BT_SND_VERS) ? k : NULL;
    }
    k = (BTSoundLink *)NewPtrSysClear((Size)sizeof(BTSoundLink));
    if (k == NULL) return NULL;
    k->magic   = BT_SND_MAGIC;
    k->version = BT_SND_VERS;
    if (NewGestaltValue((OSType)BT_SND_MAGIC, (long)k) != noErr) {
        DisposePtr((Ptr)k);
        return NULL;
    }
    return k;
}

#endif
