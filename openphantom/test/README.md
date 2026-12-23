# openphantom/test/ — native Virtual Phantom harness (Level 1, planned)

## What runs today

- `test/native/run.sh`: chess rules (perft), hand-move detection, routing between
  pieces, Simon, PGN, the store of games under power cuts, the Bluetooth session. On the desktop, no hardware, a few seconds.
- `test/rest_smoke.py`: the REST API of a running firmware. Works against
  `sim/esp32sim/run-openphantom.sh`, which boots the real binary in emulation.

- `sim/esp32sim/`: both firmwares on an emulated board with drivers, carriage,
  magnets, pieces and sensors, see [MOTION-COMPARISON.md](../../docs/MOTION-COMPARISON.md).

Real forces, friction and the power supply still need the board.


Fast, board-free tests that run OpenPhantom's own logic against a simulated board
and diff it against the stock move behaviour — the cheapest way to catch routing
bugs (the knight weaving past pieces, captures to the outer lane, off-centre
drops). See the concept in
[../../docs/BRINGUP-AND-TESTING.md](../../docs/BRINGUP-AND-TESTING.md) and the
harness overview in [../../sim/README.md](../../sim/README.md).

## The seam this needs

Today `MotionCore` talks to `HardwareTMC`, `Sensors` and AccelStepper directly.
To run natively we introduce a thin hardware interface with two backends:

- `Esp32Hardware` — the real pins (current behaviour), used on-device.
- `VirtualPhantom` — a host model: CoreXY gantry (motor steps → carriage x,y),
  magnet (grabs the nearest piece in tolerance), a 10×10 piece map, and frame
  limits for homing.

`MotionCore` is then compiled for PlatformIO's `native` env against
`VirtualPhantom`, and tests drive moves and assert the resulting paths / final
matrix equal the stock model within tolerance.

## Status

Planned. The esp32sim Level-2 ground-truth layer (`sim/esp32sim/`) is being built
first; its captured stock traces become the reference this native harness diffs
against. When this lands:

```sh
cd openphantom
pio test -e native
```

## The API file

`uv run openphantom/test/openapi_check.py` compares `docs/openapi.yaml` with the source code: endpoints, settings, error codes. With an address,
`... http://127.0.0.1:8080`, it also sends every example to a safe-mode build and checks each answer and event against its schema.
