/* test_sbc_bench.c -- the bytes SBC Speed expects, checked on the host. run-tests.sh links it
 * with the encoder. */
#include <stdio.h>
#include "../sbc-bench/sbc_bench_core.h"

static short pcm[kClipShorts];

static int check(int bitpool, int size, unsigned long want)
{
    unsigned long crc = 0;
    int i, len, bad = 0;
    Bench_Start(bitpool);
    for (i = 0; i < kClipFrames; i++) {
        unsigned char *p = Bench_Frame(pcm + i * kFrameSamples * 2, &len);
        if (len != size || p[0] != 0x9C || p[1] != 0xBD || p[2] != bitpool) bad++;
        crc = Bench_Crc(crc, p, len);
    }
    if (bad || crc != want) {
        printf("  FAIL bitpool %d: %d bad frames, crc 0x%08lX, expected 0x%08lX\n",
               bitpool, bad, crc, want);
        return 1;
    }
    return 0;
}

int main(void)
{
    int bad;
    Bench_MakeClip(pcm);
    /* 4 header bytes, 8 of scale factors, 1 of joint bits, 16 blocks of `bitpool` bits */
    bad  = check(kBitpoolHigh,   13 + 2 * kBitpoolHigh, kCrcHigh);
    bad += check(kBitpoolMiddle, 13 + 2 * kBitpoolMiddle, kCrcMiddle);
    if (!bad) printf("all SBC bench tests passed\n");
    return bad != 0;
}
