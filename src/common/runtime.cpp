// SPDX-License-Identifier: GPL-3.0-or-later
// S3NS3M31 / CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money.
#include "runtime.h"
#include <stdlib.h>
#include <stdio.h>
#ifdef ARDUINO
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#else
#include <chrono>
#endif
namespace csi { namespace runtime {
namespace {
constexpr size_t mi=static_cast<size_t>(Memory::Count),ti=static_cast<size_t>(Task::Count),
                qi=static_cast<size_t>(Queue::Count),si=static_cast<size_t>(Service::Count);
struct Allocation {void* ptr=nullptr;size_t bytes=0;uint32_t refusals=0;bool pending=false;};
Allocation memory[mi];
void* tasks[ti]={};void* queues[qi]={};void* mutexes[static_cast<size_t>(Mutex::Count)]={};
struct Job {void(*tick)()=nullptr;uint32_t previous=0;bool first=true;ServiceState stats={};};
Job jobs[si];
bool meshMode=false,hasDisplay=true,started=false;
Service active=Service::Count;
uint32_t frameAt=0;bool firstFrame=true;
#ifdef ARDUINO
TaskHandle_t displayOwner=nullptr;
#endif
constexpr size_t limits[mi]={20004,32768,65536,65536,24576,2048,4096,8192,2048,2048,
                            4096,4096,4096,2048,8192,8192,16384};
constexpr const char* names[mi]={"graphics","zones","classic-links","mesh-links","map","morph",
    "event-log","replay","replay-geometry","pending-geometry","serial-events","web-events",
    "web-replay","web-geometry","web-cells","tunes","breathing"};
constexpr TaskPolicy policies[ti]={{"csi",6144,5,1},{"tx",4096,6,1},{"fout",2048,3,1},
    {"pcsi",6144,5,1},{"pbcn",3072,6,1},{"prly",3072,6,1},{"psink",4096,4,1},
    {"pelct",6144,4,1},{"pmap",4096,4,1},{"psnap",4096,4,1},{"pipe",8192,5,1},
    {"cfg",3072,4,1},{"hunt",2048,2,1}};
constexpr uint16_t depths[qi]={32,48,24,8,16};
// Input is sampled frequently; drawing has a separate frame budget.
constexpr uint32_t periods[si]={2,5,2},budgets[si]={1500,6000,35000};
#ifdef ARDUINO
portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
void enter(){portENTER_CRITICAL(&lock);}void leave(){portEXIT_CRITICAL(&lock);}
uint32_t clockUs(){return micros();}uint32_t clockMs(){return millis();}
#else
void enter(){}void leave(){}
uint32_t clockUs(){return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
uint32_t clockMs(){return clockUs()/1000;}
#endif
bool enabled(Memory owner){
    if(owner==Memory::Graphics)return hasDisplay;
    if(owner==Memory::Zones || owner==Memory::ClassicLinks || owner==Memory::Breathing)return !meshMode;
    return true;
}
size_t reserve(Memory owner){
    if(owner==Memory::Zones)return 4096+(hasDisplay && !memory[static_cast<size_t>(Memory::Graphics)].ptr?limits[0]:0);
    return owner==Memory::Graphics || owner==Memory::WebEvents || owner==Memory::WebReplay ||
           owner==Memory::WebReplayGeom || owner==Memory::WebCells ? 4096:0;
}
}
const TaskPolicy& taskPolicy(Task task){return policies[static_cast<size_t>(task)];}
size_t memoryLimit(Memory owner){return limits[static_cast<size_t>(owner)];}
bool canAllocate(Memory owner,size_t bytes,Heap heap){
    return bytes && bytes<=memoryLimit(owner) && bytes<=heap.largestBlock &&
           bytes<=heap.freeBytes && reserve(owner)<=heap.freeBytes-bytes;
}
bool due(uint32_t now,uint32_t previous,uint32_t period,bool first){return first || uint32_t(now-previous)>=period;}
void configure(bool mesh,bool display){
    meshMode=mesh;hasDisplay=display;
#ifdef ARDUINO
    displayOwner=xTaskGetCurrentTaskHandle();
#endif
}
Heap usableHeap(){
#ifdef ARDUINO
    return {heap_caps_get_free_size(MALLOC_CAP_8BIT),heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)};
#else
    size_t used=0;for(auto& a:memory)used+=a.bytes;return {1024*1024-used,1024*1024-used};
#endif
}
void* allocate(Memory owner,size_t bytes){
    size_t i=static_cast<size_t>(owner);Heap heap=usableHeap();
    enter();auto& a=memory[i];
    bool ok=enabled(owner) && !a.ptr && !a.pending && canAllocate(owner,bytes,heap);
    if(!ok){a.refusals++;leave();return nullptr;}
    a.pending=true;leave();
#ifdef ARDUINO
    void* p=heap_caps_malloc(bytes,MALLOC_CAP_8BIT);
#else
    void* p=malloc(bytes);
#endif
    enter();a.pending=false;a.ptr=p;a.bytes=p?bytes:0;if(!p)a.refusals++;leave();
    return p;
}
void release(Memory owner,void* ptr){
    enter();auto& a=memory[static_cast<size_t>(owner)];
    if(!ptr || ptr!=a.ptr){leave();return;}a.ptr=nullptr;a.bytes=0;leave();free(ptr);
}
MemoryState memoryState(Memory owner){enter();auto& a=memory[static_cast<size_t>(owner)];MemoryState s={a.bytes,a.refusals};leave();return s;}
bool taskRunning(Task task){return tasks[static_cast<size_t>(task)]!=nullptr;}
bool startTask(Task task,void(*entry)(void*),void* arg){
    size_t i=static_cast<size_t>(task);if(tasks[i])return true;auto p=taskPolicy(task);
#ifdef ARDUINO
    TaskHandle_t handle=nullptr;
    if(xTaskCreatePinnedToCore(entry,p.name,p.stackBytes,arg,p.priority,&handle,p.core)!=pdPASS){Serial.printf("# resource fault: task %s unavailable\n",p.name);return false;}
    tasks[i]=handle;return true;
#else
    (void)entry;(void)arg;(void)p;return false;
#endif
}
void* createQueue(Queue queue,size_t itemBytes){
    size_t i=static_cast<size_t>(queue);if(queues[i])return queues[i];
#ifdef ARDUINO
    queues[i]=xQueueCreate(depths[i],itemBytes);
#else
    (void)itemBytes;
#endif
    return queues[i];
}
void* createMutex(Mutex mutex){
    auto i=static_cast<size_t>(mutex);if(mutexes[i])return mutexes[i];
#ifdef ARDUINO
    mutexes[i]=xSemaphoreCreateMutex();
#endif
    return mutexes[i];
}
uint16_t pingStackBytes(){return 3072;}
void addService(Service service,void(*tick)()){jobs[static_cast<size_t>(service)].tick=tick;}
void poll(){
    started=true;
    for(size_t i=0;i<si;i++){
        auto& j=jobs[i];uint32_t now=clockMs();
        if(!j.tick || !due(now,j.previous,periods[i],j.first))continue;
        j.previous=now;j.first=false;active=static_cast<Service>(i);
        uint32_t begin=clockUs();j.tick();uint32_t elapsed=clockUs()-begin;
        j.stats.runs++;if(elapsed>j.stats.maxUs)j.stats.maxUs=elapsed;
        if(elapsed>budgets[i])j.stats.overruns++;
    }
    active=Service::Count;
}
bool drawingAllowed(){
#ifdef ARDUINO
    if(displayOwner && xTaskGetCurrentTaskHandle()!=displayOwner)return false;
#endif
    return !started || active==Service::Display;
}
bool takeFrame(bool urgent){
    if(!drawingAllowed())return false;
    uint32_t now=clockMs();
    if(!urgent && !due(now,frameAt,kDisplayFrameMs,firstFrame))return false;
    frameAt=now;firstFrame=false;return true;
}
ServiceState serviceState(Service service){return jobs[static_cast<size_t>(service)].stats;}
void report(){
    auto h=usableHeap();printf("# resources usable8=%u largest8=%u profile=%s\n",(unsigned)h.freeBytes,(unsigned)h.largestBlock,meshMode?"mesh":"classic");
    for(size_t i=0;i<mi;i++){auto m=memoryState(static_cast<Memory>(i));if(m.bytes || m.refusals)printf("# memory %s %u/%u refused=%u\n",names[i],(unsigned)m.bytes,(unsigned)limits[i],(unsigned)m.refusals);}
#ifdef ARDUINO
    for(size_t i=0;i<ti;i++)if(tasks[i])printf("# task %s stackFree=%u budget=%u priority=%u\n",policies[i].name,(unsigned)uxTaskGetStackHighWaterMark(static_cast<TaskHandle_t>(tasks[i])),policies[i].stackBytes,policies[i].priority);
#endif
    for(size_t i=0;i<si;i++)if(jobs[i].tick)printf("# service %u runs=%u maxUs=%u overruns=%u\n",(unsigned)i,(unsigned)jobs[i].stats.runs,(unsigned)jobs[i].stats.maxUs,(unsigned)jobs[i].stats.overruns);
}
} }
