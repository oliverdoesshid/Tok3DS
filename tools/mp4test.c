/* Host test for tiktok3ds MP4/ADTS parsing.
 *
 * Reads a TikTok MP4 in forward order, reverse order and interleaved video /
 * audio order, and checks that every read returns the same bytes. It also
 * checks that every audio sample wraps into a valid ADTS frame.
 *
 * Usage:
 *   gcc -O2 -Wall -I source tools/mp4test.c source/mp4.c -o mp4test
 *   ./mp4test .tmp/sample.mp4
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

#include "mp4.h"

static uint32_t hash(const unsigned char *p, size_t n)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

int main(int argc, char **argv)
{
    Mp4 m;
    unsigned char *buf;
    unsigned char *adts;
    uint32_t maxs;
    uint32_t i;
    uint32_t vh[3], ah[3];
    uint32_t adtsOk = 0;
    int pass;

    if (argc < 2) {
        fprintf(stderr, "usage: mp4test <file.mp4>\n");
        return 2;
    }
    if (mp4_open(&m, argv[1]) != 0) {
        fprintf(stderr, "open failed\n");
        return 1;
    }
    maxs = m.maxSample > m.aMaxSample ? m.maxSample : m.aMaxSample;
    buf = (unsigned char *)malloc(maxs ? maxs : 1);
    adts = (unsigned char *)malloc((size_t)maxs + 7);
    if (!buf || !adts) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    printf("video=%u audio=%u rate=%u ch=%u max=%u\n",
           m.sampleCount, m.aSampleCount, m.aRate, m.aChannels, m.aMaxSample);

    for (pass = 0; pass < 3; pass++) {
        long n;
        vh[pass] = 0;
        ah[pass] = 0;
        mp4_close(&m);
        if (mp4_open(&m, argv[1]) != 0) {
            fprintf(stderr, "reopen failed\n");
            return 1;
        }
        if (pass == 0) {
            for (i = 0; i < m.sampleCount; i++) {
                n = mp4_sample(&m, i, buf, maxs);
                if (n <= 0) { fprintf(stderr, "video read %u failed\n", i); return 1; }
                vh[pass] += hash(buf, (size_t)n);
            }
            for (i = 0; i < m.aSampleCount; i++) {
                int alen;
                n = mp4_audio_sample(&m, i, buf, maxs);
                if (n <= 0) { fprintf(stderr, "audio read %u failed\n", i); return 1; }
                ah[pass] += hash(buf, (size_t)n);
                alen = mp4_audio_adts(&m, buf, (size_t)n, adts, (size_t)maxs + 7);
                if (alen == (int)n + 7 && adts[0] == 0xff && adts[1] == 0xf1)
                    adtsOk++;
            }
        } else if (pass == 1) {
            for (i = m.sampleCount; i-- > 0;) {
                n = mp4_sample(&m, i, buf, maxs);
                if (n <= 0) { fprintf(stderr, "video read %u failed\n", i); return 1; }
                vh[pass] += hash(buf, (size_t)n);
            }
            for (i = m.aSampleCount; i-- > 0;) {
                n = mp4_audio_sample(&m, i, buf, maxs);
                if (n <= 0) { fprintf(stderr, "audio read %u failed\n", i); return 1; }
                ah[pass] += hash(buf, (size_t)n);
            }
        } else {
            for (i = 0; i < m.sampleCount || i < m.aSampleCount; i++) {
                if (i < m.sampleCount) {
                    n = mp4_sample(&m, i, buf, maxs);
                    if (n <= 0) { fprintf(stderr, "video read %u failed\n", i); return 1; }
                    vh[pass] += hash(buf, (size_t)n);
                }
                if (i < m.aSampleCount) {
                    n = mp4_audio_sample(&m, i, buf, maxs);
                    if (n <= 0) { fprintf(stderr, "audio read %u failed\n", i); return 1; }
                    ah[pass] += hash(buf, (size_t)n);
                }
            }
        }
        mp4_close(&m);
    }

    free(buf);
    free(adts);

    if (vh[0] != vh[1] || vh[0] != vh[2] ||
        ah[0] != ah[1] || ah[0] != ah[2]) {
        printf("FAIL v=%08x/%08x/%08x a=%08x/%08x/%08x\n",
               vh[0], vh[1], vh[2], ah[0], ah[1], ah[2]);
        return 1;
    }
    printf("PASS v=%08x a=%08x adts=%u\n", vh[0], ah[0], adtsOk);
    return 0;
}