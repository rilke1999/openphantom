# Playing on Lichess

The board can play people on [lichess.org](https://lichess.org), a free chess server. You move your pieces by hand, the motors
move those of the other player. The web page of the board is the go-between, so **it has to stay open during the game**.

## What you need

- the board in WiFi mode, homed, and the internet on the phone or computer that shows its page
- an account on lichess.org
- a key, once: on the page choose *Game*, *Play on Lichess*, and follow the link. Lichess shows a form with the right already
  chosen (*Play games with the board API*). Create the key, copy it, paste it into the field

## A game

1. Choose whom to play: anybody, a friend by name, a bot, or the computer of Lichess, and how much time. Press *Start*.
2. The motors set up the pieces first. Only then the page looks for a player, so that this does not cost you time.
3. When the game begins, play your moves by hand or on the page. If you have Black, sit down at the other side, or turn the board.

Invitations from others appear on the page while it is logged in, and so does a game that you have begun elsewhere.
*Resign*, *Offer a draw* and *Take back* in the menu go to Lichess, and its clock is the one you see. The board keeps the game, too.

| What happens | What then |
|---|---|
| The page is closed or loaded again, the phone sleeps | Open the page again: it finds the game and catches up. The clock at Lichess runs on |
| The board is switched off | Switch it on again. It homes, knows the game, and the page goes on |
| The motors cannot make a move | The page says why, and which move it is. You can make it by hand |
| A move out of turn, or one that Lichess refuses | The motors put it back |

## Bots

Bots are chess programs with an account of their own, from human-like ones such as `maia1` to programs for the C64 or the Spectrum. Choose *A bot* and search by
name or by what they say about themselves: "C64" finds the ones that name it. Lichess lists 512 of those that are online; another one you can ask by its exact name.
The number is the rating for the time you have chosen. A bot that is *playing now* may let you wait. Some accept only certain times, or no rated games; then the page shows their answer.

## Good to know

- **Time:** the motors need about 3 to 8 seconds for a move, on your clock. 15 minutes and 10 seconds a move is a good choice.
  Against anybody Lichess allows programs like this one only games of about 8 minutes a side or more.
- **The screen has to stay on.** Browsers let only encrypted pages ask for that, and the board's page is not. Set your phone to leave the screen on.
- **No help:** Simon neither plays nor gives hints during such a game, because Lichess forbids it. Afterwards he may review it.
- **The key** stays in the browser. The board never gets it, and it can only play games, not change your account. But the page
  comes from the board without encryption, so use it only in a network you trust. *Forget the key* also makes it useless on Lichess.
- Two pages with the same key get in each other's way. Use one.

## For programmers

The page uses the [Board API](https://lichess.org/api#tag/Board) directly from the browser. On the board there are only two additions, open to
other programs as well: `POST /game/new` with `online: true` and `POST /game/finish` ([REST.md](REST.md)). After each event the page
compares the moves on both sides and does the one step that brings them closer, so it does not matter where it was interrupted.

`node openphantom/test/lichess_page.mjs http://127.0.0.1:8080` plays through all of this in a browser without a window, on an emulated
board and against a stand-in for Lichess.
Logging in, starting a game against Lichess's computer and against a bot, their first move, a broken line, loading the page again and breaking off were
also tried with the real Lichess and an emulated board. A whole game there has not been played yet.
