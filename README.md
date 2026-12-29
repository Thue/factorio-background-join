# Factorio: no pause when a player joins (Linux, 2.1)

When a player joins, the host saves the map for them, and the game stops for everybody until that is done.
With this library the save is made by a `fork()`ed copy of the game, as with "non-blocking saving" for autosaves, while the game goes on.

    make
    ./factorio-background-join ~/factorio/bin/x64/factorio                          # then host as usual
    ./factorio-background-join ~/factorio/bin/x64/factorio --start-server map.zip
    Steam, launch options:  LD_PRELOAD=<this folder>/background_join.so %command%   (not tried)

Only the host needs it; the players use the normal game. The game's output says `[background-join] ready`, and a line for every save.
The server setting "Auto pause the game while someone is connecting" must be off (it is by default), or the game stops anyway.

| map | the game stops, normally | with this |
|---|---|---|
| 86 MB | 1.4 s | 0.3 s |
| 319 MB | 4.8 s | 0.7 s |

(2.1.28, server and player on the same computer.) What is left is the `fork()`, and the slower first ticks after it.

## Good to know
- The player who joins has more to catch up: also the time of the save. On a map that the player's computer can hardly run at full speed, that takes long, or never ends, as it can without this.
- Who connects while a save is being made waits for it, and then for the next one, shared by all who came meanwhile. (The normal game lets them share the first: it stands still.)
- Memory: what changes during the save exists twice. With too little free memory, or if the copy fails, the game saves in its normal way, with the pause.
- Reports about desyncs are still saved with the pause.
- It changes the program in memory, at places found by their names and code. Made for 2.1.28. If a version does not match, it says so and changes nothing.
- Do not report crashes to the developers of Factorio that happened with this.

Settings (environment): `BACKGROUND_JOIN=0` off, `BACKGROUND_JOIN_TIMEOUT=120` seconds without progress until the copy is given up.

## Tests
`test/run.sh <name> [plain]` starts a server and two players on a hidden display and compares their games tick by tick; see the top of the file for the cases.
It needs Xvfb, by default the one in `~/factorio-replay-freecam-dev/cache`, and writes to `test/work` and `test/cache` (gigabytes; can be deleted).
How it works: the top of `background_join.c`, and `NOTES.md`.
