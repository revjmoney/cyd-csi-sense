# 2026-11-14 · Running fake rooms through the real code found three bugs

**Tag: DEEPDIVE**

All plots in this entry are **simulated**. `test/host/sim_log.cpp` runs the real `src/common` pipeline on
made-up CSI packets and prints the same serial lines the CYD does, and `tools/csi_tool.py` plots them. That
tests the code paths. It says nothing about how a real room behaves.

The script: 30 s calibration in an empty room, then walk in (40 s), sit on the "couch" (55–95 s), walk
(95–105 s), sit at the "desk" (105–145 s) and leave (145 s). The person breathes at 16.2/min while sitting.
Every packet gets a fresh random PLL phase, timing slope and noise.

![simulated timeline](../media/sim-presence-timeline.png)

What came out after the fixes below (from `S` lines, 1 Hz):

- CALIBRATING to 30 s, then EMPTY, MOVING at 41 s, STILL at 59 s, MOVING at 96 s, STILL at 109 s,
  MOVING at 146 s (the step of leaving), STILL at 149 s, and EMPTY at 157 s
- breathing first reported at 84 s, at **16.2/min**, against 16.2 in the simulation
- offline zone check (`csi_tool.py train`): 78 one-second windows, couch vs desk, 100 % leave-one-out for both
  kNN and nearest centroid. That's on simulated, time-correlated windows, so it's optimistic by design.

## Bug 1: a phase spike at DC

![phase cancel](../media/sim-phase-cancel.png)

The de-sloped phase-difference curve had a spike in the middle that changed from packet to packet. The cause:
the difference from subcarrier -1 to +1 jumps over the removed DC carrier, so it holds **two** steps of
timing slope while everything else holds one. That pair is now left out of the slope estimate and
de-rotated by the slope squared. Afterwards all 25 packets in the plot sit on one curve. In the unit test the
worst phase-difference error dropped from 0.0201 rad to 0.0142 rad.

## Bug 2: early breathing rates were nonsense

The first estimates after sitting down came out at 8.2/min and then crept up to 16. The FFT window is 25.6 s,
and it still held the walk-in. The gate was "no movement for 15 s"; it is now "no movement for the whole
window". The first number now appears later, but it's right.

## Bug 3: an empty room "breathing"

After the simulated person left, the room went EMPTY and then came back STILL at 8.2/min. The step of leaving,
sitting inside the FFT window, looked like a slow wave. Breathing may now keep an already-STILL room present,
but it can never wake an EMPTY room by itself.

## Also changed

The still detector compared all 26 dims as an RMS. A body that moves 3 bands by a lot got diluted by 23
quiet ones (2.9 against a threshold of 3 in the unit test). It now uses the RMS of the 6 largest z-scores.

![breathing spectrum](../media/sim-breathing-spectrum.png)
