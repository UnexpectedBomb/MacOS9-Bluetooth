/*
 * bt_wheel.h -- how many lines a mouse asks to scroll: from its wheel, or from a finger on an
 * Apple Magic Mouse 2. Arithmetic only, host-tested: tests/test_wheel.c. Positive is up.
 */
#ifndef OS9BT_WHEEL_H
#define OS9BT_WHEEL_H

#define BT_LINES_PER_NOTCH  3
#define BT_TOUCH_IDS        16

typedef struct {
    unsigned short on, moving;          /* a bit for each finger */
    short          y[BT_TOUCH_IDS];     /* where it was when last counted */
} BTTouch;

/* 1 if this is the report such a mouse sends, with fingers or without. */
int BT_IsTouchMouse(const unsigned char *p, unsigned short len);

/* The lines one report asks for. *t starts as zeros. */
short BT_TouchLines(BTTouch *t, const unsigned char *p, unsigned short len);

#endif
