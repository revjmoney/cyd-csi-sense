# Application resource controller

S3NS3M31 uses `csi::runtime` as the common application resource coordinator. FreeRTOS remains the underlying scheduler. This is an application service layer, not a replacement operating system.

```mermaid
flowchart TD
    C[Runtime controller] --> P[Task stack, priority and core policies]
    P --> R[FreeRTOS radio and sensing workers]
    C --> M[Owned memory budgets and heap admission]
    C --> Q[Fixed queues and mutex ownership]
    C --> L[Main service dispatcher]
    L --> F[Field and pending output work]
    L --> W[Local web service]
    L --> D[Display owner and frame admission]
```

## Contracts

- Application worker tasks start through the controller's task-policy table. Radio/sensing retain their existing FreeRTOS priorities and core assignments. Election receives 6 KB after a hardware stack-canary failure established that 3 KB was insufficient.
- Application queue depths and mutex lifetimes are central. Modules cannot delete a controller-owned mutex.
- Application-owned dynamic buffers request a named budget. Duplicate ownership, oversize requests, disabled mode-specific features, insufficient usable byte-addressable heap and insufficient contiguous space are refused. Optional graphics/HTTP buffers also preserve 4 KB of byte-addressable headroom. Callers handle refusal rather than throwing an allocation exception.
- The main loop dispatches field work, web handling and display work in that order. Input is polled frequently; normal frame admission uses a 40 ms budget. Touch/tab actions can request an immediate redraw. A different FreeRTOS task is not permitted to become the display owner.
- Service deadlines are cooperative: overruns are counted and reported. The controller does not forcibly interrupt a C++ callback. FreeRTOS still preempts low-priority application work for radio and sensing tasks.
- Radio callbacks remain short and feed fixed queues. Driver/SDK tasks and library-internal allocations remain managed by ESP-IDF/Arduino; the controller observes their effect on actual available heap. It does not override the SDK allocator or Wi-Fi scheduler.

## Memory savings and ownership

The zone model is 28,268 bytes. It is inactive in perimeter mode and is loaded in classic sensing only when saved zone data exists or the operator adds a zone. Opening an empty zone page does not allocate the full model. Saved data loads after critical services; allocation preserves UI headroom, and deferred loading retains saved zones.

HUD and WAVE share one retained 20,004-byte packed buffer with a four-byte guard. A waterfall sample already occupied a repeated 5 by 2 block on screen. Storing one copy per sample reduces its backing image to 52 by 98 pixels; fixed-row expansion preserves the original 260 by 196 output. Repeated tab changes no longer need a new large allocation. Packed palette conversion and expansion share a fixed four-row, 2,560-byte RGB transfer tile with the boot/alert renderer.

UI and web services share one presentation snapshot and display morph, because they execute sequentially on the same controller thread. Background map/sensing tasks keep using the locked copy API. This avoids another large HTTP-only map allocation.

The boot interference waveform, radio pulses and bilingual wordmark use existing fixed bitmap and row buffers. Full color adds a changing hue; 1-bit uses white on black. Boot graphics are animation, not measured RF data.

## Diagnostics and tests

Serial at 921600 baud:

- `diagnostics`: sensing state, mode, identity, CSI counts, total heap and usable 8-bit heap.
- `resources`: owned memory usage/refusals, worker stack headroom and service time/overrun counters.
- `uitest` on CYD: 100 HUD/WAVE backing-buffer swaps with a guard check, then redraw the current screen.

A large total heap figure can include memory unsuitable for byte-based graphics, strings and Wi-Fi structures. `usable8` and `largest8` are the relevant admission values.

Host tests cover mode admission, budget and contiguous-block refusal, duplicate ownership, safe release, timer wraparound, service ordering and drawing authority. Animation tests cover phase changes, framebuffer bounds and the final held frame. Hardware boot, memory and display results are recorded separately in the development log; field detection performance is not inferred from these checks.
