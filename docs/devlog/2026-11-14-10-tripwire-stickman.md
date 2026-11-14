# 2026-11-14 #10: Tripwire stick-figure animation and alert-word transitions

**Tag:** FEATURE

Jason asked for a 1-bit LCD-style animation of a stick figure walking into a tripwire, its shin catching
the taut string, the string moving with the leg, then a stumble; then for every alert word to blink in and
out with transitions (never a hard cut), including English, German (**ALARM!!!**, **ACHTUNG!**,
**EINDRINGLING!**), Spanish (**ALERTA!!!**, **¡INTRUSO!**, **ACTIVO**), **EL WARNO**, and
**DE LA ALARMO NO QUIETO!**.

Everything here is **built, compiles in the four firmware envs, and passes the host tests. None of it has
run on hardware yet.** The GIF / MP4 / frame strip are layout RENDERS, not photos.

## The figure

`src/common/tripwire_anim.*` draws the figure from a small joint-angle keyframe table (walk cycle plus
catch / stumble poses) with line primitives, and the string as a quadratic bezier / polyline. No bitmap
frames are stored. The walk comes in from the left; the right shin hits the wire; the string bows and
vibrates with the shin; the figure stumbles; after the word cycle the string snaps back with a decaying
overshoot and the loop resets.

## Alert words

The cycle is TRIPPED, INTRUDER, ALERT!!! (English), ALARM!!!, ACHTUNG!, EINDRINGLING! (German; the last
wrapped to two lines), ALERTA!!!, ¡INTRUSO!, ACTIVO (Spanish), EL WARNO, and DE LA ALARMO NO QUIETO!
wrapped to two lines so it fits the 160×120 1-bit buffer. The inverted exclamation in ¡INTRUSO! is a new
U+00A1 glyph in the 5x7 ext table; `fbText` / `textW` decode UTF-8 to find it. Each word blinks in and
blinks out with a varied transition from the existing set plus two new ones (wipe, iris). The switch
between the stick figure and the first word, and from the last word back to the snapping string, also uses
a transition. `fbTransDur` compresses the native CRT / blinds / pixel / glitch / wipe / iris timings so the
word blinks stay snappy.

## Where it plays

A follower CYD plays the sequence when a tripwire trips, with the JMSCNC / NODE header drawn on top so it
doesn't squash during transitions. The display-on/off switch still blanks the panel. The master's 1-bit
retro theme plays the same sequence when a contact is flagged, then CRTs back to the map. The display stays
in motion the whole time (walk cycle, vibrating string, transitions, scanline crawl).

The animation is compiled only into the CYD firmwares (`cyd`, `cyd-node`); bare `helper` / `node` builds
leave it out.

Renders: `docs/media/tripwire-stickman-render.gif`, the upscaled
`docs/media/tripwire-stickman-render.mp4`, a still, and a frame strip. Produced by `tools/render_tripwire.py`
from the same C++ code the firmware draws (not a second implementation).
