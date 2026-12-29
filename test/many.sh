#!/bin/bash
# many.sh <name> <players> [plain]: all join a new map at once; 3 upload slots, slow upload. First: ONE=1 STAY=5 test/run.sh one
T=$(cd "$(dirname "$0")" && pwd); X=${XDIR:-$HOME/factorio-replay-freecam-dev/cache/x/r/usr}
BIN=~/local/factorio/bin/x64/factorio; N=$2; W=$(mktemp -d $T/work/many-$1-XXXX); PORT=$((36000+$$%9000)); D=$((30000+$$%9000)); PIDS=
trap 'kill $PIDS 2>/dev/null; sleep 1.5; kill -KILL $PIDS 2>/dev/null; rm -f $T/work/many-'$1'-*/p*/atlas-cache.dat' EXIT
for p in server $(seq -f 'p%g' $N); do mkdir -p $W/$p/saves; cp -r $T/work/one/anna/mods $W/$p/; sed "s|^write-data=.*|write-data=$W/$p|" $T/work/one/anna/cfg.ini > $W/$p/cfg.ini; echo "{\"service-username\": \"$p\", \"service-token\": \"\"}" > $W/$p/player-data.json; [ $p = server ] || cp --reflink=auto $T/cache/base/*.dat $W/$p/; done
cp $T/work/one/server/saves/map.zip $W/server/saves/
echo '{"name":"t","description":"","visibility":{"public":false,"lan":false},"require_user_verification":false,"auto_pause":false,"autosave_interval":0,"max_upload_slots":3,"max_upload_in_kilobytes_per_second":900}' > $W/s.json
L=$T/../background_join.so; [ "$3" = plain ] && L=
LD_PRELOAD=$L $BIN --config $W/server/cfg.ini --start-server $W/server/saves/map.zip --server-settings $W/s.json --port $PORT > $W/server.txt 2>&1 </dev/null & PIDS=$!
(LD_LIBRARY_PATH=$X/lib/x86_64-linux-gnu exec $X/bin/Xvfb :$D -screen 0 700x500x24 -nolisten tcp) >/dev/null 2>&1 & PIDS="$PIDS $!"; sleep 2
for i in $(seq $N); do SteamAppId=427520 DISPLAY=:$D WAYLAND_DISPLAY= SDL_VIDEO_DRIVER=x11 SDL_AUDIO_DRIVER=dummy LP_NUM_THREADS=1 nice $BIN --config $W/p$i/cfg.ini --window-size 320x240 --mp-connect 127.0.0.1:$PORT > $W/p$i.txt 2>&1 </dev/null & PIDS="$PIDS $!"; done
for i in $(seq 90); do sleep 1; [ $(grep -l 'to(InGame)' $W/p*.txt | wc -l) = $N ] && break; [ $(awk '/MemAvailable/{print int($2/1e6)}' /proc/meminfo) -lt 4 ] && { echo "memory low: stopped"; break; }; done; sleep 5
python3 - $W $N <<'P'
import re,sys
W,N=sys.argv[1],int(sys.argv[2])
def ticks(f): return [(float(m[1]),int(m[2]),int(m[3])) for l in open(f,errors='replace') if (m:=re.match(r' *([\d.]+) .*TICK (\d+) n=(\d+)',l))]
s=ticks(W+'/server.txt'); v={t:n for _,t,n in s}; txt=open(W+'/server.txt',errors='replace').read()
join=[float(x) for x in re.findall(r' *([\d.]+) Info ServerSynchronizer.*adding peer',txt)]; got=[float(x) for x in re.findall(r' *([\d.]+) Info .*Serving map',txt)]; ing=[float(x) for x in re.findall(r' *([\d.]+) Script.*JOINED',txt)]
files=set(re.findall(r'mp-save-\d+',' '.join(re.findall('Serving map.*',txt))))
st=[(b[0]-a[0]-(b[1]-a[1])/60) for a,b in zip(s,s[1:]) if join and a[0]>join[0]-.5 and b[0]<ing[-1]+.5]
print(f'{len(join)} connected within {join[-1]-join[0]:.1f} s; {len(files)} saves for {len(got)} players; all in the game {ing[-1]-join[0]:.1f} s after the first connected ({len(ing)})')
print(f'server: longest stop {max(st)*1000:.0f} ms, stops over 30 ms: {[round(x*1000) for x in st if x>.03]}')
bad=0
for i in range(1,N+1):
    c=ticks(f'{W}/p{i}.txt'); bad+=(not c) or any(v.get(t,n)!=n for _,t,n in c)
print('players with a different or no game:',bad,'| desync or error:',len(re.findall('desync| Error (?!Interr)',txt)))
P
