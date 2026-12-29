import sys,statistics as st
sys.argv=['x',sys.argv[1]]; import io,contextlib
with contextlib.redirect_stdout(io.StringIO()): exec(open(__file__.replace('why.py','mmp.py')).read())
for i in (2,3,4):
    g=games[i]; P=list(g['peers'].values()); f=min(p['add'] for p in P)
    print(f'== game {i}: save at s | ticks since the last | in game then, 10x | transfers under way | players served, longest wait')
    last=None; mx=0
    for t,d,k in [s for s in g['sv'] if s[0]<f+120]:
        n=sum(p.get('InGame',1e9)<=t for p in P); up=sum(p.get('serve',1e9)<t<p.get('ConnectedLoadingMap',0) for p in P); mx=max(mx,up)
        w=[p['serve']-p['add'] for p in P if 'serve' in p and abs(p['serve']-t-d)<.05]
        if last and k-last>60 or (w and max(w)>3): print(f'  {t-f:5.1f} | {k-last if last else 0:4d} | {n:2d} {10*n:4d} | {up:2d} | {len(w)}, {max(w,default=0):.1f} s')
        last=k
    # maximum number of transfers at the same time
    ev=sorted([(p['serve'],1) for p in P if 'serve' in p and 'ConnectedLoadingMap' in p]+[(p['ConnectedLoadingMap'],-1) for p in P if 'serve' in p and 'ConnectedLoadingMap' in p]); c=m=0
    for _,x in ev: c+=x; m=max(m,c)
    ws=[p['serve']-p['add'] for p in P if 'serve' in p and p['add']<f+120]; tot=[p['InGame']-p['add'] for p in P if 'InGame' in p and p['add']<f+120]
    print(f'  most transfers at once {m}; waits over 3 s: {sum(w>3 for w in ws)} of {len(ws)}; waiting is {100*sum(ws)/sum(tot):.0f}% of all join time')
