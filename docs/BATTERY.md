# Battery and charging

How the stock 3.x firmware reads the battery, and what our firmware should do.

**In short:** the stock firmware only watches the battery. It reads it every
5 seconds and reports it over Bluetooth. We found no control of charging, and no
change in movement, motor current or speed, whether charging or nearly empty.

How we know each fact:

| Mark | Meaning |
|---|---|
| **M** | measured on our board (version 2) |
| **E** | seen when running the stock 3.x firmware in the emulator |
| **S** | findings from the stock 3.x firmware, read but not run |
| **P** | in the maker's published source, 0.1.6 |
| **I** | our inference |

The emulator shows what the firmware does with a reading. It cannot show what the
real circuit delivers: we chose the input levels ourselves.

## The signals

All come through the auxiliary multiplexer (address pins GPIO 16, 2, 15). Its
output is GPIO 36 on version 2 and GPIO 4 on version 1. See
[MULTIPLEXERS.md](MULTIPLEXERS.md).

| Address | Meaning | Read as | How sure |
|---|---|---|---|
| 0 | External power present | digital, high = yes | Good. P, E; reads 1 with USB connected (M) |
| 1 | Charging | digital, low = yes | Good. P, E; never compared with a real charge |
| 2 | Charging finished | digital, low = yes | Good. P, and 3.x uses it to learn the "full" count (E); not checked on a board |
| 3 | Battery voltage | analog, 0 to 4095 | Good. P, E; 2676 and 2938 seen (M) |
| 4 | "vsAnalog", probably the charger's system voltage | analog | Weak (I). 2925 when the battery read 2938 (M) |

Address 4 is used once, at power on, to detect a missing battery.

## At power on

1. Average address 3 for 250 ms. This is `RAW VBAT` in the log.
2. Watch address 1 for 250 ms and count its changes (`cambios`).
3. **No battery** if all three are true: external power, more than 10 changes,
   and address 4 above 3499. The board then reports `-1` and stops reading the
   battery until the next start. It still homes and moves. (E)
4. **Learn "full"**: with external power, charging finished, and a count between
   2800 and 3500, that count is stored as `maxBattery`. Otherwise the stored value
   is used, or 3200 if there is none. (E)
5. A count of 4095 is treated as a bad reading. The start value is then 2895, or
   "full" if charging has finished. (E for 2895, S for "full")

## From count to percent (version 2)

Every 5 seconds, also while the motors run (E):

1. Take 15 readings and keep the **lowest**.
2. Smooth: `average = 0.8 * average + 0.2 * lowest`.
3. `percent = (average - 2500) * 100 / (maxBattery - 2500)`, cut to a whole number.
4. Not below 0. **There is no upper limit**: a count of 3900 gave 200 %.
5. The shown value moves by at most 0.5 % per second, so 2 % per reading. The log
   then prints `Battery rate limiter`. The first value is not limited.

| Count | Percent, if full = 3200 |
|---|---|
| 2500 or less | 0 |
| 2676 | 25 |
| 2938 | 62 |
| 3200 | 100 |

**Version 1 estimates instead** (E for the choice, S for the rates). It measures
once at power on, then counts time: 180 counts per hour up while charging, 36 down
at rest, 72 down while moving. "Charging finished" sets it to full. With external
power it first lowers the measured count by 1 %. It stores the estimate about every
50 minutes as `lastBatterySim` and uses it at the next start without external
power. Version 2 neither stores nor uses it.

## Over Bluetooth

Characteristic `7b204548-40c4-11eb-adc1-0242ac120002`, read and notify. Text:
`percent,external power,charging,finished`. (E)

| Text | Situation |
|---|---|
| `-` | read before the first result, about 5 s after power on |
| `62,1,1,0` | 2938, external power, charging |
| `62,0,0,0` | 2938, on battery |
| `100,1,0,1` | charging finished |
| `0,0,0,0` | 2300, on battery |
| `-1` | no battery found |

A notification is sent every 5 seconds, also when nothing changed. The three flags
are not smoothed. "Finished" does not force 100 % on version 2.

## Does it act on the battery?

We ran homing, centring of the pieces and one knight move with different readings
and compared motor commands, currents, magnets and movements:

| Case | Result |
|---|---|
| External power and charging, 2938 | reference |
| On battery, 2938 | same |
| Drops to 2300 just before the pieces are centred | same |
| Power unplugged during the knight move, drops to 2300 | same |
| Plugged in, charged, unplugged, over 58 s | same |
| On battery with 2300 from the start (0 %) | same currents and speed setting, all moves made; another magnet, see below |
| Finished at 3100; no battery | as above |

"Same" allows for one step more or less at the end stop and up to 5 ms.

- **Motion is not refused**, and current and speed stay the same. (E)
- Outside the battery code, only the factory test uses the battery value: it plays
  a different sound and prints a message if no battery was found. (S)
- We found no low battery warning, sound, light or sleep. (S; the runs were short)
- **No pin controls charging, as far as we can see.** No output changes with the
  charging state. The one output whose purpose we do not know is GPIO 4 (GPIO 18
  on version 1). It is set high once at start and then left alone. (E, S) So the
  charger most likely works on its own. (I)

**For comparison runs:** the battery count at power on is also the seed for random
numbers, and the stock firmware picks at random among the magnets that can reach a
piece. Another count can give another magnet and path. Use the same count in every
run you want to compare. (E, S)

## What our firmware does

Points 1, 2, 3, 6 and 7 are built in (`Sensors::readPower()`, `BatteryMeter.h`) and
tested in emulation only. There is no low battery warning yet (point 4).

1. **Read addresses 0 to 3 every 5 seconds** the way version 2 does. Do it in the
   task that scans the squares, never at the same time: both use the same address
   pins. Call `pinMode(pin, INPUT)` before each digital reading, as an analog
   reading takes the pin over.
2. **Use the stock numbers:** 2500 is empty, 3200 is full. We do not learn "full" yet.
3. **Limit the result to 0 to 100**, and report external power, charging and
   finished as separate fields.
4. **Low battery: warn first.** The stock firmware has no limit. One would be
   sensible, but choose the number after a measurement. If used, refuse only *new* moves, and never stop
   halfway with a piece on the magnet.
5. **"External power" does not prove that the motors have power.** It also reads 1
   with only USB connected (M).
6. **Do not try to control charging.** Leave GPIO 4 high, as now.
7. **Version 1:** GPIO 4 cannot be read as analog while Wi-Fi is on. Report the
   percentage as unknown there.

## Open questions

| Question | How to check |
|---|---|
| How many volts is one count? | Compare the battery voltage on a meter with the count, at two charge levels. |
| Are addresses 1 and 2 right on a real board? | Log addresses 0 to 4 through a full charge, then unplug. |
| At which count does the board become unreliable? | Run it on battery and log the count while the motors move. |
| How far does the count drop while moving, or rise while charging? | Same log. Stock does not correct for either on version 2. |
| What is address 4? What does GPIO 4 switch? | See the checks in [MULTIPLEXERS.md](MULTIPLEXERS.md). |
| Does the battery charge from USB alone? | Watch address 1 with only USB connected. |
