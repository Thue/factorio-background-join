import re,sys,statistics as st
q=lambda v,p:sorted(v)[min(len(v)-1,int(len(v)*p))] if v else float('nan')
games=[];g=None
for l in open(sys.argv[1],errors='replace'):
    m=re.match(r' *(\d+\.\d+) (.*)',l)
    if not m: continue
    t,x=float(m[1]),m[2]
    if 'Hosting game at' in x: g=dict(t0=t,sv=[],peers={},pts=[],done=0); games.append(g); cur=None
    if not g or g['done']: continue
    g['end']=t
    if k:=re.search(r'pdateTick ?\((\d+)\)',x):
        if int(k[1])<1<<40: g['pts'].append((t,int(k[1])))
    if 'to(InGameSavingMap)' in x: cur=(t,int(k[1]))
    elif 'from(InGameSavingMap) to(' in x and cur: g['sv'].append((cur[0],t-cur[0],cur[1])); cur=None
    if 'to(DisconnectingScheduled)' in x: g['done']=1
    if k:=re.search(r'adding peer\((\d+)\)',x): g['peers'][int(k[1])]={'add':t}
    if k:=re.search(r'Serving map.*for peer\((\d+)\) size\((\d+)\) auxiliary\((\d+)\)',x):
        if int(k[1]) in g['peers']: g['peers'][int(k[1])].update(serve=t,size=(int(k[2])+int(k[3]))/1e6,save=re.search(r'mp-save-\d+',x)[0])
    if k:=re.search(r'peerID\((\d+)\) oldState\(\w+\) newState\((\w+)\)',x):
        if int(k[1]) in g['peers']: g['peers'][int(k[1])].setdefault(k[2],t)
ST=[('wait','add','serve'),('download','serve','ConnectedLoadingMap'),('load','ConnectedLoadingMap','TryingToCatchUp'),('catch up','TryingToCatchUp','InGame'),('TOTAL','add','InGame')]
def show(name,g,a,b):
    sv=[s for s in g['sv'] if a<=s[0]<b]; ps=[p for p in g['peers'].values() if a<=p['add']<b]
    if not ps: return
    d=[s[1] for s in sv]; pts=[p for p in g['pts'] if a<=p[0]<b]
    lost=(pts[-1][0]-pts[0][0])-(pts[-1][1]-pts[0][1])/60 if len(pts)>1 else 0
    other=[]
    for (t,k),(u,n) in zip(pts,pts[1:]):
        w=(u-t)-(n-k)/60
        if w>.1 and not any(s[0]-.001<=t<=s[0]+s[1]+.05 or t<=s[0]<=u for s in sv): other.append(w)
    print(f"{name}: {len(ps)} connected, {sum('InGame' in p for p in ps)} got in; {len(sv)} saves for {sum('serve' in p for p in ps)} players; map {min((p['size'] for p in ps if 'size' in p),default=0):.1f}-{max((p['size'] for p in ps if 'size' in p),default=0):.1f} MB")
    if d: print(f"   stops for saves: total {sum(d):.1f} s, median {st.median(d)*1000:.0f} ms, longest {max(d)*1000:.0f} ms | clock minus game time {lost:.1f} s, of it not at saves {sum(other):.1f} s (longest {max(other,default=0):.1f})")
    out=[]
    for n,x,y in ST:
        v=[p[y]-p[x] for p in ps if x in p and y in p]
        if v: out.append(f"{n} {st.median(v):.1f}/{q(v,.9):.1f}")
    print('   seconds, median/slowest tenth from:',', '.join(out))
for i,g in enumerate(games):
    if len(g['peers'])<10: continue
    f=min(p['add'] for p in g['peers'].values()); print(f"\n=== game {i}: {(g['end']-g['t0'])/60:.0f} min, first connection {f-g['t0']:.0f} s after hosting"); 
    show('first 2 min',g,f,f+120); show('2-10 min',g,f+120,f+600); show('later',g,f+600,1e9)
    gap=[(b[2]-a[2]) for a,b in zip(g['sv'],g['sv'][1:])]; print('   ticks between saves in the first minutes:',gap[:14])
    a=[p['add']-f for p in g['peers'].values()]; print('   connected after s:',[round(x) for x in a[:60:6]])
