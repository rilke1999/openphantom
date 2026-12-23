# sim/ — OpenPhantom test & emulation harness

The *concept* is in [docs/BRINGUP-AND-TESTING.md](../docs/BRINGUP-AND-TESTING.md);
this directory is where it becomes runnable. Three layers, cheapest first:

| Level | Lives in | Runs | Proves | Status |
|---|---|---|---|---|
| 1 — Native Virtual Phantom | [`openphantom/test/`](../openphantom/test/) | our logic natively against a simulated board | kinematics, routing, move-verify, the knight weave | planned |
| 2 — esp32sim ground truth | [`sim/esp32sim/`](esp32sim/) | the **real** stock + OpenPhantom binaries in an ESP32 emulator | motor-driver commands, start-up & calibration order, BLE/app parity — all vs the actual stock binary | **in progress** |
| 3 — On hardware | the bench | the firmware on the real board | sensor mapping, StallGuard, mechanical reality | planned |

The guiding idea throughout: **the stock firmware is the oracle.** OpenPhantom is
correct when, for the same input, it produces the same motor motion and board
state the stock firmware does. Level 2 lets us assert that against the *actual
stock binary*, not just our reading of it.

## Why Level 2 first

We chose to build the esp32sim ground-truth layer first because it answers the
questions that matter most and are hardest to get right by inspection: *do the
TMC2209 drivers get equivalent commands? Is the start-up/calibration sequence the
same? Will the stock iOS app accept our BLE?* See [`esp32sim/`](esp32sim/).
