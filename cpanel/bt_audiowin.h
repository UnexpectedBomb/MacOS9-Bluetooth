/* bt_audiowin.h -- the Sound Test window. */
#ifndef OS9BT_AUDIOWIN_H
#define OS9BT_AUDIOWIN_H

#include <MacTypes.h>
#include "../src/bt_avshare.h"

/* Plays the test tune on the device and shows how it goes. `send` puts a command in the
 * driver's mailbox. Returns false if the log could not be saved. */
Boolean AudioWindowRun(const BTAudioShare *sh, unsigned long hi, unsigned long lo,
                       const char *deviceName,
                       void (*send)(unsigned long cmd, unsigned long hi, unsigned long lo));

#endif
