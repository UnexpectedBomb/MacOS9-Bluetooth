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
    BTPadField     second[2][2];               /* { Z, Rz } and { Rx, Ry } */
    /* Some pads put the second stick in Z and Rz and their analog triggers in Rx and Ry,
     * others the reverse. The pair that rests in the middle is the stick; until a report
     * shows that, this is -1 and the stick does nothing. */
    short          stick;
    BTPadField     wheel;                      /* mice only */
} BTPadMap;

/* Fills *map from a report descriptor. Returns 0 if it describes no joystick or gamepad
 * with a direction control or a button. */
int BT_PadMapParse(const unsigned char *desc, unsigned short len, BTPadMap *map);

/* The same for a mouse: X, Y, wheel and buttons. Returns 0 if it describes none. */
int BT_MouseMapParse(const unsigned char *desc, unsigned short len, BTPadMap *map);

/* A framed input report by that map. Returns 0 if it carries no motion. */
int BT_MouseMapDecode(const BTPadMap *map, const unsigned char *p, unsigned short len,
                      BTMouseReport *out);

/* Collects an SDP attribute value from the bytes BTstack hands out one at a time: byte `at`
 * of a value `len` long. BTstack reports len 0 until the value's own header has gone by, so
 * those first bytes must be kept without it. Returns len on the last byte, else 0. */
unsigned short BT_PadCollect(unsigned char *buf, unsigned short cap, unsigned short at,
                             unsigned short len, unsigned char byte);

/* Finds the descriptor inside the value of SDP attribute 0x0206, HIDDescriptorList.
 * Returns its length and points *desc at it, or returns 0. */
unsigned short BT_PadFindDescriptor(const unsigned char *attr, unsigned short len,
                                    const unsigned char **desc);

/* What each control does. A button holds a HID keyboard usage or one of these. */
#define BT_PADACT_NONE   0x00
#define BT_PADACT_LEFT   0xF0       /* mouse button */
#define BT_PADACT_RIGHT  0xF1       /* with Control: that is a right click on Mac OS 9 */

enum {                              /* the d-pad and the sticks */
    BT_PADDIR_NONE = 0,
    BT_PADDIR_ARROWS,
    BT_PADDIR_LEFTRIGHT,            /* arrow keys, one axis only */
    BT_PADDIR_UPDOWN,
    BT_PADDIR_WASD,
    BT_PADDIR_POINTER,              /* sticks only */
    BT_PADDIR_COUNT
};
#define BT_PAD_SPEEDS    4

typedef struct {
    unsigned char button[BT_PAD_BUTTONS];   /* by HID button number, less one */
    unsigned char stick[2];
    unsigned char dpad;
    unsigned char speed;                    /* of the pointer, 0..BT_PAD_SPEEDS-1 */
} BTPadConfig;

/* The Default profile, by where the buttons usually are on a pad that declares as many:
 *
 *     d-pad, left stick  arrows     left shoulder   Shift    left trigger   Z
 *     south button       Space      right shoulder  Tab      right trigger  X
 *     east               Return     select          Escape   left stick in  click
 *     west               Control    start           P        right stick in right click
 *     north              Option     right stick     the pointer
 */
void BT_PadStandard(const BTPadMap *map, BTPadConfig *cfg);

/* 1 if the pad's buttons follow Android's order, 0 for the PC one. */
int BT_PadIsAndroid(const BTPadMap *map);

/* A framed input report (A1 ...) as the keyboard report that plays the same keys, for
 * BT_KeyEvents with a BTKeyState of its own. Returns 0 if it carries no controls. */
int BT_PadDecode(BTPadMap *map, const BTPadConfig *cfg, const unsigned char *p,
                 unsigned short len, BTHidReport *out);

/* The pointer's share of a report. */
typedef struct {
    short         x, y;         /* speed, -256..256, right and down positive */
    unsigned char buttons;      /* 1 = left, 2 = right */
    long          carryX, carryY;
} BTPadPointer;

/* Returns 0 if the report has no controls, and then leaves *s alone. */
int BT_PadPointerRead(BTPadMap *map, const BTPadConfig *cfg, const unsigned char *p,
                      unsigned short len, BTPadPointer *s);

/* The motion for `ms` milliseconds at the current speed. Keeps the fraction for next time. */
void BT_PadPointerMove(BTPadPointer *s, const BTPadConfig *cfg, unsigned long ms,
                       short *dx, short *dy);

/* Which controls are held: bit 0..15 the buttons, then these. */
#define BT_PADHELD_DPAD    0x10000UL
#define BT_PADHELD_STICK1  0x20000UL
#define BT_PADHELD_STICK2  0x40000UL
int BT_PadHeld(BTPadMap *map, const unsigned char *p, unsigned short len, unsigned long *held);
unsigned long BT_PadHas(const BTPadMap *map);       /* the same bits, for what exists */

/* The battery level a report carries, 0..100, or -1. */
int BT_PadBattery(const BTPadMap *map, const unsigned char *p, unsigned short len);

#endif /* OS9BT_PADMAP_H */
