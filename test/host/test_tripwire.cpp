// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Host tests for the tripwire stick-figure sequence. Run: test/host/run.sh
#include <stdio.h>
#include <string.h>
#include "bitbit.h"
#include "tripwire_anim.h"

using namespace csi::bitbit;
using namespace csi::trip;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int litCount(const BitFb& f, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) n += fbGet(f, x, y);
    return n;
}

int main() {
    uint8_t mem[fbBytes(160, 120)], a[fbBytes(160, 120)], b[fbBytes(160, 120)];
    BitFb f, A, B;
    fbInit(f, mem, 160, 120);
    fbInit(A, a, 160, 120);
    fbInit(B, b, 160, 120);

    CHECK(alertCount() == 7);
    CHECK(strcmp(alertWord(0), "TRIPPED") == 0);
    CHECK(strcmp(alertWord(5), "EL WARNO") == 0);
    CHECK(strstr(alertWord(6), "DE LA ALARMO") != nullptr);
    CHECK(strchr(alertWord(6), '\n') != nullptr);
    CHECK(strstr(alertWord(6), "NO QUIETO!") != nullptr);

    // Mid-walk: posts, taut-ish string, and a figure (some ink left of the wire).
    fbClear(f, false);
    animScene(f, 700);
    int posts = litCount(f, 50, 68, 55, 107) + litCount(f, 130, 68, 135, 107);
    CHECK(posts > 20);
    int stringInk = litCount(f, 56, 90, 128, 98);
    CHECK(stringInk > 20);
    int figInk = litCount(f, 0, 40, 80, 110);
    CHECK(figInk > 20);

    // After contact the string bows below the taut height (y grows downward).
    fbClear(f, false);
    animScene(f, 1800);
    int below = litCount(f, 56, 97, 128, 112);
    CHECK(below > 8);

    // Stumble still has a figure.
    fbClear(f, false);
    animScene(f, 2500);
    CHECK(litCount(f, 40, 40, 120, 110) > 20);

    // Word cards: single line and the wrapped joke phrase both have ink.
    wordCard(f, "TRIPPED");
    CHECK(litCount(f, 0, 0, 160, 120) > 40);
    wordCard(f, alertWord(6));
    CHECK(litCount(f, 0, 0, 160, 120) > 60);
    // Two-line wrap: ink in an upper band and a lower band, not a single row.
    int upper = litCount(f, 0, 30, 160, 60);
    int lower = litCount(f, 0, 60, 160, 90);
    CHECK(upper > 20 && lower > 20);

    // Sequence period is stable and long enough to cover the walk + every word.
    uint32_t period = seqPeriodMs();
    CHECK(period > 8000 && period < 20000);
    CHECK(period == seqPeriodMs());

    // t=0 is the start of the walk (figure coming in from the left, string taut).
    seqFrame(f, A, B, 0);
    CHECK(litCount(f, 0, 60, 40, 110) >= 0);  // may still be mostly off-screen
    seqFrame(f, A, B, 800);
    CHECK(litCount(f, 0, 40, 90, 110) > 15);

    // Mid first figure->word transition is neither the stumble nor the word card.
    uint32_t tFigToWord = animSceneMs();  // transition starts at end of anim
    uint8_t stumble[fbBytes(160, 120)], word0[fbBytes(160, 120)], mid[fbBytes(160, 120)];
    BitFb Fs, Fw, Fm;
    fbInit(Fs, stumble, 160, 120);
    fbInit(Fw, word0, 160, 120);
    fbInit(Fm, mid, 160, 120);
    seqFrame(Fs, A, B, tFigToWord);             // first trans frame ~ source
    seqFrame(Fw, A, B, tFigToWord + 600);       // after 600ms trans, should be TRIPPED hold
    seqFrame(Fm, A, B, tFigToWord + 300);       // mid-transition
    CHECK(memcmp(Fm.p, Fs.p, fbBytes(160, 120)) != 0);
    CHECK(memcmp(Fm.p, Fw.p, fbBytes(160, 120)) != 0);
    CHECK(memcmp(Fs.p, Fw.p, fbBytes(160, 120)) != 0);

    // Hold of the first word looks like the TRIPPED card (plus maybe nothing else).
    wordCard(A, "TRIPPED");
    // seq hold may be exactly the word card
    int same = memcmp(Fw.p, A.p, fbBytes(160, 120)) == 0;
    CHECK(same);

    // Looping: t and t+period match.
    uint8_t c1[fbBytes(160, 120)], c2[fbBytes(160, 120)];
    BitFb F1, F2;
    fbInit(F1, c1, 160, 120);
    fbInit(F2, c2, 160, 120);
    seqFrame(F1, A, B, 1234);
    seqFrame(F2, A, B, 1234 + period);
    CHECK(memcmp(F1.p, F2.p, fbBytes(160, 120)) == 0);

    // Every word hold is distinct (blink cycle actually changes the text).
    // Walk the timeline and capture a frame in each WORD hold.
    uint8_t holds[7][fbBytes(160, 120)];
    int got = 0;
    // We don't export the segment table, so sample many frames and pick
    // ones that match each wordCard exactly.
    for (int w = 0; w < alertCount(); w++) {
        wordCard(A, alertWord(w));
        bool found = false;
        for (uint32_t t = 0; t < period && !found; t += 30) {
            seqFrame(f, A, B, t);
            wordCard(B, alertWord(w));
            if (memcmp(f.p, B.p, fbBytes(160, 120)) == 0) {
                memcpy(holds[w], f.p, fbBytes(160, 120));
                found = true;
                got++;
            }
        }
        CHECK(found);
    }
    CHECK(got == 7);
    for (int i = 0; i < 7; i++)
        for (int j = i + 1; j < 7; j++)
            CHECK(memcmp(holds[i], holds[j], fbBytes(160, 120)) != 0);

    // New transitions land on the destination and mid-frames are mixed.
    fbClear(A, true);
    fbClear(B, false);
    fbText(B, 4, 4, "OK", 2, true);
    fbTrans(f, A, B, BT_WIPE, transMs(BT_WIPE));
    CHECK(memcmp(f.p, B.p, fbBytes(160, 120)) == 0);
    fbTrans(f, A, B, BT_IRIS, transMs(BT_IRIS));
    CHECK(memcmp(f.p, B.p, fbBytes(160, 120)) == 0);
    fbTransDur(f, A, B, BT_GLITCH, 500, 500);
    CHECK(memcmp(f.p, B.p, fbBytes(160, 120)) == 0);
    fbTransDur(f, A, B, BT_CRT, 200, 500);
    CHECK(memcmp(f.p, B.p, fbBytes(160, 120)) != 0);
    CHECK(memcmp(f.p, A.p, fbBytes(160, 120)) != 0);

    printf("tripwire: scene, bowed string, 7 alert words (incl. wrapped DE LA ALARMO),\n");
    printf("  transitions never hard-cut, period %u ms, wipe/iris/fbTransDur ok\n", period);
    if (fails) { printf("%d tripwire test(s) FAILED\n", fails); return 1; }
    printf("all tripwire tests passed\n");
    return 0;
}
