// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Host tests for the 1-bit helpers adapted from LFD3K-SM. Run: test/host/run.sh
#include <stdio.h>
#include <string.h>
#include "bitbit.h"
#include "mono.h"
using namespace csi::bitbit;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void testRowExpansion() {
    uint8_t bits[1]={0};BitFb f;fbInit(f,bits,3,1);fbSet(f,0,0);fbSet(f,2,0);
    uint16_t row[14];for(auto& v:row)v=0x1234;
    CHECK(fbExpandRow2x(f,0,0xfd20,0,row,12));
    for(int y=0;y<2;y++)for(int x=0;x<6;x++)CHECK(row[y*6+x]==(x<2||x>=4?0xfd20:0));
    CHECK(row[12]==0x1234 && row[13]==0x1234);
    CHECK(!fbExpandRow2x(f,0,0,0,row,11));CHECK(!fbExpandRow2x(f,1,0,0,row,12));
    CHECK(fbExpandRow2x(f,0,0,0xffff,row,12));CHECK(row[0]==0 && row[2]==0xffff);
    printf("retro rows: 2x expansion, inversion and buffer limits passed\n");
}

int main() {
    const uint8_t packed[]={0x1e,0x40};
    CHECK(csi::palette4Index(packed,0)==1 && csi::palette4Index(packed,1)==14);
    CHECK(csi::palette4Index(packed,2)==4 && csi::palette4Index(packed,3)==0);
    CHECK(csi::monoIndex(0,0,0)==0);
    CHECK(csi::monoIndex(20,20,20)==0);
    CHECK(csi::monoIndex(30,30,30)==1);
    CHECK(csi::monoIndex(70,70,70)==2);
    CHECK(csi::monoIndex(100,100,100)==3);
    CHECK(csi::monoIndex(255,140,0)==3);
    CHECK(csi::monoIndex(255,32,32)==3);
    CHECK(csi::monoIndex(200,200,200)==3);

    for(int level=0;level<4;level++){
        const uint8_t value[4]={0,30,70,200};
        const int expected[4]={0,3,10,16};
        int lit=0;
        for(int y=0;y<4;y++)for(int x=0;x<4;x++){
            bool pixel=csi::monoPixel(value[level],value[level],value[level],x,y);
            lit+=pixel;
            CHECK(pixel==csi::monoPixel(value[level],value[level],value[level],x+4,y+4));
        }
        CHECK(lit==expected[level]);
    }
    testRowExpansion();
    uint8_t buf[fbBytes(64, 32)];
    BitFb f;
    fbInit(f, buf, 64, 32);
    fbClear(f, false);
    CHECK(!fbGet(f, 3, 3));
    fbSet(f, 3, 3, true);
    CHECK(fbGet(f, 3, 3));
    fbText(f, 2, 2, "A", 1, true);
    CHECK(textW("A", 1) == 5);
    CHECK(textW("AB", 1) == 11);
    CHECK(textW("\xC2\xA1", 1) == 5);  // ¡ is one cell, not two bytes
    CHECK(smooth(0) == 0 && smooth(1024) == 1024);
    CHECK(smooth(512) > 500 && smooth(512) < 600);

    uint8_t a[fbBytes(32, 16)], b[fbBytes(32, 16)], o[fbBytes(32, 16)];
    BitFb A, B, O;
    fbInit(A, a, 32, 16);
    fbInit(B, b, 32, 16);
    fbInit(O, o, 32, 16);
    fbClear(A, true);
    fbClear(B, false);
    fbText(B, 2, 4, "OK", 1, true);
    fbTrans(O, A, B, BT_CRT, 0);
    // start of CRT: still looks like A (full height)
    int lit = 0;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 32; x++) lit += fbGet(O, x, y);
    CHECK(lit > 32 * 8);
    fbTrans(O, A, B, BT_CRT, transMs(BT_CRT));
    // end: equals B
    CHECK(memcmp(O.p, B.p, fbBytes(32, 16)) == 0);
    fbTrans(O, A, B, BT_GLITCH, transMs(BT_GLITCH));
    CHECK(memcmp(O.p, B.p, fbBytes(32, 16)) == 0);
    fbTrans(O, A, B, BT_WIPE, transMs(BT_WIPE));
    CHECK(memcmp(O.p, B.p, fbBytes(32, 16)) == 0);
    fbTrans(O, A, B, BT_IRIS, transMs(BT_IRIS));
    CHECK(memcmp(O.p, B.p, fbBytes(32, 16)) == 0);
    fbTransDur(O, A, B, BT_PIXEL, 200, 200);
    CHECK(memcmp(O.p, B.p, fbBytes(32, 16)) == 0);
    printf("bitbit: CRT, GLITCH, WIPE, IRIS and fbTransDur land on the new frame, font and smooth ok\n");
    if (fails) { printf("%d bitbit test(s) FAILED\n", fails); return 1; }
    printf("all bitbit tests passed\n");
    return 0;
}
