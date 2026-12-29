import os, re, sys
W = sys.argv[1]; ok = True
def ticks(name):
    r = {}; t = []
    for l in open(f"{W}/{name}.txt", errors="replace"):
        if m := re.match(r" *([\d.]+) .*TICK (\d+) n=(\d+)", l): t.append((float(m[1]), int(m[2]))); r[int(m[2])] = int(m[3])
    return t, r
st, sv = ticks("server")
gaps = sorted(((b[0]-a[0], a[1]) for a, b in zip(st, st[1:])), reverse=True)[:4]
print("server, longest stops:", ", ".join(f"{g:.2f} s at tick {t}" for g, t in gaps))
players = tuple(p for p in ("anna", "bob") if p != os.environ.get("LEFT"))
for p in players:
    t, r = ticks(p); both = r.keys() & sv.keys(); bad = [k for k in both if r[k] != sv[k]]
    behind = max(sv) - max(r) if r else None; good = bool(both) and not bad and behind < 60; ok &= good
    print(f"{p}: first tick {min(r) if r else None}, {len(both)} values compared, {len(bad)} different, {behind} ticks behind at the end", "" if good else "  <-- BAD")
for n in ("server",) + players:
    for l in open(f"{W}/{n}.txt", errors="replace"):
        if "[background-join]" in l: print("  ", l.strip())
        if re.search(r"desync| Error |crash|assert", l, re.I) and not re.search("crash-log|EOF on stdin|Config path|Program arg|data path" + ("|terminated by signal 9" if os.environ.get("KILL") else ""), l): print(f"  {n}: {l.strip()}"); ok = False
print("PASS" if ok else "FAIL")
