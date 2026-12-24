/*
 * bt_padmap.h -- where a gamepad's controls sit in its reports, read from its own HID
 * report descriptor, and those reports as keyboard reports.
 *
 * Dependency-free apart from bt_bootreport.h, and host-tested: tests/test_padmap.c.
 */
#ifndef OS9BT_PADMAP_H
#define OS9BT_PADMAP_H

#include "bt_bootreport.h"

#define BT_PAD_BUTTONS   16
#define BT_PAD_NO_FIELD  0xFFFF

/* A field of the report, counted in bits after the report ID byte. */
typedef struct {
    unsigned short bit;         /* BT_PAD_NO_FIELD = the pad has no such control */
    unsigned char  size;
    unsigned char  reportId;    /* 0 = the descriptor declares no IDs */
    long           min, max;
} BTPadField;

typedef struct {
    BTPadField     x, y, hat, battery;
    BTPadField     dpad[4];                    /* up, down, right, left as single bits */
    BTPadField     button[BT_PAD_BUTTONS];     /* by HID button number, less one */
    short          nButtons;                   /* the highest one declared */
} BTPadMap;

/* Fills *map from a report descriptor. Returns 0 if it describes no joystick or gamepad
 * with a direction control or a button. */
int BT_PadMapParse(const unsigned char *desc, unsigned short len, BTPadMap *map);

/* Collects an SDP attribute value from the bytes BTstack hands out one at a time: byte `at`
 * of a value `len` long. BTstack reports len 0 until the value's own header has gone by, so
 * those first bytes must be kept without it. Returns len on the last byte, else 0. */
unsigned short BT_PadCollect(unsigned char *buf, unsigned short cap, unsigned short at,
                             unsigned short len, unsigned char byte);

/* Finds the descriptor inside the value of SDP attribute 0x0206, HIDDescriptorList.
 * Returns its length and points *desc at it, or returns 0. */
unsigned short BT_PadFindDescriptor(const unsigned char *attr, unsigned short len,
                                    const unsigned char **desc);

/* A framed input report (A1 ...) as the keyboard report that plays the same keys, for
 * BT_KeyEvents with a BTKeyState of its own. Returns 0 if it carries no controls.
 *
 *     d-pad, stick   arrows       left shoulder   Shift    left trigger   Z
 *     south button   Space        right shoulder  Tab      right trigger  X
 *     east           Return       select          Escape
 *     west           Control      start           P
 *     north          Option
 */
int BT_PadDecode(const BTPadMap *map, const unsigned char *p, unsigned short len,
                 BTHidReport *out);

/* The battery level a report carries, 0..100, or -1. */
int BT_PadBattery(const BTPadMap *map, const unsigned char *p, unsigned short len);

#endif /* OS9BT_PADMAP_H */
