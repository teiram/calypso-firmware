#!/usr/bin/env python3
"""Build the MIDI sample bank (gm_bank.bin) from a GM soundfont (FluidR3_GM, MIT).

One velocity layer, mono, thinned key zones. Long samples are cut and looped where the
waveform matches; their natural decay is measured and moved to the zone envelope. The
static filter of the font is applied to the samples. Data is 8 bit with one scale byte
per 32 samples. The format is described in SampleBank.h.
"""
import argparse, json, struct, zlib
from multiprocessing import Pool
import numpy as np
from scipy.signal import lfilter, fftconvolve
from sf2 import SF2
OUT=24000; BLK=32; VEL=100
# seconds kept and semitones between kept samples: (cap, spacing) per GM family
FAM=[(1.1,5),(.7,8),(.55,8),(.9,7),(.8,6),(.65,6),(.75,6),(.6,6),(.55,6),(.55,6),(.7,9),(.8,10),(.9,10),(.7,8),(.7,10),(1.6,24)]
SCALE=[2**(i/4) for i in range(64)]     # 1.5 dB steps
tc=lambda v:2.0**(v/1200)
F=None
def modenv(z,t0,t1):
    """mean of the modulation envelope between two times, 0..1"""
    t=np.linspace(t0,t1,60); g=lambda k:tc(z.get(k,-12000)); d,a,h=g(25),g(26),g(27); s=1-min(1000,max(0,z[29]))/1000
    e=np.interp(t,[d,d+a,d+a+h,d+a+h+max(.001,g(28)*(1-s))],[0,1,1,s]); up=t<d+a
    e[up]=np.clip(1+.8333*np.log10(np.maximum(e[up],1e-3)),0,1)     # the attack is convex
    return float(e.mean())
def init(font):
    global F; F=SF2(font)
def at(z,k): return z["key"][0]<=k<=z["key"][1]
def layers(bank,prog):
    """mono zones sounding at VEL; right halves of stereo pairs dropped"""
    zs=[z for z in F.flat(bank,prog) if z["vel"][0]<=VEL<=z["vel"][1]]
    pit=lambda z:(root(z),z[51]*100+z[52])
    drop=set(); wide=set()
    for i,z in enumerate(zs):            # pair by pan and keys, the sample links are not reliable
        if z[17]<350: continue
        for j,o in enumerate(zs):
            if o[17]<=-350 and j not in wide and o["key"][0]<=z["key"][1] and z["key"][0]<=o["key"][1] \
               and abs(root(o)-root(z))<=2 and (o["smp"]!=z["smp"] or abs(pit(o)[1]-pit(z)[1])<3):
                drop.add(i)
                if o["key"]==z["key"]: wide.add(j)
                break
    out=[]
    for i,z in enumerate(zs):
        if i in drop: continue
        z=dict(z)                        # the engine has no modulation envelope: use its typical value
        z[8]=min(13500,max(1500,z[8]+z.get(11,0)*max(modenv(z,0,.5),modenv(z,.2,1.5)))) if z.get(11,0) else z[8]
        z[52]+=z.get(7,0)*modenv(z,.15,.6)
        if z[17]<=-350 and any(o[17]>=350 and k in drop and o["key"][0]<=z["key"][1] and z["key"][0]<=o["key"][1] for k,o in enumerate(zs)): z[17]=0; z["db"]=-3.
        out.append(z)
    return out
def thin(zs,spacing,have):
    """merge neighbouring key zones until each kept one covers about `spacing` semitones"""
    groups={}
    for k in range(128):                 # layer number = rank among zones on that key, loudest first
        for n,z in enumerate(sorted((z for z in zs if at(z,k)),key=lambda z:(z[48],z[51]*100+z[52],z["smp"]))[:2]):
            groups.setdefault(n,[]).append((k,z))
    out=[]
    for n,ks in groups.items():
        runs=[]
        for k,z in ks:
            if runs and runs[-1][2] is z and runs[-1][1]==k-1: runs[-1][1]=k
            else: runs.append([k,k,z])
        res=[]
        i=0
        while i<len(runs):
            j=i
            while j+1<len(runs) and runs[j+1][0]==runs[j][1]+1 and min(runs[j+1][1],100)-max(runs[i][0],28)+1<=spacing: j+=1
            mid=(max(runs[i][0],28)+min(runs[j][1],100))/2
            z=min((r[2] for r in runs[i:j+1]),key=lambda z:abs(root(z)-mid)-(4 if z["smp"] in have else 0))
            res.append((runs[i][0],runs[j][1],z)); i=j+1
        out+=res
    return out
def root(z): return z[58] if 0<=z[58]<128 else F.shdr[z["smp"]].root
def sinc(x,pos,cut):
    H=24; b=np.floor(pos).astype(int); o=np.zeros(len(pos)); xp=np.pad(x,(H,H+2)); fr=pos-b
    for t in range(-H+1,H+1):
        u=t-fr; o+=xp[np.clip(b+t+H,0,len(xp)-1)]*cut*np.sinc(cut*u)*(.5+.5*np.cos(np.pi*np.clip(u/H,-1,1)))
    return o
def lowpass(x,fc,q,r):
    if fc>=13500 or tc(fc)*8.176>.45*r: return x
    w=2*np.pi*8.176*tc(fc)/r; al=np.sin(w)/(2*max(.5,10**((q/10-3.01)/20))); c=np.cos(w)
    return lfilter(np.array([(1-c)/2,1-c,(1-c)/2])/(1+al),[1,-2*c/(1+al),(1-al)/(1+al)],x)
def rms_db(x,n):
    m=len(x)//n; return 10*np.log10((x[:m*n].reshape(m,n)**2).mean(1)+1e-12)
def process(job):
    smp,fc,q,loop,do,dls,dle,cap=job; s=F.shdr[smp]; r=s.rate; x=F.pcm[s.start+do:s.end]/32768.
    ls,le=s.ls-s.start-do+dls,s.le-s.start-do+dle; loop=loop and 8<le-ls and 0<=ls and le<=len(x)
    x=lowpass(x-(x.mean() if loop else 0),fc,q,r); dec=0.; score=1.; cap=int(cap*r)
    if loop and le<=cap*1.25: x=x[:le]
    elif loop or (len(x)>cap*1.6 and cap<1.5*r):
        x=x[:le] if loop else x; n=int(.02*r); d=rms_db(x,n); a,b=int(cap*.45/n),min(len(d),int(cap*2.2/n))
        t=np.arange(a,b)*n/r
        if b-a>4:
            ok=d[a:b]>d.max()-60; dec=max(0,-np.polyfit(t[ok],d[a:b][ok],1)[0]) if ok.sum()>4 else 0.
            if dec<1.5: dec=0.
        end=min(len(x),int(cap*1.12)); y=x[:end]*10**(dec*np.arange(end)/r/20)
        w=int(.03*r); best=(-2,0,0)
        for e in range(int(cap*.88),end,max(1,(end-int(cap*.88))//12)):
            seg=y[e-w:e]; lo=max(0,e-w-int(.4*r)); hay=y[lo:e-int(.05*r)]
            if len(hay)<=w: continue
            num=fftconvolve(hay,seg[::-1],"valid"); cs=np.concatenate(([0],np.cumsum(hay**2))); den=np.sqrt((cs[w:]-cs[:-w])*(seg**2).sum())+1e-9
            c=num/den; i=int(c.argmax())
            if c[i]>best[0]: best=(float(c[i]),lo+i+w,e)
        score,ls,le=best; x=y[:le].copy(); xf=min(int(.03*r),ls); f=np.linspace(0,1,xf)
        x[le-xf:]=x[le-xf:]*(1-f)+y[ls-xf:ls]*f; loop=True
    else:
        loop=False; n=min(len(x),int(cap*1.6)); x=x[:n].copy(); m=min(n//4,int(.05*r)); x[n-m:]*=np.linspace(1,0,m)
        e=np.nonzero(abs(x)>10**(-62/20)*abs(x).max())[0]; x=x[:e[-1]+2] if len(e) else x[:64]
    # sample rate: no more than the content needs
    sp=np.abs(np.fft.rfft(x*np.hanning(len(x))))**2; cs=np.cumsum(sp[::-1])[::-1]; f=np.nonzero(cs>cs[0]*10**-5.0)[0][-1]*r/len(x)
    rt=min(r,OUT,max(11025,2.7*f))
    if loop: L=max(8,round((le-ls)*rt/r)); rr=L/(le-ls); x=np.concatenate([x,np.resize(x[ls:le],64+le-ls)]); n=int(np.ceil(ls*rr))+L
    else: L=0; rr=rt/r; n=int(len(x)*rr)
    y=sinc(x,np.arange(n)/rr,min(1,rr*.97)); pk=abs(y).max() or 1; y=y/pk
    m=-(-(n+0)//BLK); z=np.pad(y,(0,m*BLK-n)).reshape(m,BLK); p=abs(z).max(1)*32000/127
    code=np.clip(np.ceil(4*np.log2(np.maximum(p,1))),0,63).astype(np.uint8); q8=np.clip(np.rint(z*32000/2**(code/4.)[:,None]),-127,127).astype(np.int8)
    return dict(pcm=q8.tobytes(),sc=code.tobytes(),n=n,ls=n-L if loop else n,loop=bool(loop),rate=r*rr,gain=20*np.log10(pk),dec=dec,score=score)
def main():
    ap=argparse.ArgumentParser(description=__doc__); ap.add_argument("font"); ap.add_argument("out"); ap.add_argument("--spacing",type=float,default=1.6); ap.add_argument("--time",type=float,default=.8); ap.add_argument("--trim",help="level corrections written by calibrate.py")
    a=ap.parse_args(); init(a.font); trim=json.load(open(a.trim)) if a.trim else {}; plan=[]; jobs={}; have=set()
    for p in list(range(128))+[128]:
        zs=layers(128,0) if p==128 else layers(0,p)
        cap,sp=(1.2,1) if p==128 else FAM[p//8]
        if p==128: zs=[z for z in zs if z["key"][1]>=27 and z["key"][0]<=87]
        rows=[(max(27,z["key"][0]),min(87,z["key"][1]),z) for z in zs] if p==128 else thin(zs,sp*a.spacing,have)
        for lo,hi,z in rows:
            have.add(z["smp"]); k=(z["smp"],int(round(z[8]/100)*100) if z[8]<11500 else 13500,z[9] if z[8]<11500 else 0,z[54]&1,z.get(0,0)+32768*z.get(4,0),z.get(2,0)+32768*z.get(45,0),z.get(3,0)+32768*z.get(50,0))
            jobs[k]=max(jobs.get(k,0),cap*a.time); plan.append((p,lo,hi,z,k))
    with Pool(8,init,(a.font,)) as pool: R=dict(zip(jobs,pool.map(process,[k+(c,) for k,c in jobs.items()],4)))
    pcm=bytearray(); sc=bytearray(); off={}
    for k,r in R.items(): off[k]=len(sc); pcm+=r["pcm"]; sc+=r["sc"]
    zb=bytearray(); idx=[0]*130; cnt=0; cur=-1
    ms=lambda v:min(65535,int(round(tc(v)*1000)))
    for p,lo,hi,z,k in plan:
        while cur<p: cur+=1; idx[cur]=cnt
        r=R[k]; s=F.shdr[z["smp"]]; st=z[56]
        tune=1200*np.log2(r["rate"]/OUT)+z[51]*100+z[52]+s.corr-root(z)*st
        att=max(0,z[48])*.04-r["gain"]+z.get("db",0)-trim.get("%d:%d"%(p,lo),0)                      # dB; E-mu attenuation scale
        # decay in dB/s: the font's (100 dB in decayVolEnv) and the measured one of a cut sample
        sus=min(100,max(0,z[37]/10)); fd=100/max(.001,tc(z[36])) if sus>0 else 0
        zb+=struct.pack("<IIIiHHHHHHHhBBBbBBBB",off[k],r["ls"],r["n"],int(round(tune*65536/1200)),int(round(st*65536/1200)),
            int(round(min(255,max(0,att+60))*256)),ms(z[33])if z[33]>-11000 else 0,ms(z[34]) if z[34]>-11000 else 0,ms(z[35]) if z[35]>-11000 else 0,
            min(65535,int(fd*16)),min(65535,int(r["dec"]*64)),int(z.get(6,0)),lo,hi,int(sus*2),int(np.clip(z[17]/500*64,-64,63)),
            1 if r["loop"] else 0,int(z[57])&255,min(255,int(round(100/max(.004,tc(z[38]))/16))) or 1,min(255,int(round(8.176*tc(z.get(24,0))*16)))); cnt+=1
    idx[129]=cnt
    hdr=struct.pack("<4sIIIII",b"CSB1",cnt,24+4*130,0,0,0); zo=24+4*130; so=zo+len(zb); po=(so+len(sc)+3)&~3
    body=struct.pack("<130I",*idx)+zb+sc; body+=b"\0"*(po-24-len(body))+pcm
    open(a.out,"wb").write(struct.pack("<4sIIIII",b"CSB1",cnt,zo,so,po,zlib.crc32(body))+body)
    sco=np.array([r["score"] for r in R.values()]); print("zones",cnt,"samples",len(R),"size %.2f MB"%((po+len(pcm))/1e6),"loop score: <.9",(sco<.9).sum(),"<.7",(sco<.7).sum(),"zone bytes",len(zb)//cnt)
    sz={}
    for p,_,_,_,k in plan: sz.setdefault(min(16,p//8),set()).add(k)
    print("KB per family",[sum(R[k]["n"] for k in v)//1000 for v in sz.values()])
if __name__=="__main__": main()
