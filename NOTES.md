# Notes

State on 2026-12-29: works with 2.1.28, as an experiment. Not published anywhere, and not to be, until it is decided what to do with it.
What it does and its limits: `README.md`. This file: how the game works, why the library is as it is, what was tested.

## Why the game does not do this itself
Not known, only guessed from the code: fork-saving exists (`AsyncScenarioSaver`, for autosaves), but a save for a joining player uses
`ParallelScenarioSaver`, a thread that needs the map to stand still. With the game going on, more is needed than another way to save:

1. **What the player is told.** The message `MapReadyForDownloadAction` contains the tick of the map and the event handlers and commands of the mods.
   The game takes them when the save is *finished*. They must be those of the moment of the fork.
2. **Who can use the save.** The player gets the inputs from the moment they connect. They need all of them since the tick of the map.
   Vanilla: the tick stands still during the save, so who connects meanwhile shares it (tested: two players, the second 1.7 s into the save, the same file for both).
   Here: who connects after the fork misses inputs, so they wait, and share the next save with everybody else who came meanwhile.
   Sharing the first one would need a server that keeps the inputs since the fork and sends them: a change to the network code.
3. **Other saves meanwhile.** The end of any save (autosave, by hand) empties the server's list of players the map is for. Vanilla never has two at once.

## How the game does it (2.1.28, addresses of that build)
- `ServerMultiplayerManager::applySynchronizerActions` 0x2e372b0: goes through the players who wait (tree at +0x330), calls `ParallelScenarioSaver::save` 0x2ceba80,
  and sets the state InGameSavingMap (10; 11 for a desync report). That state stops the game. InGame is 3.
- `ParallelScenarioSaver::doSave` 0x2cec1c0: the thread. `Scenario::saveAs`, then the checksum of the file, then state 2 (finished; 1: failed).
- `ServerMultiplayerManager::updateInternal` 0x2e41ed0: when the state is 10 or 11 and the saver has finished, builds a message for each player in the list
  (`ServerSynchronizer` +0x60, a vector of 16 bit numbers).
- `Scenario` +0x738 counts the saves in progress; drawing and `~Scenario` look at it.
- The other offsets are at the top of `background_join.c`; `install()` checks the ones it can.

## What went wrong on the way
- **`ParallelScenarioSaver` +0x78 is not a plain pointer** to the map, but part of a linked list that starts in the map. Overwriting it left a dangling entry after
  every save, noticed only as an endless loop in `~Scenario` when the server ended. So the counting down in `doSave` is patched instead.
- **A blocking autosave during a background save**: the player waited forever (point 3 above). The function that empties the list exists three times
  (`MapSavingHandler::onFinished`, `ServerMultiplayerManager::onMapSavingFinished` and its thunk); all three are replaced, in the vtables.
- What waits to be written to `replay.dat` must be flushed before the fork, as `AsyncScenarioSaver` does, or it is written twice.
- The game waits for all of its child processes now and then, so the exit status of the copy may be gone: the copy reports through a pipe.

## Tested (2.1.28)
All with `test/run.sh`, which compares a value that changes with the ticks in every game. "copy delayed" makes the save last longer (`BACKGROUND_JOIN_TEST_DELAY`).

| case | how |
|---|---|
| two players, one after the other | `BACKGROUND_JOIN_TEST_DELAY=5 test/run.sh delay` |
| the second connects during the first save | `BOTH=2 BACKGROUND_JOIN_TEST_DELAY=8 test/run.sh both` |
| the player leaves / the server ends during the save | `LEAVE=1 ...`, `QUIT=1 ...` |
| the copy crashes / is killed / hangs: normal save | `BACKGROUND_JOIN_TEST_FAIL=1`, `KILL=1`, `BACKGROUND_JOIN_TIMEOUT=4` with a longer delay |
| an autosave during the save, blocking and not | `ONE=1 AUTOSAVE=1 [NONBLOCKING=true] BACKGROUND_JOIN_TEST_DELAY=52` |
| a map with a replay | `NOMOD=1 SAVE=... MODS=test/mods/space-age`; its checksums (one every 60 ticks) had no gap and no duplicate. Judged by hand: without the mod, `run.sh` says FAIL |
| maps of 86 and 319 MB | `ONE=1 SAVE=... MODS=test/mods/space-age` |
| hosting from the menus of the game | by hand, on a hidden display |
| vanilla shares a save | `gcc -shared -fPIC -o slow.so test/slow.c`, `BOTH=3 EXTRA=$PWD/slow.so test/run.sh vanilla plain` |

On the 319 MB map the player had the right map but did not catch up in more than three minutes: both games ran at about 38 updates/s on this computer.
Vanilla, watched for a shorter time, had not caught up either.

**Not tested:** real play over the internet, through Steam, three or more players, desync reports, mods other than the small one for the tests, too little memory.

## Another version of the game
The library looks for functions by name and for places in them by their code, and does nothing if one is missing; it then names it.
2.1.8 is not supported (other arguments of `AsyncScenarioSaver::save`). 2.0 is not either: an early version knew it, but was only seen to load, and was dropped.
After an update: start the game with it, look for "ready", and run the tests. "ready" alone does not prove that all offsets are still right.
Do not use `objdump -l` on the game (minutes); `objdump -d --start-address --stop-address` with the addresses from `nm -C` is fast, `gdb` needs `--readnever`.
