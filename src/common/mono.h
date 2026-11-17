// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC.
#pragma once
#include <stdint.h>
namespace csi {
// Preserve colored highlights as white; reserve static stipple for dim details.
inline uint8_t monoIndex(uint8_t r,uint8_t g,uint8_t b){
    uint8_t v=r>g?r:g;v=v>b?v:b;
    return v<24?0:v<55?1:v<96?2:3;
}
inline bool monoLevelPixel(uint8_t level,int x,int y){
    static const uint8_t tones[4]={0,3,10,16};
    static const uint8_t bayer[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    return bayer[(y&3)*4+(x&3)]<tones[level&3];
}
inline bool monoPixel(uint8_t r,uint8_t g,uint8_t b,int x,int y){return monoLevelPixel(monoIndex(r,g,b),x,y);}
inline uint8_t palette4Index(const uint8_t* row,int x){return (row[x/2]>>((x&1)?0:4))&15;}
}
