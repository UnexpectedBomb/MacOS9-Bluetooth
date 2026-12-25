/*
 * bt_padshare.h -- what the driver and the control panel share about gamepads, and the
 * preferences file of their button profiles.
 *
 * The panel gets the address of the driver's BTPadShare from kCmdPadShare. It writes `beat`
 * and `set`; the driver writes `pad`. The file is the panel's: the driver only reads it, at
 * start-up. Both sides are built by the same compiler, so the structures match.
 */
#ifndef OS9BT_PADSHARE_H
#define OS9BT_PADSHARE_H

#include "bt_padmap.h"

#define kCmdPadShare     11             /* the mailbox command; the result is the address */
#define BT_PADSHARE_MAGIC 0x42545053UL  /* 'BTPS' */
#define BT_PADSHARE_VERS  1UL
#define BT_PADSHARE_PADS  2
#define BT_PADSHARE_SETS  8

typedef struct {
    unsigned long magic, version;
    /* The panel's window changes this while it is open and in front, and the pads then type
     * nothing: a button pressed to find its row must not also press OK. 0 = closed. */
    volatile unsigned long beat;
    struct {
        volatile unsigned long hi, lo;      /* 0, 0 = no pad whose layout is known */
        volatile unsigned long held;        /* BT_PadHeld's */
        unsigned long  has;                 /* the controls it has, same bits */
        unsigned long  named;               /* 1 = Android button order, 0 = the PC one */
        BTPadConfig    standard;            /* the Default profile for this pad */
    } pad[BT_PADSHARE_PADS];
    struct {
        volatile unsigned long hi, lo;      /* 0, 0 = free */
        BTPadConfig    cfg;
    } set[BT_PADSHARE_SETS];                /* pads that do not use Default */
} BTPadShare;

/* The file: magic, version, count, then the records. */
#define BT_PADFILE_NAME   "\pBluetooth Gamepad Profiles"
#define BT_PADFILE_MAGIC  0x42544750UL  /* 'BTGP' */
#define BT_PADFILE_VERS   1UL
#define BT_PADFILE_MAX    24
#define BT_PADNAME_CHARS  24

typedef struct {
    unsigned long hi, lo;
    unsigned long active;                   /* the one in use for this pad; none = Default */
    char          name[BT_PADNAME_CHARS];
    BTPadConfig   cfg;
} BTPadProfile;

BTPadShare *BT_PadShareGet(void);           /* the driver's; any level */

#endif /* OS9BT_PADSHARE_H */
