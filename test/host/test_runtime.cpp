// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money.
#include "runtime.h"
#include "sensing.h"
#include "perimeter.h"
#include "field.h"
#include <assert.h>
#include <stdio.h>
#include <thread>
#include <chrono>
#include <string.h>
using namespace csi;
namespace rt=csi::runtime;
static int fieldRuns=0,webRuns=0,displayRuns=0;
static char order[4]={};static int orderAt=0;
static void fieldTick(){assert(!rt::drawingAllowed());fieldRuns++;order[orderAt++]='F';}
static void web(){assert(!rt::drawingAllowed());webRuns++;order[orderAt++]='W';std::this_thread::sleep_for(std::chrono::milliseconds(8));}
static void display(){assert(rt::drawingAllowed());assert(rt::takeFrame());displayRuns++;order[orderAt++]='D';}
int main(){
 assert(rt::taskPolicy(rt::Task::Election).stackBytes>=6144);
 assert(rt::memoryLimit(rt::Memory::Zones)>=sizeof(ZoneModel));
 assert(rt::memoryLimit(rt::Memory::ClassicLinks)>=sizeof(LinkTracker)*kNumLinks);
 assert(rt::memoryLimit(rt::Memory::MeshLinks)>=sizeof(perim::PerimLink)*perim::kMaxNbr);
 assert(rt::memoryLimit(rt::Memory::MeshMap)>=sizeof(perim::PerimMap));
 assert(rt::memoryLimit(rt::Memory::Replay)>=sizeof(field::HeatReplay));
 assert(rt::memoryLimit(rt::Memory::Breathing)>=sizeof(float)*kBands*kHist);
 assert(!rt::canAllocate(rt::Memory::Graphics,20004,{70000,3188}));
 assert(!rt::canAllocate(rt::Memory::Graphics,20004,{22000,22000}));
 assert(rt::canAllocate(rt::Memory::Graphics,20004,{30000,24000}));
 rt::configure(true,true);
 assert(!rt::make<ZoneModel>(rt::Memory::Zones));
 auto* graphics=rt::allocate(rt::Memory::Graphics,20004);assert(graphics);
 assert(!rt::allocate(rt::Memory::Graphics,20004));
 assert(rt::memoryState(rt::Memory::Graphics).bytes==20004);
 int unrelated=0;rt::release(rt::Memory::Graphics,&unrelated);
 assert(rt::memoryState(rt::Memory::Graphics).bytes==20004);
 rt::release(rt::Memory::Graphics,graphics);rt::release(rt::Memory::Graphics,graphics);
 assert(rt::memoryState(rt::Memory::Graphics).bytes==0);
 rt::configure(false,false);assert(!rt::allocate(rt::Memory::Graphics,10));
 auto* zones=rt::allocate(rt::Memory::Zones,sizeof(ZoneModel));assert(zones);
 rt::release(rt::Memory::Zones,zones);
 assert(rt::due(10,0xfffffffeu,12,false));assert(!rt::due(10,0xfffffffeu,13,false));
 assert(rt::due(1,1,40,true));
 rt::addService(rt::Service::Field,fieldTick);rt::addService(rt::Service::Web,web);rt::addService(rt::Service::Display,display);
 rt::poll();assert(fieldRuns==1 && webRuns==1 && displayRuns==1);
 assert(!rt::drawingAllowed());assert(!rt::takeFrame());
 assert(strcmp(order,"FWD")==0);
 assert(rt::serviceState(rt::Service::Display).runs==1);
 assert(rt::serviceState(rt::Service::Web).overruns==1);
 printf("runtime: mode admission, real heap constraints, ownership, clock wrap and drawing authority passed\n");
 printf("zone model %u B, classic links %u B, mesh links %u B\n",(unsigned)sizeof(ZoneModel),(unsigned)(sizeof(LinkTracker)*kNumLinks),(unsigned)(sizeof(perim::PerimLink)*perim::kMaxNbr));
}
