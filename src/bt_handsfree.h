/* bt_handsfree.h -- the battery level of headphones. See bt_handsfree.c. Interrupt level. */
#ifndef OS9BT_HANDSFREE_H
#define OS9BT_HANDSFREE_H

void BT_HfInit(void);                           /* after l2cap and sdp_client */
void BT_HfStart(const unsigned char *addr6);    /* its sound channel is open */
void BT_HfStop(void);                           /* and closed: do not begin any more */

#endif
