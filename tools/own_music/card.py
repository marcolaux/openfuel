"""Memory and card of the third cut, streamed. Every recording is read in pieces of 32 KiB, LEAD seconds before it is needed; what might be needed at a sudden
change of level (first PRE seconds from the next half bar on, of the same two bars at the other levels) lies ready. card.py KIND EVENINGS"""
import sys; sys.path.insert(0,".")
import numpy as np, grind, cells
from band import compose, place
w,E=sys.argv[1],int(sys.argv[2]); P=grind.character(w); BPS=36000; PIECE=32768; bar=P.bar
grid=np.arange(4,154,0.05); LEAD=2.0
R=[];M=[];A=[];B=[]
for e in range(1,E+1):
    s=compose(P,f"{w} evening {e}",set()); ev=[]
    for t,a,b,p,g,k in cells.score(P,s,place(P,s,w)):
        full=2*bar+{"cell":cells.LAST,"tune":cells.LINE}.get(k,.5)
        if k=="crash": b=a+2.2; full=2.2
        ev.append((a,min(b+(cells.LAST if k=="cell" else cells.LINE if k=="tune" else 0),t+full)))
    for t,d,c in s["beds"]: ev.append((t,t+d+cells.WIDE))
    held=np.zeros(len(grid)); when=[]; on=np.zeros(len(grid))
    for a,b in ev:
        n=max(1,int(np.ceil((b-a)*BPS/PIECE)))
        for i in range(n):
            need=a+i*PIECE/BPS; when.append(need-LEAD); gone=min(need+PIECE/BPS,b)
            held[(grid>=need-LEAD)&(grid<gone)]+=PIECE
        on+=(grid>=a)&(grid<b)
    # Two other levels, guitars and rhythm and sky (3 recordings each), 1 s each, read once for every half bar
    ready=2*3*PIECE
    held+=ready; extra=np.arange(8,154,bar/2)
    when=np.array(when+[t+0.01*j for t in extra for j in range(6)])
    R.append(np.array([((when>=g)&(when<g+1)).sum() for g in np.arange(4,153,.25)])); M.append(held); A.append(on)
R,M,A=map(np.concatenate,(R,M,A)); f=lambda v,d=1:f"mean {v.mean():.{d}f}, 95 % {np.percentile(v,95):.{d}f}, most {v.max():.{d}f}"
print(f"{w} {E} evenings | at once {f(A)} | memory MiB {f(M/2**20,2)} | reads of 32 KiB in a second {f(R)} = {R.mean()*32:.0f} KiB/s, most {R.max()*32:.0f}")
