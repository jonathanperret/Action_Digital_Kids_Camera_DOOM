"""Plans the walk through MYHOUSE for the test player of port/input_vision211646.c (ROUTE), over the converted parts:

    plan.py WORK/plain.wad steps.txt

plain.wad and plain.wad.more are what build_myhouse.py --work leaves. start.steps, before this, is the hunt for the first keys. walk.py runs it."""
import struct,re,heapq,sys,math,os
import numpy as np
PLAIN=os.environ.get('WALK_PLAIN') or sys.argv[1]      # the processes of the pool read it again
os.environ['WALK_PLAIN']=PLAIN
Q=4;SOLID={2028,2035,30,31,32,33,35,36,37,41,42,43,44,45,46,47,48,54,55,56,57,70,85,86,25,26,27,28,29,49,50,51,52,53}
d=open(PLAIN,'rb').read();_,n,at=struct.unpack_from('<4sii',d);M={};m=None
for a,z,nm in struct.iter_unpack('<ii8s',d[at:at+16*n]):
    q=nm.rstrip(b'\0').decode('latin1')
    if re.fullmatch(r'E\dM\d',q):m=int(q[1])*9-9+int(q[3]);M[m]={}
    elif m and len(M[m])<5 and q in('THINGS','LINEDEFS','SIDEDEFS','VERTEXES','SECTORS'):M[m][q]=d[a:a+z]
_d=open(PLAIN+'.more','rb').read();_,_n,_a=struct.unpack_from('<4sii',_d)
MORE={nm.rstrip(b'\0').decode():_d[a:a+z] for a,z,nm in struct.iter_unpack('<ii8s',_d[_a:_a+16*_n])}
_g=MORE['ZGLOBAL'];_l,_s,_c,_=struct.unpack_from('<4H',_g);SPOT={}
for i in range(_s):
    tid,k,x,y,an,_=struct.unpack_from('<Hhhhhh',_g,8+8*_l+12*i);SPOT.setdefault(tid,(k,x,y))
def zmap(k):
    b=MORE[f'ZMAP{k}'];nl,nt,na,_=struct.unpack_from('<4H',b);o=8
    l=[struct.unpack_from('<HBBH5h',b,o+16*i) for i in range(nl)];o+=16*nl
    t=[struct.unpack_from('<HHBB5h',b,o+16*i) for i in range(nt)];o+=16*nt
    return l,t,[struct.unpack_from('<HH',b,o+4*i) for i in range(na)]
STATE={'skull':[(197,'c',0),(429,'c',92),(1987,'c',-119),(973,'c+',96),(1629,'f',-122)],'attic':[(345,'f',56)],'tap':[(958,'f',48)],'crayons':[(977,'c',-30)],'gate':[(35,'f',-24)],'pop':[(428,'c+',112)],'all':[(197,'c',92),(429,'c',0),(1987,'c',-32),(546,'f',24)]}
class Map:
    def __init__(s,k,keys):
        r=M[k];s.k=k
        s.V=np.array(list(struct.iter_unpack('<hh',r['VERTEXES'])));s.L=list(struct.iter_unpack('<7H',r['LINEDEFS']))
        S=[x[5] for x in struct.iter_unpack('<hh8s8s8sH',r['SIDEDEFS'])]
        C=[list(x) for x in struct.iter_unpack('<hh8s8shHH',r['SECTORS'])]
        s.sec=lambda n:S[n] if n!=0xffff else -1
        near={}
        for l in s.L:
            a,b=s.sec(l[5]),s.sec(l[6])
            if b>=0 and a!=b:near.setdefault(a,set()).add(b);near.setdefault(b,set()).add(a)
        doors={l[4] for l in s.L if l[3]==114}|({162} if 'red' in keys else set())|({167} if 'yellow' in keys else set())
        for n,key in((29018,'redskull'),(29011,'yellowskull')):
            if key in keys:doors.add(n)
        doors-={0}|({29018} if 'redskull' not in keys else set())|({29011} if 'yellowskull' not in keys else set())
        fl=np.array([c[0] for c in C]);ce=np.array([c[1] for c in C])
        for i,c in enumerate(C):
            if c[6] in doors and c[6] and i in near:ce[i]=max(ce[i],min(C[j][1] for j in near[i] if C[j][6]!=c[6]) if any(C[j][6]!=c[6] for j in near[i]) else ce[i])
            if c[6]==159 and 'blue' in keys:fl[i]=min(C[j][0] for j in near[i])
            if c[6]==973 and 'skull' in keys:ce[i]+=96
        zl,zt,za=zmap(k)
        for key in('skull','attic','tap','pop','crayons','all','gate'):
            for tag,w,v in STATE[key] if key in keys else ():
                tags={tag}|{b for a,b in za if a==tag}
                for i,c in enumerate(C):
                    if c[6] in tags:
                        if w=='f':fl[i]=v
                        elif w=='c':ce[i]=v
                        elif w=='c+' and tag!=973:ce[i]+=v
        s.oneway={};s.water=[c[5]&0x2000 for c in C]
        for n,rec in enumerate(zl):
            if rec[1] in(21,22) and rec[2]==0:
                tags={rec[4]}|{b for a,b in za if a==rec[4]}
                fronts={s.sec(l[5]) for l in s.L if l[3]==309 and l[4] and zl[l[4]-1][1] in(21,22) and zl[l[4]-1][4]==rec[4]}
                for i,c in enumerate(C):
                    if c[6] in tags and i in near:s.oneway[i]=fronts
        for rec in zl:
            if rec[1] in(21,22) and rec[2]==0:
                tags={rec[4]}|{b for a,b in za if a==rec[4]}
                for i,c in enumerate(C):
                    if c[6] in tags and i in near:fl[i]=min(fl[i],min(C[j][0] for j in near[i]))
        s.x0,s.y0=s.V.min(0)//Q*Q-32;x1,y1=s.V.max(0)+64;s.w,s.h=int((x1-s.x0)//Q),int((y1-s.y0)//Q)
        A=np.array([(*s.V[l[0]],*s.V[l[1]],s.sec(l[5]),s.sec(l[6])) for l in s.L])
        X=s.x0+Q*np.arange(s.w)+.01;own=np.full((s.h,s.w),-1)
        for j in range(s.h):
            y=s.y0+Q*j+.013;c=A[(A[:,1]>y)!=(A[:,3]>y)]
            if not len(c):continue
            e=c[:,0]+(y-c[:,1])/(c[:,3]-c[:,1])*(c[:,2]-c[:,0]);o=np.argsort(e);e=e[o];c=c[o]
            side=np.where(c[:,3]<c[:,1],c[:,4],c[:,5]);east=np.where(c[:,3]<c[:,1],c[:,5],c[:,4])
            for z in np.flatnonzero(np.diff(e)<.02):      # lines on the same place: what is between them is no place
                g=np.flatnonzero(np.abs(e-e[z])<.02);k=next((v for v in side[g] if v not in east[g]),side[g[0]]);side[g]=k
            i=np.searchsorted(e,X);ok=i<len(e);own[j,ok]=side[i[ok]]
        wide=np.bincount(own[own>=0],minlength=len(C))
        for i,f in s.oneway.items():s.oneway[i]=f|{j for q in f if wide[q]<200 for j in near.get(q,()) if j!=i}      # strips too thin for the grid
        s.fl=fl;s.own=own;s.F=np.where(own>=0,fl[own],9999).astype(int);T=np.where(own>=0,ce[own],-9999).astype(int);s.shut=own<0;s.tight=own<0
        s.cross={};s.jump={}
        for i,l in enumerate(s.L):
            (ax,ay),(bx,by)=s.V[l[0]],s.V[l[1]];dx,dy=bx-ax,by-ay;f,b=s.sec(l[5]),s.sec(l[6])
            for half in(16,26):
                i0,i1=int((min(ax,bx)-half-s.x0)//Q)+1,int((max(ax,bx)+half-s.x0)//Q)+1;j0,j1=int((min(ay,by)-half-s.y0)//Q)+1,int((max(ay,by)+half-s.y0)//Q)+1
                XX,YY=np.meshgrid(s.x0+Q*np.arange(i0,i1),s.y0+Q*np.arange(j0,j1))
                t=abs((XX-ax)*dy-(YY-ay)*dx)<half*(abs(dx)+abs(dy));v=(slice(j0,j1),slice(i0,i1))
                wall=b<0 or l[2]&1
                if half==26:
                    if wall or abs(fl[f]-fl[b])>24 or min(ce[f],ce[b])-max(fl[f],fl[b])<56:s.tight[v]|=t
                elif wall:s.shut[v]|=t
                else:
                    s.F[v]=np.where(t,np.maximum(s.F[v],max(fl[f],fl[b])),s.F[v]);T[v]=np.where(t,np.minimum(T[v],min(ce[f],ce[b])),T[v])
            if l[3] in(244,303,305,307):s.cross[i]=l
            if l[3]==309 and zl[l[4]-1][1]==71 and zl[l[4]-1][3]&1 and zl[l[4]-1][4] in SPOT:s.cross[i]=l;s.jump[i]=SPOT[zl[l[4]-1][4]]
        s.shut|=T-s.F<56
        G=np.where(s.shut,s.F.min(),s.F);hi=lo=None;hi=G.copy();lo=np.where(s.shut,9999,s.F)     # near a drop that one cannot climb again
        for ax in(0,1):
            hi=np.maximum.reduce([np.roll(hi,k,ax) for k in range(-4,5)]);lo=np.minimum.reduce([np.roll(lo,k,ax) for k in range(-4,5)])
        s.edge=~s.shut&((s.F-lo>24)|(hi-s.F>24)&(hi-s.F<60))
        for x,y,_,t,_ in struct.iter_unpack('<5h',r['THINGS']):
            if t in SOLID:
                j,i=round((y-s.y0)/Q),round((x-s.x0)/Q);g=int(34/Q);s.shut[max(0,j-g):j+g+1,max(0,i-g):i+g+1]=True
        s.enter={}
        T9=list(struct.iter_unpack('<5h',r['THINGS']))
        for index,tid,sp,item,*arg in zt:
            if sp==71 and T9[index][3] in(9999,9998) and arg[0] in SPOT:
                c=s.cell(*T9[index][:2]);
                if 0<=c[0]<s.w and 0<=c[1]<s.h:s.enter[int(own[c[1],c[0]]),T9[index][3]]=SPOT[arg[0]]
        s.byline={id(l):s.jump[i] for i,l in s.cross.items() if i in s.jump}
        s.port={}
        for i,l in s.cross.items():       # cells next to a line that leads elsewhere, by where one stands
            (ax,ay),(bx,by)=s.V[l[0]],s.V[l[1]]
            for j in range(int((min(ay,by)-s.y0)//Q)-1,int((max(ay,by)-s.y0)//Q)+3):
                for c in range(int((min(ax,bx)-s.x0)//Q)-1,int((max(ax,bx)-s.x0)//Q)+3):s.port.setdefault((c,j),[]).append(l)
    def at(s,c):return s.x0+Q*c[0],s.y0+Q*c[1]
    def cell(s,x,y):return round((x-s.x0)/Q),round((y-s.y0)/Q)
    def free(s,c):return 0<=c[0]<s.w and 0<=c[1]<s.h and not s.shut[c[1],c[0]]
SOLID-={30,31,32,33,37,43,47,48,54,28,24,27,25,34,35,2028}
def side(V,l,p):
    a,b=V[l[0]],V[l[1]];return (p[0]-a[0])*(b[1]-a[1])-(p[1]-a[1])*(b[0]-a[0])   # >0: front (right)
def hits(V,l,p,q):
    if not(side(V,l,p)>0>=side(V,l,q)):return False
    a,b=V[l[0]],V[l[1]];f=lambda r:(b[0]-a[0])*0+(q[0]-p[0])*(r[1]-p[1])-(q[1]-p[1])*(r[0]-p[0]);return f(a)*f(b)<=0
def lead(maps,m,l,p,q):
    """where one is after crossing l from p to q"""
    V=m.V;a,b=V[l[0]],V[l[1]]
    if id(l) in m.byline:
        k,x,y=m.byline[id(l)];return k,[(x,y)]
    if l[3]==244:
        t=[k for k in m.L if k is not l and k[4]==l[4] and k[3] in(0,244) and k[6]!=0xffff]
        if not t:return None
        c,e=m.V[t[0][0]],m.V[t[0][1]];d1=b-a;d2=e-c;i=0 if abs(d1[0])>abs(d1[1]) else 1;pos=(q[i]-a[i])/d1[i]
        w=e-pos*d2;L=math.hypot(*d2);N=(-d2[1]/L,d2[0]/L)      # out of the front of the other line... either side is tried
        return m.k,[(w[0]+s*N[0]*g,w[1]+s*N[1]*g) for g in(6,12,20) for s in(-1,)]
    k,num=l[4]>>12,l[4]&0x7ff
    if k not in maps:return None
    o=maps[k]
    for t in o.L:
        if t[3] in(304,305,306,303) and t[4]&0x7ff==num:
            c,e=o.V[t[0]],o.V[t[1]];sx,sy=min(c[0],e[0])-min(a[0],b[0]),min(c[1],e[1])-min(a[1],b[1]);u=(q[0]-p[0],q[1]-p[1]);n=math.hypot(*u)
            return k,[(q[0]+sx+u[0]/n*g,q[1]+sy+u[1]/n*g) for g in(0,6,12,20)]
def route(keys,start,goal,reach=36):
    maps={k:Map(k,keys) for k in M};k,x,y=start;m=maps[k];c=m.cell(x,y)
    if not m.free(c):
        q=min(((i*i+j*j,i,j) for i in range(-9,10) for j in range(-9,10) if m.free((c[0]+i,c[1]+j))),default=(0,0,0));c=(c[0]+q[1],c[1]+q[2])
    if not m.free(c):print('start is not free',start,file=sys.stderr)
    gk,gx,gy=goal;best={(k,c):0};par={};H=[(0,k,c)];end=None
    while H:
        g,k,c=heapq.heappop(H)
        if g>best[k,c]:continue
        m=maps[k];p=m.at(c)
        if end and g>first+120:break
        near=math.hypot(p[0]-gx,p[1]-gy)
        if k==gk and near<reach:
            if not end:first=g
            end,reach=(k,c),near-4
            if near<12:break
        for dx,dy in((1,0),(-1,0),(0,1),(0,-1),(1,1),(1,-1),(-1,1),(-1,-1)):
            e=(c[0]+dx,c[1]+dy);q=(p[0]+Q*dx,p[1]+Q*dy);to=None
            for l in {id(l):l for l in m.port.get(c,[])+m.port.get(e,[])}.values():
                if hits(m.V,l,p,q) or l[3]==309 and hits(m.V,l,q,p):to=lead(maps,m,l,p,q);break
            if not to and m.enter and m.free(e):
                a,b=int(m.own[c[1],c[0]]),int(m.own[e[1],e[0]])
                w=a!=b and m.enter.get((b,9998)) or m.F[e[1],e[0]]==m.fl[b] and m.enter.get((b,9999))
                if w and w[0] in maps:to=w[0],[w[1:]]
            if to:
                o=maps[to[0]]
                def fits(e):        # not in a panel that only opens from its other side
                    if not o.free(e):return False
                    own=int(o.own[e[1],e[0]])
                    return all(int(o.own[j,i]) not in o.oneway or own in o.oneway[int(o.own[j,i])] for i in range(e[0]-3,e[0]+4) for j in range(e[1]-3,e[1]+4))
                f=next((o.cell(*r) for r in to[1] if fits(o.cell(*r))),None)
                if f is None:continue
                s=(to[0],f);cost=g+400
            else:
                if not m.free(e) or m.F[e[1],e[0]]-m.F[c[1],c[0]]>24 and not m.water[int(m.own[c[1],c[0]])]:continue
                if m.oneway:
                    a,b=int(m.own[c[1],c[0]]),int(m.own[e[1],e[0]])
                    if a!=b and b in m.oneway and a not in m.oneway[b]:continue
                s=(k,e);cost=g+Q*math.hypot(dx,dy)*(90 if m.edge[e[1],e[0]] else 3 if m.tight[e[1],e[0]] else 1)
            if cost<best.get(s,1e9):best[s]=cost;par[s]=((k,c),q if to else None);heapq.heappush(H,(cost,*s))
    global LAST;LAST=best
    if not end:return None,None,len(best)
    path=[end];jump={}
    while path[-1] in par:
        w=par[path[-1]]
        if w[1]:jump[path[-1]]=w
        path.append(w[0])
    path.reverse();out=[]
    panel=lambda m,c:int(m.own[c[1],c[0]]) in m.oneway
    def straight(m,a,b):
        n=max(abs(a[0]-b[0]),abs(a[1]-b[1]));z=None
        for i in range(n+1):
            c=(round(a[0]+(b[0]-a[0])*i/max(n,1)),round(a[1]+(b[1]-a[1])*i/max(n,1)))
            if m.shut[c[1],c[0]] or((m.tight[c[1],c[0]] or m.edge[c[1],c[0]]) and n>6):return False
            if z is not None and m.F[c[1],c[0]]-z>24 and not m.water[int(m.own[pc[1],pc[0]])]:return False
            z=m.F[c[1],c[0]]
            if i:
                p,q=m.at(pc),m.at(c)
                if i>1 and panel(m,c) and not panel(m,pc):return False
                if m.enter and ((int(m.own[c[1],c[0]]),9999) in m.enter or (int(m.own[c[1],c[0]]),9998) in m.enter) and m.own[c[1],c[0]]!=m.own[pc[1],pc[0]]:return False
                if any(hits(m.V,l,p,q) or l[3]==309 and hits(m.V,l,q,p) for l in m.port.get(c,[])+m.port.get(pc,[])):return False
            pc=c
        return True
    legs=[[path[0]]]
    for s in path[1:]:
        if s in jump:legs.append([jump[s]]);legs.append([s])
        else:legs[-1].append(s)
    for leg in legs:
        if len(leg)==1 and isinstance(leg[0][1],tuple) and isinstance(leg[0][0],tuple):
            (k,c),q=leg[0];p=maps[k].at(c);mm=maps[k];e=mm.cell(*q);o_=int(mm.own[e[1],e[0]]) if mm.free(e) else -1
            if (o_,9999) in mm.enter:      # to the middle of an opening, to fall in
                ys,xs=np.nonzero((mm.own==o_)&~mm.shut);near_=(xs-e[0])**2+(ys-e[1])**2<60**2;xs,ys=xs[near_],ys[near_];w=np.argmin((xs-xs.mean())**2+(ys-ys.mean())**2)
                out.append(('G',k,*map(int,mm.at((xs[w],ys[w])))));out.append(('D',70,0,0));continue
            n=math.hypot(q[0]-p[0],q[1]-p[1]);out.append(('X',k,round(p[0]+(q[0]-p[0])/n*40),round(p[1]+(q[1]-p[1])/n*40)));continue
        k=leg[0][0];m=maps[k];i=0
        while i<len(leg)-1:
            j=min(len(leg)-1,i+160)
            while j>i+1 and not straight(m,leg[i][1],leg[j][1]):j-=max(1,(j-i)//12)
            i=j;out.append(('G',k,*map(int,m.at(leg[i][1]))))
            if i<len(leg)-1 and panel(m,leg[i+1][1]) and not panel(m,leg[i][1]):      # stands in front of it, and presses
                o_=int(m.own[leg[i+1][1][1],leg[i+1][1][0]]);b_=leg[min(len(leg)-1,i+3)][1];out.append(('P',k,*map(int,m.at(b_))))
    k,c=end;return out,(k,*map(int,maps[k].at(c))),best[end]
if __name__=='__main__':
    todo=[('red key',(),None,(2,1896,-1224)),('blue key',('red',),0,(1,2132,154)),('gate and exit',('red','blue'),0,(1,2656,-660)),
          ('restart',(),(1,2664,1840),None),('blue skull key',(),0,(5,-444,1616)),('doorway',('skull',),0,(3,-250,-20))]
    from concurrent.futures import ProcessPoolExecutor
    K=('yellowskull','redskull','skull');A=K+('attic',);D=A+('crayons',);W=A+('pop',);T=W+('tap',);E=T+('all',);U=lambda x,y,k=3:[('P',k,x,y),('D',20,0,0)]
    legs=[('attic mirror',K,(5,-444,1652),(5,-540,1700),20,U(-570,1700,5)),('kitchen tap',A,(5,-540,1700),(3,-306,-206),30,U(-306,-250)),('laundry tap',A,(3,-306,-206),(3,-262,162),24,U(-284,140)),
     ('hall tap',A,(3,-262,162),(3,-422,352),20,U(-422,388)),('bath tap',A,(3,-422,352),(3,-653,328),20,U(-653,292)),('downstairs tap',A,(3,-653,328),(4,-440,-1257),16,U(-411,-1257,4)),
     ('baseball',A,(4,-440,-1257),(6,6216,-1168),40,[]),('crayons',A,(6,6216,-1200),(6,6720,-1108),40,[]),('daycare door',A,(6,6720,-1130),(6,6380,-1540),30,[]),
     ('back from daycare',D,(6,6380,-1540),(3,-340,-16),36,[]),('hall',D,(3,-340,-16),(3,-60,-16),20,[]),('pop',D,(3,-60,-16),(3,-3148,-3428),60,[]),
     ('wing tap',W,(3,-3148,-3390),(3,-2610,-3477),30,U(-2584,-3451)),('milkshake',W,(3,-2610,-3477),(3,-2548,-3480),60,[]),
     ('ornament',T,(3,-2580,-3496),(8,-292,-7344),40,[]),('bottle',T,(8,-296,-7336),(8,-416,-6712),60,[]),
     ('ring',T,(8,-412,-6752),(11,12016,-2272),40,[]),('tuna',T,(11,11984,-2272),(9,8952,288),40,[]),('frisbee panel',T,(9,8952,324),(9,6692,158),10,U(6720,158,9)+[('D',70,0,0),('G',9,6740,158),('D',10,0,0),('G',9,6692,158),('D',10,0,0)]),
     ('yard gate',E,(9,6692,158),(3,384,-508),24,U(384,-548)+[('D',70,0,0)]),('exit',E+('gate',),(3,384,-508),(3,352,-660),24,[])]
    with ProcessPoolExecutor(6) as p:R=[(l[0],p.submit(route,*l[1:5]),l[5]) for l in legs];R=[(n,r.result(),x) for n,r,x in R]
    ITEM={l[0]:('G',*l[3]) for l in legs if l[0] in('baseball','crayons','pop','milkshake','ornament','bottle','ring','tuna','frisbee')}
    steps=[]
    for n,(o,e,c),x in R:
        if o is None:sys.exit(f'{n}: no way')
        print(n,'no way, cells seen' if o is None else f'{len(o)} steps, ends {e}, cost',round(c))
        steps+=o+([ITEM[n]] if n in ITEM else [])+(x or [('D',10,0,0)])

    open(sys.argv[2],"w").write(','.join("{'%s',%d,%d,%d}"%s for s in steps))
