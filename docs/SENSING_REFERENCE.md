# S3NS3M31 sensing references and acceptance criteria

These are the user's behavioral references, not evidence that this firmware already achieves their results:

- [Better Stack: I Turned My Wi-Fi Into a Surveillance System](https://www.youtube.com/watch?v=9Tihk9_jUyo)
- [Espressif: ESP-CSI: Transforming Wi-Fi into a Sensing Platform](https://www.youtube.com/watch?v=JjdpzM6zVJ8)

## What the demonstrations require

The [Wi-Fi Sensing Kit source](https://github.com/andrisgauracs/wifi-sensing-kit) behind the first video uses three ESP32-S3 boards, a router and a local computer. Its signals view displays live CSI, and its room view displays disturbed links. Activity recognition uses a model trained for that setup, with browser camera labels during training. It does not reconstruct a live skeleton from these boards. Moving hardware or changing the environment can require retraining. The reported results belong to that experiment, not this firmware.

The Espressif video shows several distinct configurations. The opening positioning experiment tracks a transmitter attached to a drone using eight receivers. Its advanced phase-sensitive demonstrations also use synchronized hardware. Independent CYDs do not become a synchronized antenna array by joining the same network. [Espressif's solution documentation](https://docs.espressif.com/projects/esp-techpedia/en/latest/esp-friends/solution-introduction/esp-csi/esp-csi-solution.html) describes the common-crystal hardware and ranks the original ESP32 below its newer CSI platforms.

## Current firmware boundary

S3NS3M31 processes real CSI for motion/crossing detection. The HUD's node positions are configured or estimated board layout; its contact marker is an estimate from disturbed links. It is not a measured person coordinate. The classic sensing screens expose local signal features; perimeter transport currently exchanges link scores and health rather than a synchronized raw-CSI stream from every board. A reference-style all-node CSI heatmap and activity trainer would need that additional collection path. No activity classifier, identity recognizer, pose reconstruction or trained model is included. Zone fingerprints name calibrated locations, not object classes.

One CYD alone in perimeter mode has no peer sensing link. Use SOLO WIFI with a configured router for an actual radio path, or add another ESP32 to the camp group. Joined router/hotspot modes request regular gateway pings to provide traffic; passive unjoined sensing depends on packets already present. One board cannot reproduce the first video's multi-link experiment.

## Next hardware acceptance tests

1. Confirm stable boot, tab changes and a complete HUD in color and 1-bit. Normal screens retain the same layout in both styles.
2. Confirm a stable CSI packet stream on WAVE and link health before calibration. Missing packets must show NO SIGNAL, never a successful empty-room result.
3. Calibrate in a quiet scene; record a separate quiet interval to measure false alerts.
4. With two or more nodes, walk each measured link repeatedly and log actual disturbance, detection delay and missed crossings. Reflections can affect several links; a line is not an exact beam boundary.
5. Start at 2-6 m for calibration, then spread out using the link-health meter. Follow the range walk test in FIELD_TEST.md; Wi-Fi connectivity at a distance does not establish sensing coverage there.
6. Only claim room zones, longer reach or more precise tracking after held-out hardware trials support them. Activity recognition would require a separately implemented collection/training/evaluation path and explicit accuracy reporting.

The immediate goal is a stable, truthful instrument with live signals and responsive link visualization. Synthetic animation and TEST events validate displays/outputs; they do not validate detection.
