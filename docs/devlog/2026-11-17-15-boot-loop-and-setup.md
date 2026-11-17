# 15: Boot-loop recovery, first-boot setup and original-screen monochrome

17 November 2026. S3NS3M31 / CYD-CSI-SENSE by JMSCNC.

## Hardware-confirmed startup failure

The original test CYD was reconnected as COM21. COM17 belonged to a different CYD running Axis Micro BBS, so no firmware was written to COM17 during this resumed session. The intended unit was verified by its ESP32 chip identity before upload. Windows port numbers are not durable device identities.

The failing S3NS3M31 boot log explicitly reported `Stack canary watchpoint triggered (pelct)` during control-node election. Election callbacks load layout/identity from NVS and start mDNS. The old 3,072-byte task allocation was too small for that nested work. Increasing it to 6,144 bytes fixed the reproduced failure. Role/identity changes now print the task's minimum remaining stack in bytes.

The corrected firmware was flashed without erasing NVS. Three repeated boots each reached MASTER and diagnostics without a panic, with 3,088 bytes of minimum election-stack headroom. Runtime free heap was approximately 48 KB in color HUD mode. With no second unit, NO SIGNAL and zero CSI in perimeter mode are expected, not evidence of an empty monitored area.

## Display recovery

The earlier full-screen canvas experiments were removed. Ordinary color and monochrome screens now share the original layout and direct panel renderer. Monochrome converts drawing colors at the panel boundary, and converts HUD/waterfall sprite palettes through small scanline buffers with fixed stipple. There is no additional full-screen canvas. Alert text on bright fills uses black foreground in monochrome.

Serial testing of monochrome after recovery remained stable, with approximately 50 KB free heap and no full-screen allocation. The user subsequently confirmed the new waveform/radio-burst boot looks right and the full HUD returns after switching tabs. Display/alert animations are UI behavior, not motion-classification results.

## First-run and kit controls

- S3NS3M31 / 感美 boot branding, retaining project attribution.
- Guided touch and web setup with defaults, selectable camp/solo mode and color/1-bit style.
- Separate router, phone-hotspot, dashboard/AP and group credentials, with persistent Save controls.
- Bare ESP32 control-center web support and control-center display-style propagation.
- TEST DISPLAYS and TEST ALERTS, logged distinctly from real trip events. External messaging adapters remain unimplemented.
- Explicit NO SIGNAL handling and calibration that waits for actual CSI, preserving collection across brief gaps.
- Joined router mode now requests gateway pings, as hotspot mode already did, so solo CSI acquisition does not depend entirely on unrelated household traffic. A router that does not answer still limits the useful packet stream.

## Validation and limits

All four firmware targets build with the election-stack fix and runtime controller. Host sensing, geometry, perimeter, field, credentials, bitmap and layout regression tests pass; the setup JavaScript test passes. The complexity gate passes. The concurrent five-function refactor from entry 14 was retained and verified rather than overwritten.

Field range, multi-unit sensing, classifier accuracy and external notification delivery have not been established by these bench tests. See FIELD_TEST.md and SENSING_REFERENCE.md for the next acceptance tests and the differences from the two supplied videos.

## Final coordinator and display bench results

The controller centralizes application task/queue/mutex policies, large-buffer ownership, service ordering and drawing access; FreeRTOS and SDK radio tasks retain their existing roles. See [RUNTIME_CONTROLLER.md](../RUNTIME_CONTROLLER.md).

HUD and WAVE now share a guarded 20,004-byte retained allocation. The waterfall expands compact samples to its original size. A fixed four-row RGB tile serves palette conversion and boot/alert transfer. The hardware buffer test passed 100 swaps with intact guards. No full-screen framebuffer was added.

The final router/solo diagnostics reported STILL, live CSI (11,011 received), zero dropped CSI, 19,740 bytes usable 8-bit heap and a 16,372-byte largest usable block. Total heap was 66,380 bytes; these are different memory measures. The display callback peaked at 105,530 microseconds, so the 40 ms frame quota is not a guaranteed frame rate. Service overruns remain visible in `resources`.

The operator's router mode and 1-bit preference were preserved. These bench results do not establish outdoor range or multi-node detection performance.

## Manual recalibration stack fix

A serial `rebaseline` request caused a core-1 panic and restart; automatic calibration after restart completed and reported EMPTY with zero dropped CSI. Inspection found `LinkTracker::reset()` used an 18,160-byte stack temporary inside the 8,192-byte pipeline task. In-place reconstruction preserves the same default initialization and reduces its compiler-reported stack frame to 32 bytes. Host sensing tests pass. This fix was prepared without reflashing the board so the completed empty-area calibration could remain in use; installation requires another empty-area calibration.
