# Factorio: no pause when a player joins (Linux, 2.1)

When a player joins a multiplayer game of Factorio, the host saves the map for them, and the game stops for everybody until that is done.
With this library the save is made by a `fork()`ed copy of the game, as with "non-blocking saving" for autosaves, while the game goes on.

| map | the game stops, normally | with this |
|---|---|---|
| 86 MB | 1.4 s | 0.3 s |
| 319 MB | 4.8 s | 0.7 s |

(2.1.28, Ryzen 7 5700X3D, server and player on the same computer, one run each.) What is left is the `fork()`, and the slower first ticks after it.

**This is an experiment, a proof of concept.** It changes the running game in memory. It was tested on one computer, with up to 8 players,
but never in a real game over the internet. Keep a copy of your save. Do not report crashes to the developers of Factorio that happened with this.

**Written by Claude**, Anthropic's AI, with Claude Code, directed by Thue: the code, the tests and the documentation.

## Download
The compiled library is on the [releases page](https://github.com/Thue/factorio-background-join/releases). For version 0.1.0:

    curl -LO https://github.com/Thue/factorio-background-join/releases/download/v0.1.0/factorio-background-join-0.1.0-linux-x64.tar.gz
    tar xzf factorio-background-join-0.1.0-linux-x64.tar.gz
    cd factorio-background-join-0.1.0-linux-x64

Then go on with "Use". It needs no compiler, and should load on every Linux that can run the game.

## Compile
Or compile it yourself. You need Linux (x86-64), `git`, `gcc` and `make`; on Debian and Ubuntu: `sudo apt install git build-essential`. No other libraries are needed.

    git clone https://github.com/Thue/factorio-background-join
    cd factorio-background-join
    make

This makes `background_join.so`. Compile it on the computer that hosts the game, or on one with the same or an older Linux distribution:
made on a newer one, it may not load.

## Use
You need Factorio 2.1.28 for Linux. Only the host needs the library; the players use the normal game.

    ./factorio-background-join ~/factorio/bin/x64/factorio                          # then host as usual
    ./factorio-background-join ~/factorio/bin/x64/factorio --start-server map.zip

With Steam, not tried, the launch options would be: `LD_PRELOAD=<this folder>/background_join.so %command%`

The game's output says `[background-join] ready`, and a line for every save.
The server setting "Auto pause the game while someone is connecting" must be off (it is by default), or the game stops anyway.

Settings (environment): `BACKGROUND_JOIN=0` turns it off, `BACKGROUND_JOIN_TIMEOUT=120` is the number of seconds without progress until the copy is given up.

## Good to know
- The player who joins has more to catch up: also the time of the save. On a map that the player's computer can hardly run at full speed, that takes long, or never ends, as it can without this.
- Who connects while a save is being made waits for it, and then for the next one, shared by all who came meanwhile. (The normal game lets them share the first: it stands still.)
- Memory: what changes during the save exists twice. With too little free memory, or if the copy fails, the game saves in its normal way, with the pause.
- Reports about desyncs are still saved with the pause.
- Other versions of the game: the library finds its places by their names and code. If something it checks does not match, it says so and changes nothing. 2.0 and 2.1.8 are not supported.

## How it works
When a player waits for the map, the library forks the game. The copy saves the map as it was at that moment; the original plays on.
When the file is ready, the player is told the tick of the fork, and catches up from there, as after any download.
More: the top of `background_join.c`, and `NOTES.md` for the details of the game, what went wrong on the way, and what was tested.

## Tests
`test/run.sh <name> [plain]` starts a server and two players on a hidden display and compares their games tick by tick; the cases are at the top of the file.
The defaults are the folders of the author's computer. For another, set `FACTORIO=<folder of the game>` and `XDIR=<folder with bin/Xvfb>`.
It writes to `test/work` and `test/cache` (gigabytes; can be deleted).

## License
MIT, see `LICENSE`. Not affiliated with Wube Software, the makers of Factorio.
