/* What a driver tells the scrolling code, through Gestalt. The same block as in the
 * MacOS9-Trackpad driver, which this one shares the code with when both are installed. */
#ifndef TP_SHARED_H
#define TP_SHARED_H

#define kTpScrollSelector 'TPsl'
#define kTpScrollMagic    0x54505331UL  /* 'TPS1' */

typedef struct {                        /* 4 byte fields only: 68K and PowerPC agree */
    UInt32          magic;
    volatile SInt32 lines;              /* running total, positive = scroll down */
    volatile UInt32 tick;               /* when it last changed */
} TpScrollBlock;

#endif
