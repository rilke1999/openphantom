# The workbench

A web page to update, repair and test a Phantom board: [workbench/](../workbench/). It runs in the browser, needs no installation and
sends nothing to anybody. Nothing has to be on the board beforehand, not even OpenPhantom.

| | Works in |
|---|---|
| Over the USB cable: install, back up, restore, console, Web API | Chrome, Edge and Opera on a computer |
| Over Bluetooth | the same, and Chrome on Android |
| Over WiFi | any browser, if the page itself comes from your own computer; else see [WiFi](#wifi) |

**Open it: <https://rilke1999.github.io/openphantom/workbench/>**

Or start it from your own computer, in this repository:

```bash
python3 -m http.server 8000 --bind 127.0.0.1 --directory workbench
```

then open <http://localhost:8000/>. USB and Bluetooth need `localhost` or `https`; opening the file directly is not enough.

## Simple mode

Connect the cable, press one button. The page recognises what is on the board and offers what makes sense.

- **Install or update OpenPhantom.** The newest version comes from [openphantom/release/](../openphantom/release/) in this repository. Settings,
  network and kept games stay.
- **Back to the original firmware.** It comes from the maker's own update server, never from here. The page also puts back the
  original division of the memory, which is different from ours.
- **Save a backup:** all 4 MB as one file. **Restore a backup** writes such a file back. Your WiFi password can be in it, so keep it to yourself.

What keeps this safe:

- Every download is compared with the SHA-256 in its list **before** the chip is touched.
- The chip works out the MD5 of what has been written, and the page compares it. For reading it is the same.
- When bytes get lost on the way, the page connects again and goes on where it was.
- The start program at 0x1000 is never written, except by a backup. The part that receives programs over USB is in the chip itself and cannot
  be erased. So a failed installation can always be repeated.

**The board restarts afterwards**, homes and centres: hands off for a minute and a half.

## Advanced mode

| Tab | |
|---|---|
| Board | what the sensors see, where the carriage is, state, free memory over time, every message of the board |
| USB console | everything the board prints, with filter, history and download; [commands](BRINGUP-AND-TESTING.md) |
| Web API | every request of [openapi.yaml](openapi.yaml), with its examples. Those that move pieces are marked |
| Bluetooth | read, write and listen, with the [original's messages](BLUETOOTH-API.md). Reset and update of the original stay out of reach |
| Scripts | your own tests, put together by dragging blocks |
| Memory | the division of the chip, read or write any part, any version of either firmware |

Before the first command that moves pieces it asks. The red button stops the motors at any time.

### Scripts

Drag blocks from the left into the script; with a finger, a pen or the keyboard it works too. Blocks can stand inside *Repeat*, *For each* and
*Only if*. *Check* makes the script fail if something is not as expected. *Remember* keeps a value, and `{{name}}` puts it in anywhere; inside
*Repeat*, `{{n}}` is the number of the round. A field is written with dots: `clock.white_ms`, `matrix.1.5`.

Scripts are kept in the browser. *Export* makes a file of one, and a file can be dropped on the page. A report says what each step did and how
long it took. When a script that moves pieces is stopped, the board gets `/stop` too.

## The Web API over the USB cable

From version 0.4.0 the console knows `api`, followed by the request:

```
api GET /status
api POST /game/move {"move":"e2e4"}
```

The answer comes in lines that begin with `~` and a number, so that a program can tell them from everything else:

```
~7 200                       HTTP status; 0: there is no web server, as in Bluetooth mode; 598: cut short
~7 {"firmware":"0.4.0","sa   the body in pieces, to be joined. \n is a line break, \\ a backslash
~7 fe_mode":false, ...
~7 end
```

While the motors run, an answer can take up to eight seconds.
One request at a time, up to 6,000 characters. The board has room for 256 characters and reads them every 20 ms, so send longer lines in pieces
of 64 with 12 ms between them. A password set for the web page does not count here: whoever holds the cable can erase it anyway.

## WiFi

The board allows two kinds of pages to use its API from another address: those on your own computer (`http://localhost`,
`http://127.0.0.1`), and `https://rilke1999.github.io`. All others are refused by the browser, because any page on the internet could move the
pieces otherwise. From an `https` page the browser asks whether it may reach devices in your network. If a password is set, use USB.

## For developers

No build step and no server. [js/link.js](../workbench/js/link.js) has the three connections, [js/flash.js](../workbench/js/flash.js) the memory,
[js/scripts.js](../workbench/js/scripts.js) the blocks, [js/editor.js](../workbench/js/editor.js) dragging, [js/main.js](../workbench/js/main.js) the page.
[esptool-js](https://github.com/espressif/esptool-js) by Espressif (Apache-2.0) talks to the chip.

```bash
node --test workbench/test/scripts.test.mjs                    # the blocks
uv run workbench/make_endpoints.py --check                     # does the page know all of openapi.yaml?
node workbench/test/flash.test.mjs BACKUP.bin                  # save, install, go back, restore, with lost bytes: on the emulated chip
node workbench/test/bench.mjs 8300 COPY-OF-A-BACKUP.bin        # the page with an emulated board behind it, to try everything
```

The last two need [the emulator](../sim/esp32sim/README.md) in `$ESP32SIM`. A new release: `sh openphantom/release/make.sh VERSION "WHAT IS NEW"`.
