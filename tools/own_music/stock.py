"""A fixed stock of two-bar lines: can the composer keep to it, and do whole tunes stay new? For every slot the composer's line is replaced by the nearest
line of the stock with the same voice and chord (none = the line is left out). stock.py KIND SIZE EVENINGS"""
import sys, collections; sys.path.insert(0,".")
import numpy as np, grind
from band import compose
from small import WORD
from play import pitch
w,size,E=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]); P=grind.character(w)
def lines(e):
    s=compose(P,f"{w} evening {e}",set()); beds=[(t,c) for t,d,c in s["beds"]]; out={}
    for t,x,a,b in s["phrases"]:
        if x.kind in P.tune_voices: out[(round(t,2),x.kind,x.text)]=next((c for u,c in reversed(beds) if u<=t+.05),None)
    return [(t,k,x,c) for (t,k,x),c in sorted(out.items())]
use=collections.Counter()
for e in range(1,121):
    for t,k,x,c in lines(e): use[k,c,x]+=1
stock=collections.defaultdict(list)
for (k,c,x),n in use.most_common(size): stock[k,c].append(x)
par=lambda x:[(float(m[1]),pitch(m[2])) for m in (WORD.fullmatch(v) for v in x.split())]
sh={x:par(x) for v in stock.values() for x in v}
def far(a,b): return 3*abs(len(a)-len(b))+sum(min(abs(t-u)*2+abs(p-q)*.5 for u,q in b) for t,p in a)
rng=np.random.default_rng(1); exact=total=none=0; whole=collections.Counter(); four=collections.Counter(); perline=[]
for e in range(1001,1001+E):
    L=lines(e); got=[]; 
    for t,k,x,c in L:
        total+=1; S=stock.get((k,c),[])
        if not S: none+=1; continue
        if x in S: exact+=1; got.append(x); continue
        a=par(x); last=got[-1] if got else None
        got.append(min((y for y in S if y!=last or len(S)==1),key=lambda y:far(a,sh[y])+rng.uniform(0,1.5)))
    whole[tuple(got)]+=1; perline.append(len(set(got)))
    for i in range(0,len(got)-3): four[tuple(got[i:i+4])]+=1
rep=sum(v-1 for v in four.values())
print(f"{w} stock {size}: line in stock {100*exact/total:.0f} %, no line for voice and chord {100*none/total:.1f} % | evenings {E}, same evening twice {sum(v-1 for v in whole.values())} | four lines in a row heard before on another evening {100*rep/sum(four.values()):.1f} % | different lines in an evening {np.mean(perline):.0f} | choices per voice and chord: least {min(map(len,stock.values()))}, median {int(np.median([len(v) for v in stock.values()]))}")
