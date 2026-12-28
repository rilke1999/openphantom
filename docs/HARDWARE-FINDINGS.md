# Hardware findings

Measured on one board on 2026-12-23 with our own firmware, unless marked
otherwise. "Published" means the maker's published firmware source; "stock log"
means what the stock 3.x firmware prints while it starts.

| Subject | Finding | Basis |
|---|---|---|
| Motor driver UART | RX 26, TX 27, 115200 baud, addresses 0 and 3, both report version 0x21 | measured |
| Steps | 8000 per 50 mm square at 32 microsteps (160 per mm) | published, matches stock log |
| Motor mixing | A = y - x, B = x + y (x to the h-file, y to rank 8) | published, matches stock log |
| Magnets | Four, each beside the carriage centre, one on at a time, active low | published; offsets of magnets 1 and 2 match the stock log |
| Reach | No magnet reaches the lane corners; see `include/Magnets.h` | published |
| Sensors | One address per square; see the table in `src/Sensors.cpp` | published, identical in the stock 3.x firmware; rank 8 read correctly once GPIO 18 was used |
| Board version | Two pin assignments exist, see below. Ours is version 2 | stock firmware, measured |
| Motor load, moving freely | StallGuard at 428 mA, motor A / B: 134-212 / 124-242 at 50 mm/s, 74-128 / 66-146 at 22 mm/s, 46-96 / 36-112 at 15 mm/s | measured |
| Load change between two readings, moving freely | at most 34 (A) and 54 (B) in two 10 mm moves at homing settings, start and end included. 80 means a stop | measured |
| Motor load at a stop | 172 / 44 at 50 mm/s; at 22 mm/s never below 32. The value jumps because the motor slips, so a fixed limit does not work | measured |
| Battery | the first reading of our firmware was 93 %, external power and charging both on | measured |
| Homing check | the stock log of our board shows `SENSOR INIT: 0 SENSOR END: 97`. In emulation it prints that only if the lane sensor beside rank 2 really sees magnet 3 | measured, emulation |
| Sensor range | a carriage magnet is seen from somewhere between 6 and 9.5 mm away | measured |
| Sensor range, pieces | one pawn on e4, pushed towards e3 by the magnet: seen 8 mm from the middle, no longer at 10 mm. It trails the magnet by 1 to 3 mm | measured, once |
| Finding an unseen piece | a pawn dragged to 21 mm beside the middle of e4, a bishop to 21 mm beside c4: no sensor saw them, pulling from the four corners of the square to its middle brought both back | tried, once each |
| Load while braking | in the last millimetres before a stop, at 9 mm/s, one motor's reading fell from 132 to 50, and once from 142 to 58, with nothing in the way | measured, twice |

## Homing on the real board

Our first version compared the motor load with a fixed limit, noticed the left
stop too late and pushed against it. The present one follows the stock firmware
([MOTION-COMPARISON.md](MOTION-COMPARISON.md)). Its first run, started near the left
edge at rank 5, took 16 s and succeeded:

| Step | Result |
|---|---|
| Bottom stop, first touch | felt after 217.9 mm. No sensor in reach there |
| Bottom stop, second touch | 2.6 mm from the first, 9.6 mm are allowed |
| Right stop | felt after 394.5 mm |
| Check at the right stop | the lane sensor beside rank 2 saw magnet 3 |

A second run, from the middle of the board, succeeded as well: 3.5 mm between the
two touches at the bottom. At each stop the load of one motor fell from 104-122 to
2-4 from one reading to the next.

**Homing can move a piece.** After the second run a knight on c3 was no longer seen by
its sensor. The switched-off magnets had passed below it; their iron attracts pieces.

How far the motors pushed at each touch cannot be read directly; the
two touches at the bottom agree within 2.6 mm.

**First piece moved** by this firmware on a real board, right after that: a pawn from
d2 to d3 at speed 2. The sensors saw d2 empty and d3 occupied afterwards.
Then the knight from b1 to c3 at speed 2, between the pawns on b2 and c2: it arrived,
both pawns were still seen on their squares, and the corners caused no false stop.

**Stopped at a corner at speed 3.** The knight's way back from c3 to b1 ended with
`blocked` 4.5 mm after the first corner, just when the load is watched again. There
motor A had to go from standstill to about 170 mm/s at once; at speed 2 it was
77 mm/s, and that worked. Whether the load only swung or the motor could not follow
is not known. The firmware now slows down at corners to what worked, and reports the
load readings that made it stop (`hit`). With that, the same move at speed 3 arrived
on b1 without a stop.

**False alarm in a capture, d3xe4 at speed 3.** The black pawn was carried from e4 to
the lane at rank 4, and the sensor there saw it. The white pawn's diagonal stopped
half way, with nothing in the way: the load of motor B, then at 250 mm/s, went from
336 to 436. The readings are higher and swing more at speed, while at the real stops
they fell to 2-4. In moves the firmware now stops only if the load falls to less than
half. Homing keeps the stock rule, plus a second one for loads that fall in steps
(see [the comparison](MOTION-COMPARISON.md)).

**Third homing and the first complete capture, at speed 3.** With both changes: homing
touched the bottom after 152.7 mm and the right after 187.6 mm, and both were confirmed
by sensor. At the right the load of motor B fell from 154 to 0. At the bottom the
homing rule answered to a rise instead, motor A from 132 to 214, so there the sensor
is the better evidence. Then d2-d3, d7-e4 and d3xe4 ran without a false stop. After
each move the sensors showed exactly the expected squares, the captured pawn in the
lane at rank 4 included. One run each.

**Castling, at speed 3.** Without homing again, the board made room itself with g2-g3,
f1-g2 and g1-f3, and then castled: king e1-g1, rook h1-f1. No false stop, and the
sensors showed the expected squares after every move. That makes seven moves in a row
since the third homing.

**Speeds 4 and 5.** At each speed the queen went d8-d3 and back, five squares straight
each way, and the sensors showed the expected squares after both moves. Only straight
moves so far, no corners with a piece. The load cannot be read at these speeds, so an
obstacle would not be felt.

**Speed 1, silent.** The knight went b8-c6 and back, with corners and between other
pieces, in 8.7 s and 5.9 s including the way to the piece. No false stop, and the
sensors showed the expected squares after both moves. Each of the five speeds has now
moved pieces on the real board.

## WiFi and memory on the real board

The board joined the network and answered. Then, for minutes, nobody could reach it, while it
still believed to be connected and could ping the router itself. Two causes:

**Too little memory.** The engine had been given 108 KB. That left about 24 KB for WiFi,
web server and tasks, and two programs asking for pages at once used it up. Packets then
got lost without any message, or the board restarted. It was hard to see because
`ESP.getFreeHeap()` also counts about 50 KB that can only hold program code: it showed
53 KB when 2 KB were left (`include/Memory.h` counts correctly). What helped, measured on
the board as the lowest free memory while several pages were requested at the same time:

| Change | 2 pages | 4 pages | 8 pages |
|---|---|---|---|
| Engine 64 KB, page 30 KB | 4.6 KB | 1.5 KB | not measured |
| the same, WiFi with a fixed number of buffers (takes 43 KB for good) | 0.3 KB, restart | restart | 11 KB (just restarted) |
| Page compressed to 8 KB, built into the firmware | 44 KB | 19 KB | 2.5 KB |
| and at most 3 pages sent at once, the others are asked to wait | 37 KB | 20 KB | 12 KB |

About 69 KB are free on the network without load. Bluetooth will need room as well, so
this has to be measured again then.

**A distant access point.** The network has several of one name. The WiFi library takes
the first it finds, at -80 to -84 dBm here, and pages took up to 3 s. The board now asks for the
strongest (-47 dBm). After a restart without signing off, that one refuses for some
seconds, and the library then settles for a weak one, once at -93 dBm. So the board
tries several times and later changes to a much stronger one.

**5 seconds to find `openphantom.local`.** Computers and phones ask for an IPv4 and an
IPv6 address and wait for both. Since the board also has an IPv6 address, it takes 4 ms.

## Simon on the real board

Measured with Simon 0.2.1 in the safe-mode build, so without any motion, black against a
player of random moves, with 64 KB of memory and 3 s per move: at level 8 (Casual 5) a
reply typically took 0.12 s (median of 11, longest 0.23 s) and the game ended in
checkmate; at level 20 2.4 s (median of 10, longest 3.1 s). The lowest free memory was
52 KB.

The first moves with motors, medium speed, 64 KB: Simon replied g8f6, f6xe4, d7d5 and
d5xc4 to moves made by hand; all four were completed, in 2 to 6 s. The lowest free memory was
9 KB, with the page open and a second program asking for data.

In the next game d7d5 stopped with "blocked" before the pawn was picked up. The carriage
was 0.2 mm short of its place under d7, so nearly standing. The readings were not
recorded, but the likely cause is our stop rule: the load falls with the speed, and a fall to less
than half counted as a collision, also while braking. Now it may fall as much as the speed
does, and `last_hit` in `/status` keeps the readings of the last stop.

In the first game with the new version (2026-12-23) the motors made four answers. The fifth, f8xc5,
ended with "not_verified", very likely because the queen on c5, put down by hand, was left behind by the magnet.
After homing and centring the board made the move again by itself, and it worked. Since then
it centres such a piece and tries once more at once; that is tested in emulation only.

Another false stop, in Bluetooth mode on the same day: on the way to h2 the readings were 340 and 22, and the move ended as
"blocked". That way was nearly a diagonal: one motor had moved 136 mm, the other 6 mm. At 8 mm/s its reading says
nothing. Now a motor that moves less than a quarter as far as the other is not asked.

A piece too far off the middle is not seen by its sensor. The game then waits, because
moves by hand are only recognised while board and game agree. Centring now also pulls at squares
where the game expects a piece; in emulation it brought back pieces 19 to 22 mm off.

## Pieces that are not seen at the start

On 2026-12-23 the board saw only three of four pawns on d4, e4, d5 and e5 after switching on, and on another start h1 and h2 were
missing. The sensors are fine: after centring all 32 pieces were seen, the four in the middle in 20 of 20 readings.
There are two reasons for pieces that go missing:

- A piece put down by hand can stand too far off for its sensor although it looks well placed. **The sensors reach less far than
  assumed:** in a photo of the four pawns three stood alike, about 3 mm off, because the board had seen and centred them; the fourth,
  on d5, stood about 8 mm off and had not been touched. So a piece is probably lost somewhere below 8 mm, not at 17 mm as in the
  emulator's model. The readings themselves are steady: 227 in one minute without a single difference. The page has a sensor
  test (settings) to check each square.
- **Homing dragged pieces along.** On the way to the right stop the carriage passed slowly under ranks 1 and 2, as in the
  stock firmware, and the iron of the switched-off magnets pulled at the pieces there. A photo shows the rook of h1 in the
  lane; at other starts h2, g1 and f1 were missing, always on the right. Centring brings them back. Now the
  carriage takes the rank with the fewest pieces, in the starting position rank 4: under none instead of 12.

So whatever is
decided from the pieces at the start has to do without one of them, or wait until they are centred.

## Homing failed once: `no_end_stop`

On 2026-12-23, right after switching the board off and on with pawns on the middle squares, homing gave up: four contacts, and
the sensor saw the magnet at none of them. It stopped as it should. A second try a little later, from the page, worked.
The readings were lost. Now `last_home` in `/status` keeps every contact of the last homing.

## Where the taken pieces are

On 2026-12-23 two taken pieces did not find their way home after a game. The board used to conclude from the sensors, once
everything stood still, which piece had appeared at the edge. In that game the next move came while the motors were still
carrying a rook and a knight away, so two pieces appeared at once and neither was known. Now the motors report the place of each
piece they put down at the edge; only a piece taken off by hand is still found with the sensors. The same game, with five
captures one right after the other, is the scenario `hurry` in the emulator.

## Joining the WiFi disturbs the motors

Twice on 2026-12-23 a movement right after switching on ended with `no_load_reading`: homing at 12 s, and centring at 22 s, both within a
second of the moment the board joined the WiFi. For 150 ms no motor load could be read, and then the motors stop, as they should. Now
homing at the start waits until the board has joined the network or given up, nothing in the network code begins while the motors
run, and after `no_load_reading` the board homes again by itself, at most once in two minutes.

## Two board versions

The stock 3.x firmware holds two pin assignments and picks one at start:

| Pin | Version 1 | Version 2 |
|---|---|---|
| GPIO 18 | output, held high | input: fourth data line of the piece sensors |
| GPIO 36 | input: fourth data line of the piece sensors | input: battery and charger |
| GPIO 4 | input: battery and charger | output, held high |

It tells them apart by the ADC count on GPIO 36 with address 6 on the battery
multiplexer: a steady 1750 to 2100 means version 2. Our board reads about 2000.
The firmware the maker published only knows version 1.

**This was our bug.** Following the published source, our firmware drove GPIO 18
as an output. On a version 2 board that works against the output of a sensor
multiplexer. Held high, the board lost power within seconds, also at rest; held
low, it still did now and then. Reading GPIO 36 instead of 18 also hid the pieces
on rank 8. Now `include/BoardPins.h` finds the version first, and drives neither
pin if it is not recognised.

After the correction all of rank 8 is read, and the board ran 11 minutes at rest
without losing power; the longest run before was 50 s. It also made dozens of short
moves and one of 40 cm without a restart.

Address map, auxiliary channels and a preliminary schematic: [MULTIPLEXERS.md](MULTIPLEXERS.md).

## Open

- What GPIO 4 switches on version 2.
- Centring ran once on the real board (2026-12-23), by itself after homing: the sensors saw 28 of 32
  pieces before and all 32 afterwards. No false stop. Measured from two photos, on the bases of the pieces: they
  stood 1.3 to 2.6 mm off the middle towards Black, White by the sharper photo 2.6 mm, and about 1 mm to the left.
  That is where the last pull comes from: the pieces trail the magnet by about 4 mm. We now pull further.
  **Checked afterwards** on a photo of the starting position, 15 pawns, to about 1 mm: they stand 1.7 mm off the middle on average, at
  most 3 mm, White a little to the right, Black a little to the left and down. Good enough, nothing to correct.
- Corners at speeds 4 and 5 have not been tried on the real board.
- How can homing avoid moving pieces?

## Trying it

`tools/flash.sh` writes our firmware to app slot 0 and leaves slot 1, where the
stock firmware is on this board, alone. `tools/console.py help` talks to the
board over USB. Motion needs a build with `-DOPENPHANTOM_SAFE_MODE=0`; keep hands
off the board and the power switch in reach.

## A game goes on after a restart (version 0.6.0)

Test game on the real board, 2026-12-26, against Simon at level 19, 60 half-moves with 17 captures. After 16 half-moves the processor
was reset through the USB plug, with five taken pieces beside the board. It was ready again after 99 s, homing and centring included, with the same
position, moves and taken pieces; the clock of White differed by 1.9 s, that of Black not at all. No motion failed as far as
seen (the event stream was silent for two minutes after the reset), and after each move of both sides the position matched the sensors. Putting all pieces back took 129 s. The power stayed on, so a real power cut is not covered by this.
