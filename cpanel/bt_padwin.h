/* bt_padwin.h -- the Gamepad Buttons window. */
#ifndef OS9BT_PADWIN_H
#define OS9BT_PADWIN_H

#include <MacTypes.h>
#include <Windows.h>
#include "../src/bt_padshare.h"

enum { kPadWinCancelled = 0, kPadWinSaved, kPadWinNotSaved };

/* Runs the window for the pad at that address, which must have a slot in *sh. */
short PadWindowRun(BTPadShare *sh, unsigned long hi, unsigned long lo, const char *deviceName);

/* For the name dialog, which runs on top of it. */
void PadWindowBeat(void);
Boolean PadWindowUpdate(WindowPtr w);       /* true if w was ours */

/* From bt_panel.c. */
Boolean PanelAskName(ConstStr255Param title, const char *prompt, const char *current, char *out);
void    PanelRedraw(void);
void    PanelMenusModal(Boolean modal);

#endif /* OS9BT_PADWIN_H */
