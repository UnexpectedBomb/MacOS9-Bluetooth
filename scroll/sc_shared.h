/* What the scrolling code tells the driver and TrackpadLog, through Gestalt. 4 byte fields only, so
 * the 68K code and the PowerPC code agree on the layout. */
#ifndef SC_SHARED_H
#define SC_SHARED_H

#define kScSelector 'TPs6'
#define kScMagic    0x53435036UL        /* 'SCP6' */

typedef struct {
    unsigned long          magic;
    unsigned long          entry;       /* the event filter, to be put in the low-memory vector */
    unsigned long          oldSlot;     /* where the previous filter's address must be saved */
    volatile unsigned long speed;       /* lines per 8 ticks of the driver */
    volatile unsigned long events;      /* event loop passes seen */
    volatile unsigned long clicks;      /* arrow clicks made up for an application */
    volatile unsigned long handled;     /* ...that reached TrackControl */
    volatile unsigned long missed;      /* ...that did not */
    volatile unsigned long lines;       /* calls to a scrolling procedure */
    volatile unsigned long outside;     /* pointer not over the front window */
    volatile unsigned long noBar;       /* no usable scroll bar there */
} ScBlock;

#endif
