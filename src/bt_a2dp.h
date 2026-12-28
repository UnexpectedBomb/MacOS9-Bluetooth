/* bt_a2dp.h -- sending sound to A2DP headphones and speakers. Interrupt level, except
 * BT_AvLinkSound and BT_AvShareGet, which only move an address. See bt_a2dp.c. */
#ifndef OS9BT_A2DP_H
#define OS9BT_A2DP_H

void  BT_AvLinkSound(void *link);                           /* a BTSoundLink, or NULL */
void  BT_AvInit(void);                                      /* after l2cap and sdp_client */
void  BT_AvAfterPairing(const unsigned char *addr6);
void  BT_AvLinkUp(const unsigned char *addr6);              /* an audio device's link came up */
void  BT_AvLinkDown(unsigned long handle, unsigned char reason);
void  BT_AvForget(unsigned long hi, unsigned long lo);      /* do not call it back */
void  BT_AvSleep(void);                 /* the links go down for a sleep: call it back after it */
unsigned long BT_AvTest(unsigned long hi, unsigned long lo);
unsigned long BT_AvStop(void);
void  BT_AvGone(void);                                      /* the adapter or the driver goes */
int   BT_AvPlaying(void);
void  BT_AvTick(void);                                      /* every 10 ms */
void *BT_AvShareGet(void);
void  BT_AvLog(unsigned long code, unsigned long value);    /* bt_avshare.h */
int   BT_ScanOrPairing(void);                               /* bt_btstack.c's */

#endif
