/* bt_scroll.h -- scrolling the window under the pointer. See bt_scroll.c. */
#ifndef OS9BT_SCROLL_H
#define OS9BT_SCROLL_H

void BT_ScrollLoad(void);               /* task level, at startup */
void BT_ScrollBy(short lines);          /* interrupt level; positive is up */
void BT_ScrollServiceAtTask(void);

#endif
