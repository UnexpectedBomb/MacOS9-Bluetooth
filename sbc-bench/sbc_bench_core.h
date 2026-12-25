/* sbc_bench_core.h -- the part of SBC Speed that also runs on the build host. */
#ifndef SBC_BENCH_CORE_H
#define SBC_BENCH_CORE_H

#include "../vendor/btstack/3rd-party/bluedroid/encoder/include/sbc_encoder.h"

#define kBenchRate        44100
#define kFrameSamples     128           /* 16 blocks of 8 subbands: 2.9 ms */
#define kClipFrames       344           /* about one second */
#define kClipShorts       (kClipFrames * kFrameSamples * 2)

/* Joint stereo at 44.1 kHz. 53 is the most headphones accept, 35 is "middle quality". */
#define kBitpoolHigh      53
#define kBitpoolMiddle    35

/* CRC-32 of the clip encoded once from a fresh start. tests/test_sbc_bench.c checks these on
 * the host, the program on the Mac: the same bytes mean the same encoder. */
#define kCrcHigh          0xC9E49B81UL
#define kCrcMiddle        0xB88207ADUL

void          Bench_MakeClip(short *pcm);                   /* kClipShorts values */
void          Bench_Start(int bitpool);
/* One frame; returns its bytes, *len their number. */
unsigned char *Bench_Frame(const short *pcm, int *len);
unsigned long Bench_Crc(unsigned long crc, const unsigned char *p, int n);  /* start with 0 */

#endif
