// SPDX-License-Identifier: GPL-3.0-or-later
// S3NS3M31 / CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <new>
namespace csi { namespace runtime {
enum class Memory : uint8_t { Graphics, Zones, ClassicLinks, MeshLinks, MeshMap, MeshMorph,
    EventLog, Replay, ReplayGeom, ReplayPending, SerialEvents, WebEvents, WebReplay,
    WebReplayGeom, WebCells, Tunes, Breathing, Count };
enum class Task : uint8_t { HelperCsi, HelperTx, Output, MeshCsi, Beacon, Relay, Sink,
    Election, Map, Snapshot, Pipeline, Config, Hunt, Count };
enum class Queue : uint8_t { HelperCsi, ClassicCsi, MeshCsi, Relay, Sink, Count };
enum class Mutex : uint8_t { Zones, Field, Map, Count };
constexpr uint32_t kDisplayFrameMs=40;
enum class Service : uint8_t { Field, Web, Display, Count };
struct TaskPolicy { const char* name; uint16_t stackBytes; uint8_t priority, core; };
struct Heap { size_t freeBytes, largestBlock; };
struct MemoryState { size_t bytes; uint32_t refusals; };
struct ServiceState { uint32_t runs, overruns, maxUs; };
const TaskPolicy& taskPolicy(Task task);
size_t memoryLimit(Memory owner);
bool canAllocate(Memory owner,size_t bytes,Heap heap);
bool due(uint32_t now,uint32_t previous,uint32_t period,bool first);
void configure(bool mesh,bool display);
void* allocate(Memory owner,size_t bytes);
void release(Memory owner,void* ptr);
MemoryState memoryState(Memory owner);
Heap usableHeap();
bool taskRunning(Task task);
bool startTask(Task task,void (*entry)(void*),void* arg=nullptr);
void* createQueue(Queue queue,size_t itemBytes);
void* createMutex(Mutex mutex);
uint16_t pingStackBytes();
void addService(Service service,void (*tick)());
void poll();
bool drawingAllowed();
bool takeFrame(bool urgent=false);
ServiceState serviceState(Service service);
void report();
template<class T> T* make(Memory owner){
    void* p=allocate(owner,sizeof(T));return p?new(p) T():nullptr;
}
template<class T> T* makeArray(Memory owner,size_t count){
    if(!count || count>SIZE_MAX/sizeof(T))return nullptr;
    auto* p=static_cast<T*>(allocate(owner,sizeof(T)*count));
    if(p)for(size_t i=0;i<count;i++)new(p+i) T();
    return p;
}
} }
