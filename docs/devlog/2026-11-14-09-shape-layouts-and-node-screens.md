# 2026-11-14 #09: Shape layouts, node numbers, and 1-bit screens

**Tag:** FEATURE

Jason asked for different shapes on the cluster tripwire map (triangle, circle, octagon, square), with each
ESP assignable to a position or auto-arranged once enough nodes are up; then for stable node numbers, a
first-boot master with failover, CYD perimeter nodes with a 1-bit always-moving screen, a display on/off
switch, and a colour / 1-bit theme on the master.

Everything here is **built, compiles in the four firmware envs, and passes the host tests (including
auto-arrange ordering and master election). None of it has run on hardware yet.**

## Shapes

`src/common/perimeter.*` now has layout presets. The shape sets slot positions and the expected tripwire
pairs (edges plus diagonals or chords). Auto-arrange uses nearest-neighbour order on the pairwise RSSI
matrix, falling back to MAC / id order. Manual slot and freeform placements override it and are saved in
NVS. Too few nodes: the HUD says `waiting for nodes x/N` and still draws a partial layout. Auto positions
are labelled approximate. There is still no range or bearing.

## Numbers and master

Each unit persists a node number and a join sequence. The first to boot is node 1 and the master
(lowest join time, MAC tie-break). If the master disappears the rest elect a new one the same way; the
original reclaims the role if it returns. The master is the map sink; only a master CYD advertises
`cyd-csi.local`.

## 1-bit screens

A follower CYD (`env:cyd-node`, or `cyd` in PERIMETER that is not master) shows a 1-bit phosphor screen:
node number, links, neighbours, signal bars, uptime, and a walking-bug mascot. It is never static. A
tripped tripwire flashes TRIPPED / INTRUDER / ALERT!!! with CRT / blinds / pixel / glitch transitions
adapted from LFD3K-SM (same author, GPL-3.0-or-later). The master can turn those displays off or on over
ESP-NOW, including per-node, and can switch its own HUD between the existing colour theme and a matching
1-bit retro theme (CRT transition, saved in NVS).

The 5x7 font, drawing primitives and transitions come from LFD3K-SM; the scanline / phosphor look follows
Axis Micro BBS. Both are credited in NOTICE.md and the file headers.
