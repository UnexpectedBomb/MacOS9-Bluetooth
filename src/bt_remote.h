/* bt_remote.h -- the buttons on headphones. See bt_remote.c. */
#ifndef OS9BT_REMOTE_H
#define OS9BT_REMOTE_H

/* bt_remote.c, interrupt level */
void BT_RcInit(void);                           /* after l2cap */
void BT_RcStart(const unsigned char *addr6);    /* its sound channel is open */
void BT_RcStop(void);

/* bt_player.c: what to ask of iTunes */
enum { kPlayerPlayPause = 1, kPlayerPlay = 2, kPlayerPause = 4, kPlayerStop = 8,
       kPlayerNext = 16, kPlayerPrevious = 32 };
void BT_PlayerAsk(unsigned long what);          /* interrupt level */
void BT_PlayerServiceAtTask(void);

#endif
