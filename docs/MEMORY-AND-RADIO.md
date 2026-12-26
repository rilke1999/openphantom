# Bluetooth, WiFi, web server and chess engine on one classic ESP32

Independent audit, 23 December 2026. Source state examined: working copy of 17:01 that day (real engine "Simon 0.2.1" included).
Board: ESP32-D0WDQ6 rev 1.0, 4 MB flash, no PSRAM. Software: Arduino-ESP32 2.0.17 (ESP-IDF 4.4.7), NimBLE-Arduino 1.4.3, ESPAsyncWebServer 3.12.1, AsyncTCP 3.6.1.

> **Done since this audit:** the motor load is watched from the start, and nothing moves
> without it (10.3); a move also stops when the load readings stop; settings are written to
> flash only at rest (10.2); fewer WiFi buffers, smaller stack and queues, limits for request
> size and largest block (step 1, with 4 static receive buffers and limits of 12 instead of 8).
> In emulation six clients without pause now leave 32 KB instead of 17 KB.
>
> **On the real board** it was less good than emulated. Four clients without pause, 12 s each,
> before the last change: only the page 6.8 KB left, only `/config` 33 KB, only `/status` 35 KB.
> The page was the reason: each browser cost 9 KB of copies and up to 20 KB in all. It is now
> sent straight from program memory. Measured on the real board with version 0.4.1: one browser at a time never took it below 28 KB,
> three loading the page in the same moment left 9.6 KB, and all of it came back afterwards. Each connection
> had filled its send window. Since 0.4.2 only two packets of the page are under way for each browser: in emulation four page requests at once
> leave 50 KB instead of 23 KB. On the real board the same requests that had left 9.6 KB now leave 26.7 KB.
> Version 0.5.0 needs about 1 KB more (emulator). On the real board the same requests left 18.6 KB once, with 12 of them at the same moment; it depends on how they overlap.
> During a whole game at level 19 it was once 15.4 KB, while every look after a move saw 46 KB or more. Since 0.5.1 `low_point` in `GET /status` says when the lowest moment was and what the board was doing.
> Version 0.6.0 on the real board: 12.8 KB once, 99 s after a restart in the middle of a game, idle, with two viewers and three requests at once. A few minutes later 46 KB were free again. The goal of 20 KB is not reached for such moments.
> Since version 0.7.0 an answer in JSON goes from a buffer of its own size straight into the network's queue. The library kept another 2.9 KB for each one, however short.
> In emulation one `GET /status` takes 3.5 KB instead of 7, and six different requests at once leave 41 KB instead of 32 KB. On the real board the lowest value after the start,
> homing and centring was 35.9 KB (0.6.0: 20.9 KB). Four browsers that load the page in the same moment still bring it down to 19.7 KB.
>
> The new flash layout (step 2) is in use. **Decided:** two modes, and Bluetooth mode runs
> without Simon, because the original app brings its own opponents; that frees another 64 KB.
> **Open:** Bluetooth itself, the switch between the modes, and the
> step pulses from a timer (10.1).

How to read the numbers:

- **[doc]** published by Espressif or by the library's authors
- **[src]** read from source code of the version we use
- **[meas]** measured on the real board (figures supplied by the project)
- **[emu]** measured for this audit: our unmodified firmware plus probes, run in the esp32sim emulator with the real WiFi library
- **[est]** my own estimate or conclusion

1 KB = 1024 bytes.

## 1. Verdict

1. **The engine does not have to go.** Bluetooth and WiFi should not run at the same time.
2. **Everything at once with the 64 KB engine block does not work.** After every saving I could apply with the present libraries, about 15-18 KB would stay free on the real board [est]. In the emulator (21 KB free) the web server answered "busy" to every single request, because our own limit is 28 KB.
3. **Everything at once with a 40 KB engine block is possible but fragile:** 39-42 KB free at rest, but only 8-11 KB at the worst moment with four to six parallel requests [emu]. I would not ship it.
4. **Best design: one firmware, two operating modes, chosen at start.** WiFi mode (page, REST, engine) or Bluetooth mode (phone app, engine). Changing mode restarts the board. With the tuning below, WiFi mode is as good as or better than today even though Bluetooth is built in, and Bluetooth mode has more than 80 KB free.
5. **Dropping the second program slot and OTA gives flash and not one byte of RAM.** RAM is the reason for the past failures. But flash is about to become a second problem: with Bluetooth linked, the firmware fills **98-99 %** of its slot.
6. The better answer to the flash problem is **two larger slots (1920 KB each) and a small file system**. This keeps OTA possible.

## 2. RAM budget

### 2.1 What Bluetooth LE costs

| Part | Size | Basis |
|---|---:|---|
| Memory areas reserved for the controller, all Bluetooth | 37.5 KB | [src] `esp_bt.h`, `bt.c` |
| of which returned when Classic Bluetooth is released | -15.1 KB (14.6 observed) | [src], [emu] |
| **Reserved, LE only** | **22.4 KB** | [src] |
| Static data of controller and NimBLE in our build | 8.4-9.3 KB | build |
| Controller heap, `init` + `enable`, 1 connection | 16.4 KB | [emu] |
| the same with the default 3 connections | 18.4 KB | [emu] |
| NimBLE host, one service, advertising | about 18-22 KB | [emu]; the emulator's replacement controller is included, so this is an upper value |
| **Total, one LE server** | **about 65-72 KB** | sum |
| Each further connection | at least 1 KB | [doc] Kconfig |

Cross-check: Espressif's FAQ gives 40 KB for the controller in LE-only mode [doc]. My controller parts (22.4 + about 2 + 16-18) give 41-43 KB.

Bluedroid instead of NimBLE: Espressif's FAQ gives 46 KB (23 static + 23 heap) for the host of a GATT server alone, plus 5 KB for pairing [doc, older IDF]. That is roughly 15-20 KB more than NimBLE here [est]. Espressif recommends NimBLE for LE-only use [doc].

**Merely linking Bluetooth reserves the memory.** The Arduino core gives the Bluetooth memory back at start only if `btInUse()` returns false [src: `esp32-hal-misc.c`]. On this chip the version in `esp32-hal-bt.c` always returns true, and NimBLE-Arduino deliberately pulls that file in [src]. So a build that contains Bluetooth loses this memory in *every* mode unless we release it ourselves with `esp_bt_controller_mem_release(ESP_BT_MODE_BTDM)`. The NimBLE-Arduino author recommends exactly this for a "WiFi or Bluetooth" device, and a user confirmed it got back about 40 KB ([issue 209](https://github.com/h2zero/NimBLE-Arduino/issues/209)). The release lasts until the next restart. This is why switching modes needs a restart.

### 2.2 Where the memory goes today

| Moment | Free, emulator | Free, real board |
|---|---:|---:|
| Before the engine | 230.3 KB | about 231 KB |
| After the 64 KB engine block | 166.3 KB | |
| After WiFi start | 117.6 KB | |
| After web server and task stacks | 79.5 KB | about 81 KB |
| Connected to the router | 72.2 KB | 67-69 KB |

The emulator agrees well up to the start of the network. Once connected, it is 3-5 KB too optimistic. I subtract 5-8 KB below to be careful.

WiFi takes about 49 KB and the web server about 22 KB, **16 KB of which is a single stack** (AsyncTCP's default).

### 2.3 The candidates

"Lowest" is the lowest free memory while several clients fetched the page and the API without pause. "Tuned" means the settings in section 9.

| Variant | Engine block | Free, connected [emu] | Lowest, 2 clients | Lowest, 6 clients | Expected on the board, idle [est] |
|---|---:|---:|---:|---:|---:|
| Today, no Bluetooth | 64 KB | 72 KB | 42 KB | 17 KB | 67-69 KB [meas] |
| **WiFi mode**, Bluetooth linked but released, tuned | 64 KB | **79 KB** | **48 KB** | **29 KB** | 71-74 KB |
| **Bluetooth mode**, no WiFi | 64 KB | **83 KB** | - | - | 80-88 KB |
| Everything at once, tuned | 64 KB | 21 KB | page never served | page never served | 15-18 KB |
| Everything at once, tuned | 40 KB | 45 KB | 19 KB | 8 KB | 39-42 KB |
| Everything at once, untuned (earlier build) | 64 KB | 3 KB | - | - | about 0 |

With 12 clients, today's build fell to 4.5 KB; the tuned WiFi build kept 32 KB [emu, build of the same afternoon with the 20 KB limit].

Limits of this measurement: the emulator has no radio losses. On a real radio, packets wait longer for confirmation and occupy more memory. For "everything at once" I corrected for the real controller heap and the Classic release, which the emulator's replacement controller does not reproduce.

### 2.4 Largest single block

Total free memory is not enough to look at. With Bluetooth linked, the largest block falls from about 72 KB to 46 KB, because the Bluetooth areas split the memory. A 64 KB block can therefore only be reserved **early**, before WiFi and Bluetooth start. Allocating it "when a game begins" would often fail.

## 3. WiFi and TCP/IP settings (question 2)

### What the options do

| Option | Our value | Effect |
|---|---|---|
| Static receive buffers | 4 (Arduino default) | about 1.6 KB each, permanent |
| Dynamic receive / send buffers | 32 / 32 | **upper limits**; cost nothing at rest, but allow very high peaks |
| "Cache" send buffers | 4; 16 with `useStaticBuffers(true)` | about 1.7 KB each, permanent |
| AMPDU block-ack window | 6 | should not exceed twice the static receive buffers [doc] |
| TCP window and send buffer | 5760 bytes each per connection | fixed in the precompiled library |

- `WiFi.useStaticBuffers(true)` is the wrong tool. I reproduced the 43 KB loss exactly (43,224 bytes) [emu]. Most of it is the 16 cache send buffers and 8 + 8 static buffers, not better protection.
- Espressif's documented "minimum" profile (4 static receive, 8 dynamic receive, 8 dynamic send, no block-ack window) leaves about 40 KB more memory than the default profile and still reaches more than 20 Mbit/s [doc]. Our page is 8 KB. We need no throughput.
- Moving WiFi or TCP/IP code out of fast memory is already done in the Arduino build [src]. There is nothing left to gain.

### What can be changed without leaving Arduino

`esp_wifi_init()` receives its buffer counts at run time. The linker option `-Wl,--wrap=esp_wifi_init` lets a ten-line function change them, **with the precompiled libraries**. I built and ran this; it works [emu]. The set in section 9 gives about 9 KB more at rest and, more important, far lower peaks.

Not changeable this way: TCP window, number of sockets, IPv6 (up to 7 KB RAM and 39 KB flash [doc]), Bluetooth "LE only" controller mode, log text inside the libraries.

### Ways to change the rest

| Way | Gain | Effort and risk |
|---|---|---|
| Wrap `esp_wifi_init` | most of it | very small; recommended |
| Arduino as an IDF component (IDF 4.4) | all options; perhaps 10-15 KB RAM and 40-80 KB flash more [est] | medium: build changes, long builds. Second step if needed |
| `esp32-arduino-lib-builder` | same | must maintain our own library set |
| pioarduino with own sdkconfig (Arduino 3 or newer) | same, newer WiFi/Bluetooth code | large: changed APIs for timers and Bluetooth, bigger programs |
| Pure IDF | full control | rewrite |

**Is IDF 5 worth it now? No.** It adds no RAM to the chip, and the programs tend to grow. PlatformIO's official platform 6.x stays on Arduino 2.0.17; newer versions come from the separate pioarduino project, whose stable channel has already moved on to Arduino 4 / IDF 6. Consider it later for maintenance reasons, not as a cure for memory.

## 4. Bluetooth and WiFi on one radio (question 3)

- There is one 2.4 GHz radio. Both sides take turns. Espressif documents a fixed 50/50 split when a WiFi station and an LE connection are both connected [doc, IDF 5.x guide; the 4.4 documentation has no such chapter].
- Station mode plus LE advertising or connection is rated stable. **Our own access point plus LE is rated "supported, but unstable"** [doc]. Setup over the access point should never run with Bluetooth active.
- WiFi modem sleep must stay on when Bluetooth is active; it cannot be fully disabled in that case [doc]. Expect 100-300 ms response time for the page [est].
- Continuous scanning is what usually ruins WiFi (see Tasmota and ESPHome below). Our board is a peripheral. It only advertises and never needs to scan.
- For the phone app use the values Apple publishes: advertise every 20 ms for the first 30 s, then for example every 152.5 ms; connection interval at least 15 ms in steps of 15 ms; supervision timeout 2-6 s [doc].
- Espressif suggests running the WiFi and Bluetooth stacks on different cores [doc]. We cannot follow this: core 1 makes the motor steps. This is one more argument for separate modes.

## 5. Web server (question 4)

**Stay with ESPAsyncWebServer, but limit it.** Espressif's `esp_http_server` is included in the precompiled libraries and is leaner by design: 4 KB stack, one request at a time, at most 7 connections, optional closing of the oldest one [src]. ESPHome uses it that way. Changing to it is a rewrite of the REST layer, login and event stream. Setting limits brings most of the benefit.

| Setting | Default | Recommended | Why |
|---|---|---|---|
| `CONFIG_ASYNC_TCP_STACK_SIZE` | 16384 | 8192, then measure | saves 8 KB. WLED uses 8192; AsyncTCP's own README shows 4096 |
| `CONFIG_ASYNC_TCP_QUEUE_SIZE` | 64 | 32 | fewer events waiting |
| `WS_MAX_QUEUED_MESSAGES` | 32 | 8 | a sleeping phone must not collect 32 messages |
| WebSocket clients | 8 (`cleanupClients()`) | `cleanupClients(3)` | |
| `closeWhenFull` for WebSocket clients | off | leave off, but send complete state after a gap | messages are dropped silently |
| JSON body limit | 16384 bytes | `setMaxContentLength(2048)` | one POST may claim 16 KB today |
| Requests in progress | no limit | 4, further ones get 503 | see WLED |
| Low-memory test | total free memory | total **and largest block** | total may be fine while no buffer fits |

Each response may use a 2,872-byte buffer [src], plus up to 5,760 bytes of unsent TCP data per connection. About 10-15 KB per page request is a fair figure, and it agrees with the comment in our code.

**Best example: WLED.** Its version of the server checks memory **when the connection is accepted**, before a request object exists. It drops the client below 8 KB, answers 503 or queues below 12 KB, and limits the number of queued requests [src]. Our check runs only after the request has been read, and only for GET.

## 6. Giving up the second slot and OTA (question 5)

### Facts first

- **There is no OTA code in our firmware today.** It is only planned (specification, section 11). Dropping it removes nothing that exists.
- Slot 2 is not useless at present: `tools/flash.sh` writes only slot 1, so the original firmware can still be there.
- The file system partition (1408 KB) is unused by us. The page is built into the program.

### Flash used

| Build | Program | Share of the 1280 KB slot | Left |
|---|---:|---:|---:|
| Today | 1,059,281 B | 80.8 % | 246 KB |
| plus NimBLE, default options | 1,294,361 B | **98.8 %** | **16 KB** |
| plus NimBLE, reduced options, tuned | 1,283,305 B | **97.9 %** | **27 KB** |

The Bluetooth build contains only a small test service, not the full protocol of the phone app. That could take 10-30 KB [est]. **It may not fit in the present slot.**

### What dropping it does and does not do

| | Gain |
|---|---|
| RAM | **none.** Program code runs from flash through a fixed cache. Partitions only divide flash |
| Flash | up to 3 MB for one program |
| Lost | wireless update; automatic fall-back if a new version fails; room for the original firmware beside ours |

### Alternatives

| Layout | Program space | OTA | Remarks |
|---|---:|---|---|
| Present | 2 x 1280 KB | possible | matches the original layout; too tight with Bluetooth |
| **Two big slots, 128 KB file system** (Arduino's `min_spiffs`) | 2 x 1920 KB | possible | **recommended.** OpenMQTTGateway uses it for its Bluetooth builds |
| Small rescue program + one big slot | 832 KB + 2880 KB | in two steps | Tasmota "Safeboot". Works well, but is a second program to maintain |
| One slot (`huge_app`) | 3 MB | no | simplest; USB only |

### Going back to the original firmware

- A new partition table has to be written over USB once. It cannot be changed safely over the air.
- The original firmware in slot 2 is overwritten or no longer found, since slot 2 moves. **Make and check a full 4 MB backup first.** Restoring that backup over USB brings back everything, whatever layout is in use.
- The settings area (NVS) can stay at the same address in all layouts.
- The phone app updates the *original* firmware over Bluetooth. In our Bluetooth mode that function must accept nothing, as the specification already says. With only one slot there is no target for it at all. No layout brings the app's update flow to our firmware.

### Can other memory help?

- **Moving code from fast memory (IRAM) to flash frees no normal RAM on this chip.** Espressif's advice to do so explicitly excludes the ESP32 [doc].
- But **unused IRAM can hold the engine's hash table.** About 46 KB is free without Bluetooth and 13 KB with it [emu]. It may only be read and written in whole 32-bit words [doc]. The engine's table entry is 8 bytes, but `score` and `move` are 16-bit fields (`simon_internal.h`, `slot_t`), and the table is cleared with `memset`. A small change is needed: pack the two into one word, clear by word, and pass a second memory block at start. WLED already uses this kind of memory for pixel data.
- Of the 64 KB engine block, about 29.2 KB is fixed and **34.8 KB is hash table (4,456 entries)**. With the table in IRAM, the engine needs only about 30 KB of normal RAM. That would free about 34 KB.
- RTC memory: the fast part (8 KB) is reachable only from core 0, the slow part is 8 KB and slow. Not worthwhile.
- Single-core mode would make IRAM byte-addressable, but at a high cost per access and with the motor on the same core as the radio. Not an option.

## 7. Comparison of architectures (question 6)

| Rank | Design | RAM | Judgement |
|---|---|---|---|
| **1** | **Mode chosen at start (WiFi or Bluetooth), restart to change** | 71-88 KB free | robust, keeps the 64 KB engine, avoids all radio sharing |
| 2 | 1 plus hash table in IRAM | about 30 KB more in WiFi mode | good second step; larger table possible |
| 3 | Engine calculates in the browser | frees 64 KB in WiFi mode | useful extra for strong play. Does not serve the phone app or play without a browser |
| 4 | Everything at once, 34-40 KB engine block | 8-19 KB at the worst moment | only after steps 1 and 2, as an experiment |
| 5 | Bluetooth only while no WiFi client is connected | no better than 4 | the reserved memory cannot be moved back and forth without a restart; fragments memory |
| 6 | Engine block only during a game | - | the 64 KB block is often no longer available later (section 2.4). Reserving it at start **only if the engine is enabled** is fine |
| 7 | Everything at once, 64 KB engine | 15-18 KB | not feasible |
| 8 | Drop the engine | +64 KB | not necessary |

A variant of 1 is two separate programs, WiFi in slot 1 and Bluetooth in slot 2. It solves the flash problem without a new layout, but gives up OTA and the original firmware in slot 2, and there are two builds to maintain. Second choice.

**How a user changes mode.** On the page, by a command, or with pawns on the middle squares when switching on ([BLUETOOTH.md](BLUETOOTH.md)). If no phone connects in Bluetooth mode for a long time, do *not* switch by itself; that would be confusing.

## 8. What comparable projects do (question 7)

| Project | Practice |
|---|---|
| **ESPHome** | Web page and Bluetooth proxy can be combined, but the documentation advises disabling the web server when memory runs short, prefers ESP-IDF over Arduino because it uses less memory, and recommends no more than 5 connections (default 3). It also suggests wired Ethernet to relieve the radio. It warns that the Bluetooth stack needs a lot of RAM |
| **Tasmota32** | Bluetooth is a separate build and is off until enabled. The documentation says that it slows WiFi and the web page. Cost given in the source comments: about 292 KB flash and 9 KB static RAM, close to my build (230 KB, 9 KB). Rescue-program flash layout |
| **WLED** | No Bluetooth in the standard build. Strict memory limits at the door of the web server; 8 KB AsyncTCP stack; pixel data in 32-bit memory; its 4 MB layouts include two slots with 1.8 MB each |
| **OpenMQTTGateway** | Separate builds per function. Bluetooth builds for the ESP32 use the `min_spiffs` layout. The web page is switched off in some builds |

None of them runs Bluetooth, a web server and a 64 KB block of its own on a board without PSRAM. The common patterns are separate builds or modes, NimBLE, hard limits and larger program slots.

A warning from the field (secondary evidence): several developers reported restarts when ESPAsyncWebServer served parallel requests during Bluetooth *scanning* ([NimBLE-Arduino issue 167](https://github.com/h2zero/NimBLE-Arduino/issues/167)). The cause was not established.

## 9. Recommendation, step by step

**Step 1: make today's firmware robust (no Bluetooth yet)**

1. Build flags: `-DCONFIG_ASYNC_TCP_STACK_SIZE=8192`, `-DCONFIG_ASYNC_TCP_QUEUE_SIZE=32`, `-DWS_MAX_QUEUED_MESSAGES=8`, `-Wl,--wrap=esp_wifi_init`, and `-DCORE_DEBUG_LEVEL=1` for releases.
2. Add the wrapper (these are the values I tested):

   ```cpp
   #include <esp_wifi.h>
   extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t*);
   extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t* c) {
       wifi_init_config_t k = *c;
       k.static_rx_buf_num  = 3;   // about 1.6 KB each
       k.dynamic_rx_buf_num = 8;   // upper limits, were 32
       k.dynamic_tx_buf_num = 8;
       k.rx_ba_win          = 4;
       k.mgmt_sbuf_num      = 6;
       k.cache_tx_buf_num   = 1;
       k.csi_enable         = 0;
       return __real_esp_wifi_init(&k);
   }
   ```

   If WiFi becomes unreliable on the board, first go back to `static_rx_buf_num = 4` and `cache_tx_buf_num = 4`.
3. Web server: limits from section 5, and check the largest block too.
4. Correct the faults in section 10.

**Step 2: new flash layout.** Full backup first. Then two slots of 1920 KB:

```
nvs,      data, nvs,      0x9000,   0x5000
otadata,  data, ota,      0xE000,   0x2000
app0,     app,  ota_0,    0x10000,  0x1E0000
app1,     app,  ota_1,    0x1F0000, 0x1E0000
spiffs,   data, spiffs,   0x3D0000, 0x20000
coredump, data, coredump, 0x3F0000, 0x10000
```

Do this before other people use the firmware. Afterwards every user would need the USB cable.

**Step 3: operating modes**

1. Read the mode from NVS as the first thing in `setup()`.
2. WiFi mode: call `esp_bt_controller_mem_release(ESP_BT_MODE_BTDM)` before anything large is allocated. Then engine, WiFi, web server.
3. Bluetooth mode: release only `ESP_BT_MODE_CLASSIC_BT`, reserve the engine block, start NimBLE. Do not start WiFi, web server or DNS.
4. NimBLE options: central and observer roles disabled, 1 connection, 1 bond, log level 0.
5. No bonding data may be written to NVS while the motors run (section 10, point 2).

**Step 4 (optional): hash table in IRAM.** Only then try both radios at once.

**Step 5 (optional): stronger engine in the browser** as an additional choice on the page.

## 10. Where the present code and documents are wrong

Line numbers refer to the state of 17:01.

1. **The motor steps do not come from a timer interrupt.** `MotionCore.cpp:174-192` is a waiting loop in a normal task: it asks for the time (`line_.tick(micros())`, line 183) and sets the pins with `digitalWrite`. For up to 60 s (line 190) nothing of lower priority runs on core 1: not the game task, not `loop()` with network supervision, DNS and `ws_.cleanupClients()`.
   *Are both cores used? Yes. Core 0 has WiFi, web server and motor load reading; core 1 has motion, game and engine. But during a movement core 1 is fully occupied by waiting.* A hardware timer or the RMT unit would free it.
2. **Saving a setting during a movement stops the motor pulses.** While flash is written or erased, both cores stop running code from flash [doc]. The step loop is in flash. `RestAdapter.cpp:247` (configuration), `:271-273` (engine), `GameController.cpp:237` (engine settings) and `RestAdapter.cpp:298` (password) write without checking for a movement. Only WiFi (`:287`) and reset (`:305`) check. An erase can take tens of milliseconds; the motor may then lose steps. Collect changes and write them at rest.
3. **Missing memory can silently disable collision detection.** `HardwareTMC.cpp:83-86` creates the monitoring task at the *first movement* and ignores the result. If it fails, the motors run without stall detection, also when homing. Create it at start, check it, and refuse to move without it. The tasks in `MotionCore.cpp:40` and `GameController.cpp:61` are not checked either.
4. **The low-memory check has gaps.** `RestAdapter.cpp:78`: only GET, only total free memory, only after the request was read. Stop commands should always pass, but large POSTs should not.
5. **The engine block is always reserved,** even with the engine switched off (`GameController.cpp:31-39`).
6. **`HEAP_RESERVE` = 100 KB** (`GameController.cpp:18`) does not allow for Bluetooth. If Bluetooth is started after it in WiFi mode, the network runs out of memory.
7. **The engine's minimum is no longer 30 KB.** `simon_arena_min()` in the current build is 33,983 bytes. A 32 KB block is refused with `no_memory` (tested).
8. **`docs/ENGINE-API.md:17, 25-26`** promises about 365 KB of free flash and up to 256 KB for the engine. Today 246 KB is free, with Bluetooth 16-27 KB. Line 52 still speaks of 128 KB of RAM.
9. **`docs/OpenPhantom-Spec.md`**: section 1 lists an engine on the board as a non-goal, which contradicts the present aim. Section 10 says that everything "fits comfortably" in 4 MB; with Bluetooth in the present layout this is not true.
10. **`platformio.ini`** says NimBLE is "only pulled in" for the Bluetooth build. There is no such separate build. Harmless today because nothing uses it.

## 11. Tests on the real board

| # | Test | Passed if |
|---|---|---|
| 1 | Step 1 only. 2, 4 and 6 parallel clients for 10 minutes; log free, lowest and largest block | lowest above 25 KB, largest block above 15 KB, no restart |
| 2 | The same at the edge of WiFi range | the same. This is the test the emulator cannot replace |
| 3 | AsyncTCP stack: `uxTaskGetStackHighWaterMark` after login, page, all API calls, WebSocket | at least 2 KB unused |
| 4 | Bluetooth linked, WiFi mode with release: free memory before the engine | about 220 KB or more. If about 185 KB, the release failed |
| 5 | Bluetooth mode, phone connected, engine thinking, motors moving | lowest above 40 KB, no lost connection in 30 minutes |
| 6 | Save settings during a long movement; watch the step pin with a logic analyser | shows the gap described in 10.2; gone after the correction |
| 7 | Occupy memory on purpose, then home | the board refuses to move instead of running without detection |
| 8 | Restore the full backup on the new layout | original firmware and phone app work |
| 9 | Only out of interest: everything at once, 40 KB block, test 1 | I expect it to fail |

## 12. Uncertainties

- Free memory with the real Bluetooth controller running next to WiFi was calculated, not measured on hardware. Error perhaps +/- 6 KB. The verdict on the 64 KB variant does not depend on it; the 40 KB variant does.
- The size of a complete phone-app service (flash and RAM) is unknown.
- Whether `cache_tx_buf_num = 1` is reliable on a poor radio link is untested. The WiFi library's source is not public.
- The coexistence rules come from IDF 5.x documents. IDF 4.4 has the same mechanism but no equivalent chapter.
- Memory figures for Bluedroid come from Espressif's FAQ, not from my own measurement.

## 13. Sources

**Espressif, IDF 4.4.7 (our version)**
- [WiFi driver, buffer profiles and modem sleep](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32/api-guides/wifi.html)
- [Reducing RAM usage](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32/api-guides/performance/ram-usage.html)
- [Heap memory types, 32-bit memory](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32/api-reference/system/mem_alloc.html)
- [TCP/IP stack, minimum RAM usage](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32/api-guides/lwip.html)
- [Partition tables](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32/api-guides/partition-tables.html)
- [Flash writes and the cache (source of the page)](https://github.com/espressif/esp-idf/blob/v4.4.7/docs/en/api-reference/storage/spi_flash_concurrency.rst)
- [Bluetooth host choice (source of the page)](https://github.com/espressif/esp-idf/blob/v4.4.7/docs/en/api-reference/bluetooth/index.rst)
- [Bluetooth controller API](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32/api-reference/bluetooth/controller_vhci.html)
- Source: [bt.c](https://github.com/espressif/esp-idf/blob/v4.4.7/components/bt/controller/esp32/bt.c), [esp_bt.h](https://github.com/espressif/esp-idf/blob/v4.4.7/components/bt/include/esp32/include/esp_bt.h), [controller Kconfig](https://github.com/espressif/esp-idf/blob/v4.4.7/components/bt/controller/esp32/Kconfig.in), [memory_layout.c](https://github.com/espressif/esp-idf/blob/v4.4.7/components/heap/port/esp32/memory_layout.c), [esp_wifi.h](https://github.com/espressif/esp-idf/blob/v4.4.7/components/esp_wifi/include/esp_wifi.h), [esp_http_server.h](https://github.com/espressif/esp-idf/blob/v4.4.7/components/esp_http_server/include/esp_http_server.h)

**Espressif, other**
- [Coexistence guide, IDF 5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32/api-guides/coexist.html)
- [FAQ: Bluetooth LE memory](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/ble.html)
- [FAQ: coexistence](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/coexistence.html)
- Arduino core 2.0.17: [esp32-hal-bt.c](https://github.com/espressif/arduino-esp32/blob/2.0.17/cores/esp32/esp32-hal-bt.c), [esp32-hal-misc.c](https://github.com/espressif/arduino-esp32/blob/2.0.17/cores/esp32/esp32-hal-misc.c), [WiFiGeneric.cpp](https://github.com/espressif/arduino-esp32/blob/2.0.17/libraries/WiFi/src/WiFiGeneric.cpp), [min_spiffs.csv](https://github.com/espressif/arduino-esp32/blob/2.0.17/tools/partitions/min_spiffs.csv), [Arduino as IDF component](https://github.com/espressif/arduino-esp32/blob/2.0.17/docs/source/esp-idf_component.rst)
- [esp32-arduino-lib-builder](https://github.com/espressif/esp32-arduino-lib-builder)

**Build platforms**
- [PlatformIO espressif32 6.8.1, package versions](https://github.com/platformio/platform-espressif32/blob/v6.8.1/platform.json)
- [pioarduino](https://github.com/pioarduino/platform-espressif32)

**Libraries**
- [NimBLE-Arduino 1.4.3](https://github.com/h2zero/NimBLE-Arduino/tree/1.4.3), issues [209](https://github.com/h2zero/NimBLE-Arduino/issues/209), [167](https://github.com/h2zero/NimBLE-Arduino/issues/167), [25](https://github.com/h2zero/NimBLE-Arduino/issues/25)
- [ESPAsyncWebServer](https://github.com/ESP32Async/ESPAsyncWebServer), [AsyncTCP with recommended flags](https://github.com/ESP32Async/AsyncTCP)

**Comparable projects**
- ESPHome: [Bluetooth proxy](https://esphome.io/components/bluetooth_proxy/), [ESP32 BLE](https://esphome.io/components/esp32_ble/), [web server source](https://github.com/esphome/esphome/blob/dev/esphome/components/web_server_idf/web_server_idf.cpp)
- Tasmota: [Bluetooth](https://tasmota.github.io/docs/Bluetooth_ESP32/), [Safeboot layout](https://tasmota.github.io/docs/Safeboot/)
- WLED: [limits in const.h](https://github.com/wled/WLED/blob/main/wled00/const.h), [build settings](https://github.com/wled/WLED/blob/main/platformio.ini), [its web server version](https://github.com/Aircoookie/ESPAsyncWebServer/blob/master/src/WebServer.cpp)
- OpenMQTTGateway: [build environments](https://github.com/1technophile/OpenMQTTGateway/blob/development/environments.ini)

**Phones**
- [Apple QA1931: advertising and connection parameters](https://developer.apple.com/library/archive/qa/qa1931/_index.html)
