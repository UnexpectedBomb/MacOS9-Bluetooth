/* bt_a2dp.h -- sending sound to A2DP headphones and speakers. Interrupt level, except that
 * BT_AvShareGet is a plain address. See bt_a2dp.c. */
#ifndef OS9BT_A2DP_H
#define OS9BT_A2DP_H

void  BT_AvInit(void);                                      /* after l2cap and sdp_client */
void  BT_AvAfterPairing(const unsigned char *addr6);
void  BT_AvLinkUp(const unsigned char *addr6);              /* an audio device's link came up */
unsigned long BT_AvTest(unsigned long hi, unsigned long lo);
unsigned long BT_AvStop(void);
int   BT_AvPlaying(void);
void  BT_AvTick(void);                                      /* every 10 ms while playing */
void *BT_AvShareGet(void);

#endif
