#!/bin/bash
# test/run.sh <name> [plain] : a server and two players who join one after the other, on a hidden display.
# SAVE=<zip> another map, MODS=<folder with mods and mod-list.json>, BOTH=<s> the second starts <s> seconds after the first, KILL=1 kill the copies,
# NOMOD=1 without the mod that is used to compare (it makes the game drop the replay), ONE=1 only one player, AUTOSAVE=<minutes> NONBLOCKING=true, LEAVE=1 the first is killed during the save, QUIT=1 the server is stopped during it. For the library: BACKGROUND_JOIN_TEST_DELAY=5, _TEST_FAIL=1 ...
here=$(cd "$(dirname "$0")" && pwd); F=${FACTORIO:-$HOME/local/factorio}; BIN=$F/bin/x64/factorio
X=${XDIR:-$HOME/factorio-replay-freecam-dev/cache/x/r/usr}; W=$here/work/$1; PORT=$((35000 + $$ % 20000))
rm -rf "$W"; mkdir -p "$W"
folder() { mkdir -p "$W/$1/mods" "$W/$1/saves"; printf '; version=12\n[path]\nread-data=__PATH__executable__/../../data\nwrite-data=%s\n[general]\nlocale=en\n[other]\ncheck-updates=false\nenable-crash-log-uploading=false\nautosave-interval=0\nnon-blocking-saving=false\n[graphics]\nfull-screen=false\ngraphics-quality=low\ncache-sprite-atlas=true\n[sound]\nmaster-volume=0\n' "$W/$1" > "$W/$1/cfg.ini"
  if [ -n "$MODS" ]; then cp -r "$MODS"/. "$W/$1/mods/"; else echo '{"mods": [{"name": "base", "enabled": true}, {"name": "elevated-rails", "enabled": false}, {"name": "quality", "enabled": false}, {"name": "space-age", "enabled": false}, {"name": "bj-test", "enabled": true}]}' > "$W/$1/mods/mod-list.json"; fi; [ -n "$NOMOD" ] || cp -r "$here/mod" "$W/$1/mods/bj-test"; echo "{\"service-username\": \"$1\", \"service-token\": \"\"}" > "$W/$1/player-data.json"; }
for p in server anna bob; do folder $p; done
CACHE=$here/cache/$(basename "${MODS:-base}"); mkdir -p "$CACHE"                     # the pictures, prepared by an earlier player: the game starts faster
[ -f "$CACHE/atlas-cache.dat" ] && for p in anna bob; do cp --reflink=auto "$CACHE"/*.dat "$W/$p/"; done
if [ -n "$SAVE" ]; then cp "$SAVE" "$W/server/saves/map.zip"; else "$BIN" --config "$W/server/cfg.ini" --create "$W/server/saves/map.zip" > "$W/create.txt" 2>&1 || { tail -5 "$W/create.txt"; exit 1; }; fi
cat > "$W/settings.json" <<J
{"name": "test", "description": "", "visibility": {"public": false, "lan": false}, "require_user_verification": false, "auto_pause": false, "autosave_interval": ${AUTOSAVE:-0}, "autosave_slots": 2, "non_blocking_saving": ${NONBLOCKING:-false}, "afk_autokick_interval": 0, "allow_commands": "true"}
J
PRE=$here/../background_join.so; [ "$2" = plain ] && PRE=
trap 'kill $C1 $C2 $SV 2>/dev/null; sleep 1; kill -KILL $C1 $C2 $SV 2>/dev/null; kill $XV 2>/dev/null; [ -f "$CACHE/atlas-cache.dat" ] || mv "$W"/anna/{atlas,crop}-cache.dat "$CACHE/" 2>/dev/null; rm -f "$W"/*/atlas-cache.dat' EXIT
env LD_PRELOAD="$PRE $EXTRA" "$BIN" --config "$W/server/cfg.ini" --start-server "$W/server/saves/map.zip" --server-settings "$W/settings.json" --port $PORT > "$W/server.txt" 2>&1 < /dev/null & SV=$!
for ((i=0;i<${LOADING:-120};i++)); do grep -q 'to(InGame)' "$W/server.txt" && break; kill -0 $SV || { tail -5 "$W/server.txt"; exit 1; }; sleep 1; done
D=$((200 + $$ % 20000)); export LD_LIBRARY_PATH=$X/lib/x86_64-linux-gnu
"$X/bin/Xvfb" :$D -screen 0 1000x700x24 -nolisten tcp > "$W/xvfb.txt" 2>&1 & XV=$!
unset LD_LIBRARY_PATH; sleep 1.5
join() { SteamAppId=427520 DISPLAY=:$D WAYLAND_DISPLAY= SDL_VIDEO_DRIVER=x11 SDL_AUDIO_DRIVER=dummy LP_NUM_THREADS=1 nice "$BIN" --config "$W/$1/cfg.ini" --window-size 800x600 --mp-connect 127.0.0.1:$PORT > "$W/$1.txt" 2>&1 < /dev/null & }
joined() { local i; for ((i=0;i<${WAIT:-90};i++)); do grep -q "to(InGame)" "$W/$1.txt" && return; grep -qE "Error|desync" "$W/$1.txt" && break; [ -n "$KILL" ] && pkill -KILL -P $SV; sleep 1; done; echo "FAIL: $1 did not get in"; DISPLAY=:$D import -window root "$W/fail.png"; tail -4 "$W/$1.txt"; }
saving() { for ((i=0;i<${WAIT:-90}*5;i++)); do grep -qE "a player joins|to\(InGameSavingMap" "$W/server.txt" && return; sleep 0.2; done; echo "FAIL: no save"; }
join anna; C1=$!
if [ -n "$QUIT" ]; then
  saving; sleep 1; t=$(date +%s%N); kill -TERM $SV; for i in $(seq ${QUITWAIT:-100}); do kill -0 $SV 2>/dev/null || break; sleep 0.1; done; [ -n "$GDB" ] && kill -0 $SV 2>/dev/null && timeout 40 gdb --readnever -p $SV -batch -ex "bt 25" -ex "info threads" > "$W/bt.txt" 2>&1; echo "server ended after $((($(date +%s%N) - t) / 1000000)) ms"
  sleep 0.5; pgrep -f "$W/server/cfg.ini" && echo "FAIL: something is left"; grep -E "background-join|rror|Goodbye" "$W/server.txt"; grep -q Goodbye "$W/server.txt" && echo PASS || echo FAIL; exit
elif [ -n "$LEAVE" ]; then saving; sleep 1; kill -KILL $C1; join bob; C2=$!; joined bob
elif [ -n "$BOTH" ]; then sleep $BOTH; join bob; C2=$!; joined anna; joined bob
elif [ -n "$ONE" ]; then joined anna; export LEFT=bob
else joined anna; sleep 3; join bob; C2=$!; joined bob; fi
sleep ${STAY:-8}; DISPLAY=:$D import -window root "$W/end.png"
kill -TERM $SV; for i in $(seq 600); do kill -0 $SV 2>/dev/null || break; sleep 0.1; done; grep -q Goodbye "$W/server.txt" || echo "FAIL: the server does not end"
LEFT=${LEFT:-${LEAVE:+anna}} python3 "$here/result.py" "$W"
